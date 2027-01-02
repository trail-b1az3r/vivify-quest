#include "VivifyUrpCameraEvents.hpp"

#ifdef VIVIFY_GAME_1_45_3
#include <functional>
#include <type_traits>

#include "VivifyComponents.hpp"
#include "VivifyRuntimeInternal.hpp"
#include "System/Action_2.hpp"
#include "UnityEngine/Rendering/RenderPipelineManager.hpp"
#include "UnityEngine/Rendering/ScriptableRenderContext.hpp"
#include "custom-types/shared/delegate.hpp"

using namespace Vivify;

namespace {
using Context = UnityEngine::Rendering::ScriptableRenderContext;
using CameraEvent = System::Action_2<Context, UnityW<UnityEngine::Camera>>;
// The delegate gets it in a register, as il2cpp passes it.
static_assert(std::is_trivially_copyable_v<Context> && sizeof(Context) == sizeof(void*));

bool subscribed = false;
bool reportedFailure = false;
bool reportedRunning = false;

template <class T>
T* Enabled(UnityEngine::Camera* camera) {
  auto* component = camera->GetComponent<T*>();
  return IsManagedAlive(component) && component->get_enabled() ? component : nullptr;
}

void Begin(UnityEngine::Camera* camera) {
  if (!IsManagedAlive(camera)) return;
  auto& runtime = Runtime::Instance();
  runtime.OnAnyCameraPreCull(camera);
  if (camera == VivifyMainCamera() && runtime.GetCurrentBeatmapData() != nullptr && !runtime.IsResetting()) {
    // What CameraApplier does on 1.40.8, whether or not it is switched on:
    // it also carries the screen effects there.
    runtime.ValidateFixedMaterialFeatures();
    runtime.FollowReeSabersTricks();
    runtime.BindSecondaryCameraTextures();
    if (!reportedRunning) {
      reportedRunning = true;
      PaperLogger.info("Vivify cameras (URP): camera events are running for the main camera '{}'",
                       std::string(camera->get_name()));
    }
  }
  if (auto* culling = Enabled<CullingCameraController>(camera)) culling->OnPreCull();
  if (auto* single = Enabled<SingleViewCameraShaders>(camera)) {
    single->OnPreCull();
    single->OnPreRender();
  }
  if (auto* multipass = Enabled<MultipassKeywordController>(camera)) multipass->OnPreRender();
}

// In the reverse order, and for a component that was switched off meanwhile:
// both restore only what they changed.
void End(UnityEngine::Camera* camera) {
  if (!IsManagedAlive(camera)) return;
  if (auto* single = camera->GetComponent<SingleViewCameraShaders*>(); IsManagedAlive(single))
    single->OnPostRender();
  if (auto* culling = camera->GetComponent<CullingCameraController*>(); IsManagedAlive(culling))
    culling->OnPostRender();
  Runtime::Instance().OnAnyCameraPostRender(camera);
}

// URP calls these through il2cpp, where a C++ exception ends the game.
template <class F>
void Guarded(char const* when, F&& run) {
  std::string why;
  try {
    run();
    return;
  } catch (CSharpException const& ex) {
    why = ExceptionText(ex);
  } catch (std::exception const& ex) {
    why = ex.what();
  } catch (...) {
    why = "unknown error";
  }
  if (reportedFailure) return;
  reportedFailure = true;
  PaperLogger.error("Vivify cameras (URP): the work {} a camera failed ({})", when, why);
}
}  // namespace

void UrpCameraEvents::Update() {
  if (subscribed) return;
  subscribed = true;
  using UnityEngine::Rendering::RenderPipelineManager;
  RenderPipelineManager::add_beginCameraRendering(custom_types::MakeDelegate<CameraEvent*>(
      std::function<void(Context, UnityW<UnityEngine::Camera>)>([](Context, UnityW<UnityEngine::Camera> camera) {
        Guarded("before", [&] { Begin(camera.unsafePtr()); });
      })));
  RenderPipelineManager::add_endCameraRendering(custom_types::MakeDelegate<CameraEvent*>(
      std::function<void(Context, UnityW<UnityEngine::Camera>)>([](Context, UnityW<UnityEngine::Camera> camera) {
        Guarded("after", [&] { End(camera.unsafePtr()); });
      })));
  PaperLogger.info("Vivify cameras (URP): listening for the pipeline's camera events");
}
#endif
