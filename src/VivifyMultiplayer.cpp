#include "VivifyMultiplayer.hpp"

#include <algorithm>
#include <string_view>
#include <vector>

#include "VivifyRuntimeInternal.hpp"
#include "GlobalNamespace/BeatmapCallbacksController.hpp"
#include "GlobalNamespace/BeatmapCallbacksUpdater.hpp"
#include "GlobalNamespace/BeatmapDataCallbackWrapper.hpp"
#include "GlobalNamespace/CallbacksInTime.hpp"
#include "GlobalNamespace/MultiplayerController.hpp"
#include "GlobalNamespace/MultiplayerLocalActivePlayerFacade.hpp"

using namespace Vivify;

namespace {
// Compared, never dereferenced.
GlobalNamespace::BeatmapCallbacksController* localController = nullptr;
std::vector<GlobalNamespace::BeatmapCallbacksController*> otherControllers;
int searchedFrame = -1;

// Callbacks other mods registered, by the list they are in and the kind of
// event they are for. The list is held weakly, so an ended level's can go.
// The handle is an integer in 1.40.8 and a pointer in later versions.
using WeakHandle = decltype(il2cpp_functions::gchandle_new_weakref(nullptr, false));
struct Registered {
  WeakHandle list;
  void* eventType;
};
std::vector<Registered> registered;
bool reportedRepeat = false;

// True the first time this kind of event is registered in this list.
bool NoteRegistration(GlobalNamespace::CallbacksInTime* list, void* eventType) {
  std::erase_if(registered, [](Registered const& entry) {
    if (il2cpp_functions::gchandle_get_target(entry.list) != nullptr) return false;
    il2cpp_functions::gchandle_free(entry.list);
    return true;
  });
  auto* object = reinterpret_cast<Il2CppObject*>(list);
  for (auto const& entry : registered)
    if (entry.eventType == eventType && il2cpp_functions::gchandle_get_target(entry.list) == object) return false;
  registered.push_back({il2cpp_functions::gchandle_new_weakref(object, false), eventType});
  return true;
}
}  // namespace

// CustomJSONData and Chroma remember one callbacks controller and register with
// any other one they see. With several players the controllers take turns, so
// they registered again on every turn: thousands of copies after a minute, each
// running every map event once more. Only the first registration is kept.
MAKE_HOOK_MATCH(CallbacksInTime_AddCallback, &GlobalNamespace::CallbacksInTime::AddCallback, void,
                GlobalNamespace::CallbacksInTime* self, GlobalNamespace::BeatmapDataCallbackWrapper* wrapper) {
  bool repeated = false;
  try {
    if (self != nullptr && wrapper != nullptr) {
      char const* name = reinterpret_cast<Il2CppObject*>(wrapper)->klass->name;
      if (name != nullptr && std::string_view(name) == "CustomBeatmapDataCallbackWrapper") {
        repeated = !NoteRegistration(self, static_cast<void*>(wrapper->BasicBeatmapEventType));
      }
    }
  } catch (...) {
    repeated = false;
  }
  if (repeated) {
    if (!reportedRepeat) {
      reportedRepeat = true;
      PaperLogger.info("Vivify multiplayer: another mod registered its map events with the same player again; "
                       "repeats are left out (not logged again)");
    }
    return;
  }
  CallbacksInTime_AddCallback(self, wrapper);
}

void Multiplayer::InstallHooks() { INSTALL_HOOK(PaperLogger, CallbacksInTime_AddCallback); }

void Multiplayer::Reset() {
  localController = nullptr;
  otherControllers.clear();
  searchedFrame = -1;
}

bool Multiplayer::IsLocalPlayer(GlobalNamespace::BeatmapCallbacksController* controller) {
  if (controller == nullptr) return false;
  if (controller == localController) return true;
  if (std::find(otherControllers.begin(), otherControllers.end(), controller) != otherControllers.end()) return false;

  // The scene search is slow, and this is asked for every event.
  int const frame = UnityEngine::Time::get_frameCount();
  if (searchedFrame == frame) return false;

  if (!IsManagedAlive(UnityEngine::Object::FindObjectOfType<GlobalNamespace::MultiplayerController*>())) {
    localController = controller;
    return true;
  }
  auto* facade = UnityEngine::Object::FindObjectOfType<GlobalNamespace::MultiplayerLocalActivePlayerFacade*>();
  GlobalNamespace::BeatmapCallbacksController* local = nullptr;
  if (IsManagedAlive(facade)) {
    auto updater = facade->_beatmapCallbacksUpdater;
    if (updater) local = updater->_beatmapCallbacksController;
  }
  if (local == nullptr) {
    // Not playing (spectating, or out of the game), or not set up yet. Events
    // skipped here are caught up when the local player's first one arrives.
    searchedFrame = frame;
    return false;
  }
  if (local == controller) {
    localController = controller;
    PaperLogger.info("Vivify multiplayer: following the local player's map");
    return true;
  }
  otherControllers.push_back(controller);
  PaperLogger.info("Vivify multiplayer: leaving out another player's map events");
  return false;
}
