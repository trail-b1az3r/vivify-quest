#include "VivifyXrFieldOfView.hpp"

#include <dlfcn.h>
#include <link.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

// VivifyCompat picks the hooking header of this game's beatsaber-hook (6 on
// 1.40.8, 9 on 1.45.3), after <fstream>, which paperlog's backtrace.hpp uses.
#include "VivifyCompat.hpp"
#include "main.hpp"

// Hooks on a raw address: beatsaber-hook 6 names them MAKE_HOOK_NO_CATCH and
// INSTALL_HOOK_DIRECT; beatsaber-hook 9 takes the address in MAKE_HOOK's
// parentheses and as INSTALL_HOOK's last argument.
#ifdef VIVIFY_GAME_1_45_3
#define VIVIFY_ADDRESS_HOOK(name_, ret, ...) MAKE_HOOK(name_, (static_cast<void*>(nullptr)), ret, __VA_ARGS__)
#define VIVIFY_INSTALL_ADDRESS_HOOK(name_, addr) INSTALL_HOOK(PaperLogger, name_, addr)
#else
#define VIVIFY_ADDRESS_HOOK(name_, ret, ...) MAKE_HOOK_NO_CATCH(name_, nullptr, ret, __VA_ARGS__)
#define VIVIFY_INSTALL_ADDRESS_HOOK(name_, addr) INSTALL_HOOK_DIRECT(PaperLogger, name_, addr)
#endif

// The OpenXR types used here, laid out as in openxr.h for 64-bit Android.
// The headers are not a dependency of this mod; only these few are needed.
namespace {
using XrResult = int32_t;
using XrStructureType = int32_t;
using XrHandle = uint64_t;
using PFN_xrVoidFunction = void (*)();

constexpr XrStructureType XR_TYPE_VIEW = 7;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_PROJECTION = 35;
constexpr XrStructureType XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW = 48;
constexpr int32_t XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO = 2;

struct XrFovf {
  float angleLeft, angleRight, angleUp, angleDown;
};
struct XrPosef {
  float orientation[4];
  float position[3];
};
struct XrViewLocateInfo {
  XrStructureType type;
  void const* next;
  int32_t viewConfigurationType;
  int64_t displayTime;
  XrHandle space;
};
struct XrView {
  XrStructureType type;
  void* next;
  XrPosef pose;
  XrFovf fov;
};
struct XrSwapchainSubImage {
  XrHandle swapchain;
  int32_t rect[4];
  uint32_t imageArrayIndex;
};
struct XrCompositionLayerProjectionView {
  XrStructureType type;
  void const* next;
  XrPosef pose;
  XrFovf fov;
  XrSwapchainSubImage subImage;
};
struct XrCompositionLayerBaseHeader {
  XrStructureType type;
  void const* next;
  uint64_t layerFlags;
  XrHandle space;
};
struct XrCompositionLayerProjection {
  XrStructureType type;
  void const* next;
  uint64_t layerFlags;
  XrHandle space;
  uint32_t viewCount;
  XrCompositionLayerProjectionView const* views;
};
struct XrFrameEndInfo {
  XrStructureType type;
  void const* next;
  int64_t displayTime;
  int32_t environmentBlendMode;
  uint32_t layerCount;
  XrCompositionLayerBaseHeader const* const* layers;
};
static_assert(sizeof(XrView) == 64);
static_assert(offsetof(XrView, fov) == 44);
static_assert(sizeof(XrCompositionLayerProjectionView) == 96);
static_assert(offsetof(XrCompositionLayerProjectionView, fov) == 44);
static_assert(sizeof(XrCompositionLayerProjection) == 48);
static_assert(offsetof(XrFrameEndInfo, layers) == 32);

std::atomic<float> gTangentScale{1.0f};
std::atomic<uint32_t> gViewsWidened{0};
std::atomic<uint32_t> gViewsRestored{0};
std::atomic<uint32_t> gViewsUnmatched{0};

// The angles handed out widened, with what the runtime gave: a frame's views
// are located a frame or two before it is submitted, and more than once.
struct FovPair {
  XrFovf widened;
  XrFovf original;
};
std::mutex gPairsMutex;
std::array<FovPair, 16> gPairs{};
size_t gPairCount = 0;
size_t gPairNext = 0;

float Widen(float angle, float scale) {
  return std::atan(std::tan(angle) * scale);
}

bool Same(XrFovf const& a, XrFovf const& b) {
  constexpr float kEps = 1e-5f;
  return std::abs(a.angleLeft - b.angleLeft) < kEps && std::abs(a.angleRight - b.angleRight) < kEps &&
         std::abs(a.angleUp - b.angleUp) < kEps && std::abs(a.angleDown - b.angleDown) < kEps;
}

void Remember(XrFovf const& widened, XrFovf const& original) {
  std::lock_guard lock(gPairsMutex);
  for (size_t i = 0; i < gPairCount; i++)
    if (Same(gPairs[i].widened, widened)) {
      gPairs[i].original = original;
      return;
    }
  gPairs[gPairNext] = {widened, original};
  gPairNext = (gPairNext + 1) % gPairs.size();
  if (gPairCount < gPairs.size()) gPairCount++;
}

bool Original(XrFovf const& widened, XrFovf& original) {
  std::lock_guard lock(gPairsMutex);
  for (size_t i = 0; i < gPairCount; i++)
    if (Same(gPairs[i].widened, widened)) {
      original = gPairs[i].original;
      return true;
    }
  return false;
}
}  // namespace

VIVIFY_ADDRESS_HOOK(Xr_LocateViews, XrResult, XrHandle session, XrViewLocateInfo const* info, void* state,
                   uint32_t capacity, uint32_t* countOutput, XrView* views) {
  XrResult const result = Xr_LocateViews(session, info, state, capacity, countOutput, views);
  float const scale = gTangentScale.load(std::memory_order_relaxed);
  if (result < 0 || scale <= 1.0f || views == nullptr || capacity == 0 || countOutput == nullptr || info == nullptr ||
      info->viewConfigurationType != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
    return result;
  uint32_t const count = std::min(capacity, *countOutput);
  for (uint32_t i = 0; i < count; i++) {
    if (views[i].type != XR_TYPE_VIEW) continue;
    XrFovf const original = views[i].fov;
    XrFovf const widened{Widen(original.angleLeft, scale), Widen(original.angleRight, scale),
                         Widen(original.angleUp, scale), Widen(original.angleDown, scale)};
    Remember(widened, original);
    views[i].fov = widened;
    gViewsWidened.fetch_add(1, std::memory_order_relaxed);
  }
  return result;
}

VIVIFY_ADDRESS_HOOK(Xr_EndFrame, XrResult, XrHandle session, XrFrameEndInfo const* info) {
  if (info == nullptr || info->layerCount == 0 || info->layers == nullptr)
    return Xr_EndFrame(session, info);
  {
    std::lock_guard lock(gPairsMutex);
    if (gPairCount == 0) return Xr_EndFrame(session, info);
  }
  // Copies of the submitted layers whose projection views were drawn with
  // widened angles, given the angles the runtime located: the compositor then
  // fits the wider picture into the headset's real view.
  thread_local std::vector<XrCompositionLayerBaseHeader const*> layers;
  thread_local std::vector<XrCompositionLayerProjection> projections;
  thread_local std::vector<XrCompositionLayerProjectionView> projectionViews;
  layers.assign(info->layers, info->layers + info->layerCount);
  size_t viewTotal = 0;
  for (auto const* layer : layers)
    if (layer != nullptr && layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION)
      viewTotal += reinterpret_cast<XrCompositionLayerProjection const*>(layer)->viewCount;
  projections.clear();
  projections.reserve(layers.size());
  projectionViews.clear();
  projectionViews.reserve(viewTotal);
  bool changed = false;
  for (auto& layer : layers) {
    if (layer == nullptr || layer->type != XR_TYPE_COMPOSITION_LAYER_PROJECTION) continue;
    auto const* projection = reinterpret_cast<XrCompositionLayerProjection const*>(layer);
    if (projection->views == nullptr || projection->viewCount == 0) continue;
    size_t const first = projectionViews.size();
    bool restored = false;
    for (uint32_t v = 0; v < projection->viewCount; v++) {
      XrCompositionLayerProjectionView view = projection->views[v];
      XrFovf original{};
      float const scale = gTangentScale.load(std::memory_order_relaxed);
      if (view.type == XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW && Original(view.fov, original)) {
        view.fov = original;
        restored = true;
        gViewsRestored.fetch_add(1, std::memory_order_relaxed);
      } else if (view.type == XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW && scale > 1.0f) {
        // Angles the game worked out itself from widened ones (the Oculus XR
        // plugin's symmetric projection on 1.40.8): narrowed by the same factor.
        float const inverse = 1.0f / scale;
        view.fov = {Widen(view.fov.angleLeft, inverse), Widen(view.fov.angleRight, inverse),
                    Widen(view.fov.angleUp, inverse), Widen(view.fov.angleDown, inverse)};
        restored = true;
        gViewsUnmatched.fetch_add(1, std::memory_order_relaxed);
      } else {
        gViewsUnmatched.fetch_add(1, std::memory_order_relaxed);
      }
      projectionViews.push_back(view);
    }
    if (!restored) {
      projectionViews.resize(first);
      continue;
    }
    projections.push_back(*projection);
    projections.back().views = projectionViews.data() + first;
    layer = reinterpret_cast<XrCompositionLayerBaseHeader const*>(&projections.back());
    changed = true;
  }
  if (!changed) return Xr_EndFrame(session, info);
  XrFrameEndInfo copy = *info;
  copy.layers = layers.data();
  return Xr_EndFrame(session, &copy);
}

namespace Vivify::XrFieldOfView {
namespace {
enum class HookState { NotTried, Installed, Failed };
HookState gHookState = HookState::NotTried;
int gInstallTries = 0;
constexpr int kMaxInstallTries = 3;  // one per map start

// A library the game has loaded, by file name. Beat Saber 1.40.8 (Oculus XR
// plugin) and 1.45.3 (OpenXR plugin) both load OVRPlugin and the OpenXR
// loader, but from the APK's own library folder, which a bare name may not
// reach from Vivify's linker namespace: the full path is found and used.
void* FindLoaded(char const* name) {
  if (void* handle = dlopen(name, RTLD_NOW | RTLD_NOLOAD)) return handle;
  struct Search {
    std::string suffix;
    std::string path;
  } search{std::string("/") + name, {}};
  dl_iterate_phdr(
      [](dl_phdr_info* info, size_t, void* data) {
        auto* s = static_cast<Search*>(data);
        if (info->dlpi_name == nullptr) return 0;
        std::string_view const path(info->dlpi_name);
        if (!path.ends_with(s->suffix)) return 0;
        s->path = path;
        return 1;
      },
      &search);
  if (search.path.empty()) return nullptr;
  return dlopen(search.path.c_str(), RTLD_NOW | RTLD_NOLOAD);
}

// The runtime's own xrLocateViews and xrEndFrame, which every caller ends up
// in (the game resolves them through the loader, which hands out the
// runtime's pointers). The instance comes from OVRPlugin, which both game
// versions ship.
bool Install() {
  void* ovrp = FindLoaded("libOVRPlugin.so");
  void* loader = FindLoaded("libopenxr_loader.so");
  if (ovrp == nullptr || loader == nullptr) {
    PaperLogger.warn("Vivify field of view: {} is not loaded; Field Of View % cannot change the view",
                     ovrp == nullptr ? "libOVRPlugin.so" : "libopenxr_loader.so");
    return false;
  }
  using GetHandles = int32_t (*)(uint64_t*, uint64_t*);
  using GetProcAddr = XrResult (*)(XrHandle, char const*, PFN_xrVoidFunction*);
  auto const getHandles = reinterpret_cast<GetHandles>(dlsym(ovrp, "ovrp_GetNativeOpenXRHandles"));
  auto const getProcAddr = reinterpret_cast<GetProcAddr>(dlsym(loader, "xrGetInstanceProcAddr"));
  // Which XR API OVRPlugin runs on (3 is OpenXR), for the log.
  using GetApiType = int32_t (*)(int32_t*);
  int32_t apiType = -1;
  if (auto const getApiType = reinterpret_cast<GetApiType>(dlsym(ovrp, "ovrp_GetNativeXrApiType")))
    getApiType(&apiType);
  uint64_t instance = 0, session = 0;
  int32_t const handlesResult = getHandles != nullptr ? getHandles(&instance, &session) : -1;
  if (getProcAddr == nullptr || handlesResult < 0 || instance == 0) {
    PaperLogger.warn("Vivify field of view: no OpenXR instance (OVRPlugin XR API {}, handles {}, result {}, "
                     "xrGetInstanceProcAddr {})",
                     apiType, getHandles != nullptr ? "found" : "missing", handlesResult,
                     getProcAddr != nullptr ? "found" : "missing");
    return false;
  }
  PFN_xrVoidFunction locate = nullptr, endFrame = nullptr;
  XrResult const r1 = getProcAddr(instance, "xrLocateViews", &locate);
  XrResult const r2 = getProcAddr(instance, "xrEndFrame", &endFrame);
  if (r1 < 0 || r2 < 0 || locate == nullptr || endFrame == nullptr) {
    PaperLogger.warn("Vivify field of view: the runtime did not give xrLocateViews ({}) or xrEndFrame ({})", r1, r2);
    return false;
  }
  Dl_info where{};
  dladdr(reinterpret_cast<void*>(locate), &where);
  VIVIFY_INSTALL_ADDRESS_HOOK(Xr_LocateViews, reinterpret_cast<void*>(locate));
  VIVIFY_INSTALL_ADDRESS_HOOK(Xr_EndFrame, reinterpret_cast<void*>(endFrame));
  PaperLogger.info("Vivify field of view: hooked the OpenXR runtime's xrLocateViews and xrEndFrame (in {}; OVRPlugin "
                   "XR API {})",
                   where.dli_fname != nullptr ? where.dli_fname : "an unnamed library", apiType);
  return true;
}
}  // namespace

bool SetPercent(int percent) {
  float const scale = percent > 100 ? static_cast<float>(percent) / 100.0f : 1.0f;
  // Tried again at the next map's start when it failed: the XR session may
  // not have been up yet.
  if (scale > 1.0f && gHookState != HookState::Installed && gInstallTries < kMaxInstallTries) {
    gInstallTries++;
    gHookState = Install() ? HookState::Installed : HookState::Failed;
  }
  gTangentScale.store(gHookState == HookState::Installed ? scale : 1.0f, std::memory_order_relaxed);
  if (scale <= 1.0f) {
    // Frames still in flight are submitted as drawn; xrEndFrame stops copying.
    std::lock_guard lock(gPairsMutex);
    gPairCount = 0;
    gPairNext = 0;
  }
  return scale <= 1.0f || gHookState == HookState::Installed;
}

void LogActivity() {
  uint32_t const widened = gViewsWidened.exchange(0);
  uint32_t const restored = gViewsRestored.exchange(0);
  uint32_t const unmatched = gViewsUnmatched.exchange(0);
  PaperLogger.info("Vivify field of view: {} eye view(s) widened, {} submitted view(s) given their real angles, "
                   "{} narrowed back by the factor (angles the game changed)",
                   widened, restored, unmatched);
}

}  // namespace Vivify::XrFieldOfView
