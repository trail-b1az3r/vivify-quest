#include "VivifyPackedUnity.hpp"
#include "VivifyCameraTextureUsageR138.hpp"
#include "VivifySmallMaterialCache.hpp"
#include <map>
#include "VivifyGeometryDonorPolicyR131.hpp"
#include "VivifyFastRuntimeR129.hpp"
#include "VivifyBundleIntegrity.hpp"
#include "VivifyInstancingR121.hpp"
#include "VivifyWireframePolicy.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifyNativeGrabFix.hpp"
#include "VivifyGrabLifecycle.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include "VivifySeparateEyePolicy.hpp"
#include "VivifyAetherHybridOrder.hpp"
#include "VivifyCompatibilityR132.hpp"
#include "VivifyCameraBindings.hpp"
#include "VivifyRuntimeInternal.hpp"
#include "VivifyComponents.hpp"
#include "VivifyBundleConvert.hpp"
#include "VivifyMaterialSpecialization.hpp"
#include "UnityEngine/QualitySettings.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/ParticleSystemRenderer.hpp"
#include "UnityEngine/Component.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/CameraClearFlags.hpp"
#include "UnityEngine/StereoTargetEyeMask.hpp"
#include "UnityEngine/Rendering/TextureDimension.hpp"
#include "UnityEngine/VRTextureUsage.hpp"
#include "UnityEngine/RenderTextureDescriptor.hpp"
#include "UnityEngine/RenderTextureMemoryless.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/SystemInfo.hpp"
#include "UnityEngine/GL.hpp"
#include "UnityEngine/HideFlags.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/Matrix4x4.hpp"
#include "UnityEngine/ReflectionProbe.hpp"
#include "UnityEngine/Rendering/CommandBuffer.hpp"
#include "UnityEngine/Rendering/CameraEvent.hpp"
#include "UnityEngine/Rendering/RenderTargetIdentifier.hpp"
#include "UnityEngine/Rendering/BuiltinRenderTextureType.hpp"
#ifndef VIVIFY_GAME_1_45_3
#include "UnityEngine/Bounds.hpp"
#include "UnityEngine/RenderingPath.hpp"
#include "UnityEngine/Rendering/RenderBufferLoadAction.hpp"
#include "UnityEngine/Rendering/RenderBufferStoreAction.hpp"
#endif
#include <cmath>
#include "main.hpp"
#include "VivifyProjectors.hpp"
#include "VivifyStereoBindings.hpp"
#include "VivifyTessellationCache.hpp"
#include "UnityEngine/Vector4.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/XR/XRSettings.hpp"
#include "GlobalNamespace/BloomPrePass.hpp"
#include "GlobalNamespace/BloomPrePassRendererSO.hpp"
#include "GlobalNamespace/BloomPrePassRenderDataSO.hpp"
#include "GlobalNamespace/MirrorRendererSO.hpp"
#include "System/Collections/Generic/Dictionary_2.hpp"
#include "System/Collections/Generic/List_1.hpp"
#include "bsml/shared/BSML/MainThreadScheduler.hpp"
#include <filesystem>
#include <set>
#include <unordered_map>
#include <fstream>
#include <mutex>
#include <thread>
#include <stdexcept>
#include <list>
#include <chrono>
#include <algorithm>
#include <deque>

namespace Vivify::SeparateEye {
namespace {
// Dedicated version: these are shader donors, never ordinary runtime caches.
constexpr char kVersion[] = "separate-eye-v9-upstream0159-typed-names";
using ShaderMap = std::unordered_map<std::string, SafePtr<UnityEngine::Shader>>;
struct Load {
  uint64_t generation;
  int eye;
  SafePtr<UnityEngine::AssetBundleCreateRequest> create;
  SafePtr<UnityEngine::AssetBundleRequest> assets;
  SafePtr<UnityEngine::AssetBundle> bundle;
  std::vector<std::string> wireframePaths;
};
struct MaterialPair {
  SafePtr<UnityEngine::Material> source;
  std::array<SafePtr<UnityEngine::Material>, 6> copies;
  std::array<uint64_t, 6> synchronized{};
};
struct OriginalMaterial {
  SafePtr<UnityEngine::Material> source;
  SafePtr<UnityEngine::Shader> sourceShader;
  SafePtr<UnityEngine::Shader> fallbackShader;
  std::string shader;
  std::optional<UnityEngine::Color> color, fallbackColor;
};
std::unordered_map<UnityEngine::Material*, OriginalMaterial> originals;
struct NativeCheck { uint64_t epoch = 0; bool compatible = false; };
std::unordered_map<UnityEngine::Material*, NativeCheck> nativeChecks;
uint64_t nativeCheckEpoch = 1;
uint64_t generation = 0;
std::string preparedLevel;
std::set<std::string> preparedGrabNames;
bool preparedReferenceGrab = false;
bool preparedAether = false;
std::set<std::string> ActiveGrabNames() {
  auto& runtime = Runtime::Instance();
  auto names = runtime.GrabTextureNames();
  if (preparedReferenceGrab && runtime.UsingPcConversion() && preparedLevel == runtime.SelectedLevelPath())
    names.insert(preparedGrabNames.begin(), preparedGrabNames.end());
  return names;
}
std::string preparedSource, preparedCache;
std::array<ShaderMap, 6> shaders;
std::array<ShaderMap, 6> donorAssets;
using BindingCatalog = std::unordered_map<std::string, uint16_t>;
std::array<BindingCatalog, 6> bindingCatalogs, cameraTextureCatalogs;
std::array<std::set<std::string>, 6> instanceCatalogs, particleCatalogs;
std::unordered_map<UnityEngine::Shader*, StereoBindings::Mask> shaderBindings;
std::unordered_map<UnityEngine::Shader*, CameraTextureUsageR138::Mask> shaderCameraTextures;
std::array<std::unordered_set<std::string>, 6> ambiguousNames;
std::array<std::unordered_map<UnityEngine::Shader*, SafePtr<UnityEngine::Shader>>, 6> donorObjects;
struct SourceShaderAsset { SafePtr<UnityEngine::Shader> shader; std::vector<std::string> paths; };
std::unordered_map<UnityEngine::Shader*, SourceShaderAsset> sourceShaderAssets;
std::list<Load> loads;
struct QueuedLoad { uint64_t generation; std::string level; std::array<std::string, 6> paths;
  std::array<std::vector<std::string>, 6> wireframePaths;
};
std::optional<QueuedLoad> pending;
std::array<bool, 6> ready{};
bool completeStageInfo = false;
std::unordered_set<std::string> separateEyeShaderNames;
std::vector<std::string> tessellationShaderNames;
std::unordered_set<std::string> activeSceneEyeTessellationNames;
enum class SceneRoute { Unreported, Native, Separate, Hybrid };
SceneRoute sceneRoute = SceneRoute::Unreported;
bool preflightStarted = false, preflightComplete = false, preparingGate = false, preparationErrorShown = false;
std::chrono::steady_clock::time_point preparationStarted;
std::deque<SafePtr<UnityEngine::Shader>> shaderChecks;
constexpr char kPlayGate[] = "VivifyRenderer";
bool preparedWireframe = false;
bool preparedNativeWireframe = false;
std::set<std::string> preparedGeometryNames;
bool SelectedNativeShader(std::string const& name) {
  return preparedGeometryNames.contains(name);
}
bool SelectedNativeDonor(std::string const& name) {
  for(std::string_view prefix:{"__VivifyEye0__/","__VivifyEye1__/","__VivifyMono__/"})
    if(name.starts_with(prefix))return SelectedNativeShader(name.substr(prefix.size()));
  return false;
}
bool WireframeMap() { return preparedWireframe; }
void PreparationFailed() {
  if (preparationErrorShown) return;
  preparationErrorShown = true;
  (void)0;
  if (preparedNativeWireframe) {
    // Do not block a native map when an optional shader donor fails.
    if (preparingGate) SongCore::API::PlayButton::EnablePlayButton(kPlayGate);
    preparingGate = false; return;
  }
  // SongCore's Disable does not update an existing reason. Replace the
  // preparation reason synchronously so a failure is visible in the menu.
  if (preparingGate) SongCore::API::PlayButton::EnablePlayButton(kPlayGate);
  SongCore::API::PlayButton::DisablePlayButton(kPlayGate, "Map effects could not be prepared. Turn off the experimental renderer to play.");
  preparingGate = true;
}
std::unordered_map<UnityEngine::Material*, MaterialPair> materials;
std::array<SafePtr<UnityEngine::Camera>, 2> cameras;
std::array<SafePtr<GlobalNamespace::BloomPrePass>, 2> eyeBloom;
std::array<SafePtr<UnityEngine::RenderTexture>, 2> colors;
SafePtr<UnityEngine::RenderTexture> staging;
bool rendering = false, failed = false;
// The game's anti-aliasing setting while the separate-eye renderer has it
// off for a level (0.15.25); restored by Reset.
bool msaaOverridden = false;
int msaaRestoreValue = 0;
// A map whose shaders the separate-eye path cannot all translate (0.15.21,
// Transmission: 18 of 19, 'Custom/Circle' refused) still plays with the
// normal renderer; `failed` already keeps every frame on the normal path, so
// blocking the play button only made the player turn the setting off.
void FallBackToNormalRenderer(std::string const& why) {
  failed = true;
  (void)0;
  if (preparingGate) SongCore::API::PlayButton::EnablePlayButton(kPlayGate);
  preparingGate = false;
}
// 0/1: scene eyes; 2: authored mono cameras; 3/4: per-eye screen effects.
int captureEye = -1;
int blitEye = -1;
bool captureComplete = false, captureNeedsDepth = false;
SafePtr<CameraApplier> imageEffects;
std::unordered_map<UnityEngine::Material*, UnityEngine::Material*> cloneSources;
int width = 0, height = 0, format = -1;
// Remember the native source dimensions for descriptor changes. Eye targets
// always use the full source resolution; no frame-pacing scale is applied.
int sourceWidth = 0, sourceHeight = 0;
std::list<SafePtr<UnityEngine::Renderer>> sceneRenderers;
std::unordered_set<UnityEngine::Renderer*> rendererIndex;
FastRuntimeR129::ProofStamp nativeProof;
// SafePtr supports construction, not SafePtr-to-SafePtr assignment.
// Erasable registries use nodes; pending entries are only appended/cleared.
std::list<SafePtr<UnityEngine::Renderer>> nativeHazards, nativeAuditRenderers;
std::vector<SafePtr<UnityEngine::Renderer>> pendingNativeRenderers;
bool nativeDeadRenderers=false;
int lastNativePrune=-1;
std::list<SafePtr<UnityEngine::ReflectionProbe>> knownProbes;
std::unordered_set<UnityEngine::ReflectionProbe*> knownProbeIndex;
int lastProbeDiscovery=-1;
std::unordered_set<UnityEngine::Shader*> proceduralDonorObjects;

std::unordered_map<UnityEngine::Renderer*,UnityEngine::ParticleSystemRenderer*> particleRendererIndex;
std::list<SafePtr<UnityEngine::Behaviour>> sceneProjectors;
std::unordered_set<UnityEngine::Behaviour*> projectorIndex;
using MaterialList = System::Collections::Generic::List_1<UnityW<UnityEngine::Material>>;
SafePtr<MaterialList> materialList;
SceneFrame completedFrame;
std::optional<UnityEngine::RenderTextureDescriptor> mainDescriptor;
SafePtr<UnityEngine::Camera> descriptorCamera, suppressedCamera;
SafePtr<GlobalNamespace::BloomPrePass> suppressedBloom;
bool suppressedBloomEnabled = false;
int suppressedMask = 0, suppressedDepth = 0;
bool suppressed = false, descriptorHdr = false, nativeMaterialsInstalled = false;
SafePtr<UnityEngine::Camera> nativeMaterialCamera;
int xrWidth = 0, xrHeight = 0;
float xrScale = 1;
uint64_t materialEpoch = 1;
std::mutex conversionMutex;
#ifndef VIVIFY_GAME_1_45_3
using MirrorCache = System::Collections::Generic::Dictionary_2<GlobalNamespace::MirrorRendererSO_CameraTransformData,
                                                              UnityW<UnityEngine::RenderTexture>>;
#endif
struct MirrorCopy {
  SafePtr<UnityEngine::Camera> camera;
  SafePtr<GlobalNamespace::MirrorRendererSO> renderer;
  int cameraId;
};
struct MirrorSource {
  SafePtr<GlobalNamespace::MirrorRendererSO> source;
  std::list<MirrorCopy> copies;
};
std::unordered_map<GlobalNamespace::MirrorRendererSO*, MirrorSource> mirrorSources;
std::unordered_set<GlobalNamespace::MirrorRendererSO*> privateMirrors;
std::string MaterialShaderName(UnityEngine::Material* material) {
  auto found = originals.find(material);
  if (found != originals.end()) return found->second.shader;
  return IsManagedAlive(material) && IsManagedAlive(material->get_shader().unsafePtr())
             ? MaterialSpecialization::Canonical(std::string(material->get_shader()->get_name())) : "";
}

template <class T> bool Alive(T* object) { return IsManagedAlive(object); }
template <class T> void Destroy(SafePtr<T>& object) {
  if (object && Alive(object.ptr())) UnityEngine::Object::Destroy(object.ptr());
  object = nullptr;
}
UnityEngine::Shader* AssetShader(UnityEngine::Object* asset) {
  if (!Alive(asset)) return nullptr;
  if (auto* shader = il2cpp_utils::try_cast<UnityEngine::Shader>(asset).value_or(nullptr)) return shader;
  if (auto* material = il2cpp_utils::try_cast<UnityEngine::Material>(asset).value_or(nullptr)) return material->get_shader().unsafePtr();
  return nullptr;
}
void Remember(UnityEngine::Shader* shader, int mode) {
  if (!Alive(shader)) return;
  std::string name(shader->get_name());
  if (!IsDonorShaderName(name) || name.starts_with("__VivifyNativeOther__/")) return;
  if (preparedNativeWireframe && !SelectedNativeDonor(name)) return;
  auto binding = bindingCatalogs[mode].find(name);
  shaderBindings[shader] = binding == bindingCatalogs[mode].end() ? StereoBindings::All : binding->second;
  auto cameraTextures=cameraTextureCatalogs[mode].find(name);
  shaderCameraTextures[shader]=cameraTextures==cameraTextureCatalogs[mode].end()?CameraTextureUsageR138::All:cameraTextures->second;
  shader->set_hideFlags(UnityEngine::HideFlags::DontUnloadUnusedAsset);
  for (char const* prefix : {"__VivifyEye0__/", "__VivifyEye1__/", "__VivifyMono__/", "__VivifyBlitEye0__/", "__VivifyBlitEye1__/", "__VivifyNativePerspective__/"})
    if (name.starts_with(prefix)) { name.erase(0, std::string_view(prefix).size()); break; }
  name = MaterialSpecialization::Canonical(std::move(name));
  donorObjects[mode].try_emplace(shader, shader);
  if (ambiguousNames[mode].contains(name)) return;
  auto& result = shaders[mode];
  auto [found, inserted] = result.emplace(std::move(name), shader);
  if (!inserted && found->second.ptr() != shader) {
    ambiguousNames[mode].insert(found->first);
    (void)0;
    result.erase(found);
  }
}
void Collect(UnityEngine::Object* asset, int mode) {
  if (!Alive(asset)) return;
  if (auto* shader = il2cpp_utils::try_cast<UnityEngine::Shader>(asset).value_or(nullptr)) Remember(shader, mode);
  if (auto* material = il2cpp_utils::try_cast<UnityEngine::Material>(asset).value_or(nullptr))
    Remember(material->get_shader().unsafePtr(), mode);
  if (auto* prefab = il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr)) {
    for (auto* renderer : prefab->GetComponentsInChildren<UnityEngine::Renderer*>(true)) {
      if (!Alive(renderer)) continue;
      for (auto material : renderer->get_sharedMaterials())
        if (Alive(material.unsafePtr())) Remember(material->get_shader().unsafePtr(), mode);
    }
    for (auto* projector : Projectors::InChildren(prefab)) {
      if (!Alive(projector)) continue;
      auto* material = Projectors::GetMaterial(projector);
      if (Alive(material)) Remember(material->get_shader().unsafePtr(), mode);
    }
  }
}


// Shared-material snapshots are rooted while nested Camera.Render can run GC.
struct Swap {
  SafePtr<UnityEngine::Renderer> renderer;
  SafePtr<UnityEngine::Behaviour> projector;
  SafePtr<Array<UnityEngine::Material*>> original;
  std::array<SafePtr<Array<UnityEngine::Material*>>, 2> eye;
  bool installed = false, active = false;
  UnityEngine::ParticleSystemRenderer* particle = nullptr;
  bool particleWasInstanced = false;
};
bool OwnerAlive(Swap const& swap) {
  return (swap.renderer && Alive(swap.renderer.ptr())) || (swap.projector && Alive(swap.projector.ptr()));
}
void SetMaterials(Swap& swap, ArrayW<UnityEngine::Material*> array) {
  if (swap.renderer && Alive(swap.renderer.ptr())) {
    bool const trackParticle=swap.particleWasInstanced && Alive(swap.particle);
    bool keep=trackParticle;
    if (trackParticle) {
      auto original=ArrayW<UnityEngine::Material*>(swap.original.ptr());
      for (int i=0;i<array.size();++i) {
        UnityEngine::Material* material=array[i];
        if(i<original.size() && material==original[i]) continue;
        auto* shader=Alive(material)?material->get_shader().unsafePtr():nullptr;
        if(!Alive(shader)) {keep=false;break;}
        if(!proceduralDonorObjects.contains(shader)) {
          auto name=std::string(shader->get_name());
          if(std::none_of(particleCatalogs.begin(),particleCatalogs.end(),[&](auto const& c){return c.contains(name);})) {keep=false;break;}
          proceduralDonorObjects.insert(shader);
        }
      }
      if (!keep && swap.particle->get_enableGPUInstancing()) swap.particle->set_enableGPUInstancing(false);
    }
    swap.renderer->set_sharedMaterials(array);
    if(trackParticle && keep && !swap.particle->get_enableGPUInstancing()) swap.particle->set_enableGPUInstancing(true);
  } else if (swap.projector && Alive(swap.projector.ptr())) {
    if (array.size() != 1) throw std::runtime_error("projector material snapshot must have one slot");
    Projectors::SetMaterial(swap.projector.ptr(), array[0]);
  }
}
void UnwindTextureCameras();
void RestoreMaterials(std::vector<Swap>& swaps) noexcept;
struct Restore {
  std::vector<Swap>& swaps;
  CameraBindings bindings;
  bool retainMaterials = false;
  explicit Restore(std::vector<Swap>& s) : swaps(s) {}
  void Capture(UnityEngine::Camera* main) {
    bindings.Capture(main);
  }
  ~Restore() noexcept {
    UnwindTextureCameras();
    if (!retainMaterials) RestoreMaterials(swaps);
    if (!bindings.Restore()) failed = true;
    captureEye = -1; imageEffects = nullptr; rendering = false;
  }
};

using ProjectionFunction = void (*)(UnityEngine::Matrix4x4*, bool, UnityEngine::Matrix4x4*);
ProjectionFunction GetProjectionFunction() {
  static auto fn = reinterpret_cast<ProjectionFunction>(il2cpp_functions::resolve_icall("UnityEngine.GL::GetGPUProjectionMatrix_Injected"));
  return fn;
}
int CopySupport() {
  using Function = int (*)();
  static auto fn = reinterpret_cast<Function>(il2cpp_functions::resolve_icall("UnityEngine.SystemInfo::GetCopyTextureSupport"));
  return fn ? fn() : 0;
}
UnityEngine::Matrix4x4 GpuProjection(UnityEngine::Matrix4x4 projection) {
  // The managed wrapper is stripped from Quest's generated headers. Resolve
  // the engine's injected icall rather than guessing API/Y-flip conventions.
  auto fn = GetProjectionFunction();
  if (!fn) throw std::runtime_error("GPU projection icall unavailable");
  UnityEngine::Matrix4x4 result;
  fn(&projection, true, &result);
  return result;
}

// Reuse rooted arrays instead of allocating them once per material per frame.
using Matrix = UnityEngine::Matrix4x4;
struct StereoUniforms {
  std::array<SafePtr<Array<Matrix>>, 8> matrices;
  std::array<SafePtr<Array<Matrix>>, 3> blitMatrices;
  SafePtr<Array<UnityEngine::Vector4>> positions, scale;
  std::array<int, 10> ids{};
  int positionId = 0, scaleId = 0;
  bool initialized = false;
} uniforms;
void UpdateStereo(UnityEngine::Camera* main) {
  if (!uniforms.initialized) {
    char const* names[] = {"unity_StereoMatrixV", "unity_StereoMatrixP", "unity_StereoMatrixVP",
                          "unity_StereoMatrixInvV", "unity_StereoMatrixInvP", "unity_StereoMatrixInvVP",
                          "unity_StereoCameraProjection", "unity_StereoCameraInvProjection", "unity_StereoWorldToCamera", "unity_StereoCameraToWorld"};
    for (int i = 0; i != 10; ++i) uniforms.ids[i] = UnityEngine::Shader::PropertyToID(StringW(std::string(names[i])));
    for (auto& array : uniforms.matrices)
      array = static_cast<Array<Matrix>*>(ArrayW<Matrix>(static_cast<il2cpp_array_size_t>(2)));
    std::array<Matrix, 3> const draw = {Matrix::get_identity(), GpuProjection(Matrix::Ortho(0, 1, 0, 1, -1, 100)),
                                      Matrix::Inverse(GpuProjection(Matrix::Ortho(0, 1, 0, 1, -1, 100)))};
    for (int i = 0; i != 3; ++i) {
      auto values = ArrayW<Matrix>(static_cast<il2cpp_array_size_t>(2));
      values[0] = values[1] = draw[i];
      uniforms.blitMatrices[i] = static_cast<Array<Matrix>*>(values);
    }
    uniforms.positions = static_cast<Array<UnityEngine::Vector4>*>(ArrayW<UnityEngine::Vector4>(static_cast<il2cpp_array_size_t>(2)));
    uniforms.scale = static_cast<Array<UnityEngine::Vector4>*>(ArrayW<UnityEngine::Vector4>(static_cast<il2cpp_array_size_t>(2)));
    uniforms.positionId = UnityEngine::Shader::PropertyToID(u"unity_StereoWorldSpaceCameraPos");
    uniforms.scaleId = UnityEngine::Shader::PropertyToID(u"unity_StereoScaleOffset");
    uniforms.initialized = true;
  }
  for (int eye = 0; eye != 2; ++eye) {
    auto const e = UnityEngine::Camera_StereoscopicEye(eye);
    std::array<Matrix, 8> values;
    values[0] = main->GetStereoViewMatrix(e);
    values[6] = main->GetStereoProjectionMatrix(e);
    values[1] = GpuProjection(values[6]);
    values[2] = Matrix::op_Multiply(values[1], values[0]);
    values[3] = Matrix::Inverse(values[0]);
    values[4] = Matrix::Inverse(values[1]);
    values[5] = Matrix::Inverse(values[2]);
    values[7] = Matrix::Inverse(values[6]);
    for (int i = 0; i != 8; ++i) ArrayW<Matrix>(uniforms.matrices[i].ptr())[eye] = values[i];
    ArrayW<UnityEngine::Vector4>(uniforms.positions.ptr())[eye] = values[3].GetColumn(3);
    ArrayW<UnityEngine::Vector4>(uniforms.scale.ptr())[eye] = UnityEngine::Vector4(1, 1, 0, 0);
  }
}
void BindStereo(UnityEngine::Material* material, StereoBindings::Mask bindings, bool blit) {
  int const index[] = {0, 1, 2, 3, 4, 5, 6, 7, 0, 3};
  // Graphics.Blit's mesh occupies 0..1 and uses an orthographic draw transform.
  // Explicit stereo arrays bypass Unity's normal per-draw matrix update: using
  // the headset's scene VP here projects the screen quad back into the scene.
  // Camera projection/position data remain the real eyes for reconstruction.
  int const drawIndex[] = {0, 1, 1, 0, 2, 2};
  for (int i = 0; i != 10; ++i) if (StereoBindings::Needs(bindings, i)) {
    if (blit && i < 6) {
      material->SetMatrixArray(uniforms.ids[i], ArrayW<Matrix>(uniforms.blitMatrices[drawIndex[i]].ptr()));
    } else material->SetMatrixArray(uniforms.ids[i], ArrayW<Matrix>(uniforms.matrices[index[i]].ptr()));
  }
  if (StereoBindings::Needs(bindings, 10)) material->SetVectorArray(uniforms.positionId, ArrayW<UnityEngine::Vector4>(uniforms.positions.ptr()));
  if (StereoBindings::Needs(bindings, 11)) material->SetVectorArray(uniforms.scaleId, ArrayW<UnityEngine::Vector4>(uniforms.scale.ptr()));
}

UnityEngine::Shader* FindDonor(UnityEngine::Material* source, int mode) {
  auto original = originals.find(source);
  if (original == originals.end()) return nullptr;
  auto* actual = Alive(source) ? source->get_shader().unsafePtr() : nullptr;
  if (preparedNativeWireframe) {
    if (!Alive(actual)) return nullptr;
    auto name = MaterialSpecialization::Canonical(std::string(actual->get_name()));
    if (!SelectedNativeShader(name)) return nullptr;
    auto found = shaders[mode].find(name);
    return found == shaders[mode].end() ? nullptr : found->second.ptr();
  }
  // A known live authored shader assignment wins over the original capture.
  // Repaired stand-ins retain the captured shader's asset identity instead.
  bool const repaired = original->second.fallbackShader && actual == original->second.fallbackShader.ptr();
  auto identity = sourceShaderAssets.find(repaired ? original->second.sourceShader.ptr() : actual);
  if (identity == sourceShaderAssets.end()) identity = sourceShaderAssets.find(original->second.sourceShader.ptr());
  if (identity != sourceShaderAssets.end()) {
    // Unique object aliases are authoritative within matching bundles.
    // Authored asset paths bridge separately built Quest/Windows bundles.
    for (bool privateOnly : {true, false}) for (auto const& path : identity->second.paths) {
      if (path.starts_with(BundleConvert::kRenderDependencyAssetPrefix) != privateOnly) continue;
      auto found = donorAssets[mode].find(path);
      if (found != donorAssets[mode].end()) return found->second.ptr();
    }
  }
  // Official Quest and Windows bundles can have different object IDs/paths.
  // They may use a unique name when no shared asset binding exists. Remember
  // removes ambiguous names, so this never chooses between colliding shaders.
  auto const name = identity != sourceShaderAssets.end()
      ? MaterialSpecialization::Canonical(std::string(identity->second.shader->get_name())) : original->second.shader;
  auto found = shaders[mode].find(name);
  return found != shaders[mode].end() ? found->second.ptr() : nullptr;
}
// A copy of a map material made after its bundle loaded (a renderer's own
// instance) was never remembered, so it kept its original shader in both eye
// renders and shared that shader's one named screen grab: the right eye
// refracted the left eye's picture (Aether's glass rocks ghosted, and their
// per-eye grabs were never filled). Its shader is still one of the map's, so
// it is the map's material; game materials still never match.
void RememberRuntimeCopy(UnityEngine::Material* source) {
  if (originals.contains(source) || !sourceShaderAssets.contains(source->get_shader().unsafePtr())) return;
  RememberMaterial(source);
}
UnityEngine::Material* CopyMaterial(UnityEngine::Material* source, int eye) {
  if (!Alive(source) || !Alive(source->get_shader().unsafePtr())) return source;
  if (auto clone = cloneSources.find(source); clone != cloneSources.end()) source = clone->second;
  if (preparedNativeWireframe) {
    if (eye > 2 || !SelectedNativeShader(std::string(source->get_shader()->get_name()))) return source;
    RememberMaterial(source);
  } else RememberRuntimeCopy(source);
  if (!originals.contains(source)) return source; // never substitute native game materials just by name
  auto const name = MaterialShaderName(source);
  auto* donor = FindDonor(source, eye);
  if (!donor) throw std::runtime_error("missing donor shader identity: " + name);
  if (!Alive(donor) || !donor->get_isSupported())
    throw std::runtime_error("eye donor shader is unsupported: " + name);
  auto& pair = materials[source];
  if (!pair.source || pair.source.ptr() != source) pair.source = source;
  // Scene materials share one preparation snapshot. Blits can observe new
  // values between uses within that snapshot, so refresh those copies on
  // every use. A different donor also invalidates any scene snapshot.
  bool const screenEffect = eye == 3 || eye == 4;
  if (!screenEffect && pair.copies[eye] && Alive(pair.copies[eye].ptr()) &&
      pair.synchronized[eye] == materialEpoch && pair.copies[eye]->get_shader().unsafePtr() == donor)
    return pair.copies[eye].ptr();
  if (!pair.copies[eye] || !Alive(pair.copies[eye].ptr()))
    pair.copies[eye] = UnityEngine::Material::New_ctor(source);
  auto* clone = pair.copies[eye].ptr();
  clone->CopyPropertiesFromMaterial(source); // animated properties, keywords and queue
  if (clone->get_shader().unsafePtr() != donor) clone->set_shader(donor);
  auto original = originals.find(source);
  if (original != originals.end() && original->second.color && original->second.fallbackColor &&
      source->HasProperty(u"_Color")) {
    auto current = source->GetColor(u"_Color");
    auto fallback = *original->second.fallbackColor;
    // Undo the stand-in's grey tint only while it is still that exact value.
    // Later map color animations continue to win.
    if (current.r == fallback.r && current.g == fallback.g && current.b == fallback.b && current.a == fallback.a)
      clone->SetColor(u"_Color", *original->second.color);
  }
  // Preserve the source flag through the scene-eye / perspective donor only
  // when that exact isolated shader also has audited ordinary instance code.
  clone->set_enableInstancing(InstancingR121::Enabled() && !screenEffect && source->get_enableInstancing() &&
      instanceCatalogs[eye].contains(std::string(donor->get_name())));
  cloneSources[clone] = source;
  if (eye != 2 && eye != 5) {
    auto bindings = shaderBindings.find(donor);
    BindStereo(clone, bindings == shaderBindings.end() ? StereoBindings::All : bindings->second, eye == 3 || eye == 4);
  }
  pair.synchronized[eye] = materialEpoch;
  return clone;
}

// Snapshot the currently installed arrays, which can themselves be eye clones
// during a nested authored-camera callback. Resolve those back to their source
// before selecting the mono donor, then restore the exact prior arrays.
std::vector<Swap> sceneSwaps;
#ifndef VIVIFY_GAME_1_45_3
struct OrderedLayer { SafePtr<UnityEngine::GameObject> object; int original; };
struct OrderedQueue { SafePtr<UnityEngine::Material> material; int raw; };
struct OrderedHybridState {
  SafePtr<UnityEngine::Camera> main;
  std::array<SafePtr<UnityEngine::Rendering::CommandBuffer>,2> commands;
  std::array<bool,2> attached{};
  std::list<OrderedLayer> layers;
  std::list<OrderedQueue> queues;
  int mask=0;
  bool maskChanged=false,rejected=false;
} orderedHybrid;
void RestoreOrderedHybrid(UnityEngine::Camera* main) noexcept;
void ResetOrderedHybrid();
#endif

// Geometry-shader effects that stalled the game while drawn once per eye
// (0.15.47). Aether's ending explodes its terrain with a geometry shader;
// drawn twice per frame the GPU took seconds a frame and Android killed the
// game. Renderers using these shaders are turned off for the rest of the map.
std::unordered_set<std::string> suspendedGeometryShaders;
std::vector<SafePtr<UnityEngine::Renderer>> suspendedGeometryRenderers;
std::string GeometryShaderOf(UnityEngine::Material* material) {
  if (!Alive(material)) return {};
  auto remembered = originals.find(material);
  std::string name = remembered != originals.end() ? remembered->second.shader : MaterialShaderName(material);
  return separateEyeShaderNames.contains(name) ? name : std::string();
}
// Turns off a captured renderer drawing with a suspended geometry shader.
bool SuspendIfGeometry(Swap& swap) {
  if (suspendedGeometryShaders.empty() || !swap.active || !swap.renderer || !Alive(swap.renderer.ptr())) return false;
  for (auto* material : ArrayW<UnityEngine::Material*>(swap.original.ptr())) {
    if (!suspendedGeometryShaders.contains(GeometryShaderOf(material))) continue;
    swap.renderer->set_enabled(false);
    suspendedGeometryRenderers.emplace_back(swap.renderer.ptr());
    swap.active = false;
    return true;
  }
  return false;
}
// While the game is paused no eye images are drawn, and the main camera
// draws every material with its two-eye program. For a geometry or
// tessellation shader that program is the bare mesh in the pass's colour:
// Yoi Okashi's grass became a flat green patch over the pause menu
// (0.16.5). Those renderers are off while paused and back on resume.
std::vector<SafePtr<UnityEngine::Renderer>> pausedGeometryRenderers;
std::vector<std::vector<Swap>> freeTextureSwaps;
bool ShadowsDisabled() {
  // Getters are stripped from the generated managed API. The Unity 2021.3
  // native bindings return scalar values. Missing bindings mean unknown.
  using Shadows = int (*)(); using Distance = float (*)();
  static auto shadows = reinterpret_cast<Shadows>(il2cpp_functions::resolve_icall("UnityEngine.QualitySettings::get_shadows"));
  static auto distance = reinterpret_cast<Distance>(il2cpp_functions::resolve_icall("UnityEngine.QualitySettings::get_shadowDistance"));
  return (shadows && shadows() == 0) || (distance && distance() <= 0);
}
void PrepareEyeMaterials(std::vector<Swap>& swaps, bool mono) {

  ++materialEpoch;
  // Each source material is synchronized once per eye and snapshot, including
  // when many terrain renderers share it. Blit copies remain per-use.
  std::array<std::unordered_map<UnityEngine::Material*, UnityEngine::Material*>, 2> snapshot;
  for (auto& swap : swaps) {
    if (!swap.active) continue;
    auto saved = ArrayW<UnityEngine::Material*>(swap.original.ptr());
    for (int eye = 0; eye != (mono ? 1 : 2); ++eye) {
      if (!swap.eye[eye] || ArrayW<UnityEngine::Material*>(swap.eye[eye].ptr()).size() != saved.size())
        swap.eye[eye] = static_cast<Array<UnityEngine::Material*>*>(ArrayW<UnityEngine::Material*>(static_cast<il2cpp_array_size_t>(saved.size())));
      auto array = ArrayW<UnityEngine::Material*>(swap.eye[eye].ptr());
      for (int i = 0; i < saved.size(); ++i) {
        UnityEngine::Material* source = saved[i];
        auto [it, inserted] = snapshot[eye].try_emplace(source, nullptr);
        if (inserted) it->second = CopyMaterial(source, mono ? 2 : eye);
        array[i] = it->second;
      }
    }
  }
  (void)0;
}
// Only use generated, nonvirtual IL2CPP methods with matching arity. The
// Quest 1.40.8 metadata declares each of these as a nongeneric instance
// method; the native signature takes the receiver and trailing MethodInfo.
// Resolve by metadata, never by a fixed offset. If unavailable, keep the
// original managed wrapper path. Do not retain native Unity object handles.
#ifndef VIVIFY_GAME_1_45_3
template<auto Method, class Fn, unsigned Arity = 0, bool Static = false>
struct DirectRendererMethod {
  MethodInfo const* info = nullptr;
  Fn fn = nullptr;
  DirectRendererMethod() noexcept {
    try {
      info = il2cpp_utils::il2cpp_type_check::MetadataGetter<Method>::methodInfo();
      if (info && info->methodPointer && !info->is_generic && !info->is_inflated && info->parameters_count == Arity &&
          !(info->flags & METHOD_ATTRIBUTE_VIRTUAL) &&
          ((info->flags & METHOD_ATTRIBUTE_STATIC) != 0) == Static)
        fn = reinterpret_cast<Fn>(info->methodPointer);
    } catch (...) { info = nullptr; fn = nullptr; }
  }
};
struct AetherRendererAccess {
  DirectRendererMethod<&UnityEngine::Object::op_Implicit_bool, bool(*)(UnityEngine::Object*, MethodInfo const*), 1, true> alive;
  DirectRendererMethod<&UnityEngine::Renderer::get_enabled, bool(*)(UnityEngine::Renderer*, MethodInfo const*)> enabled;
  DirectRendererMethod<&UnityEngine::Component::get_gameObject, UnityEngine::GameObject*(*)(UnityEngine::Component*, MethodInfo const*)> object;
  DirectRendererMethod<&UnityEngine::GameObject::get_activeInHierarchy, bool(*)(UnityEngine::GameObject*, MethodInfo const*)> active;
  DirectRendererMethod<&UnityEngine::GameObject::get_layer, int32_t(*)(UnityEngine::GameObject*, MethodInfo const*)> layer;
  DirectRendererMethod<&UnityEngine::Renderer::GetMaterialCount, int32_t(*)(UnityEngine::Renderer*, MethodInfo const*)> count;
  DirectRendererMethod<&UnityEngine::Renderer::GetSharedMaterial, UnityEngine::Material*(*)(UnityEngine::Renderer*, MethodInfo const*)> single;
  DirectRendererMethod<&UnityEngine::Renderer::GetSharedMaterials, void(*)(UnityEngine::Renderer*, MaterialList*, MethodInfo const*), 1> all;
  bool Ready() const { return alive.fn && enabled.fn && object.fn && active.fn && layer.fn && count.fn && single.fn && all.fn; }
};
AetherRendererAccess* FastRendererAccess(bool requested) {
  if (!requested) return nullptr;
  static AetherRendererAccess access;
  return access.Ready() ? &access : nullptr;
}
#else
struct AetherRendererAccess {};
AetherRendererAccess* FastRendererAccess(bool) { return nullptr; }
#endif
bool RendererAlive(UnityEngine::Object* object, AetherRendererAccess* fast) {
#ifndef VIVIFY_GAME_1_45_3
  if (fast) return object && fast->alive.fn(object, fast->alive.info);
#endif
  return Alive(object);
}
bool RendererVisible(UnityEngine::Renderer* renderer, uint32_t mask, bool noShadows, AetherRendererAccess* fast) {
#ifndef VIVIFY_GAME_1_45_3
  if (fast) {
    if (!fast->enabled.fn(renderer, fast->enabled.info)) return false;
    auto* go = fast->object.fn(renderer, fast->object.info);
    return RendererAlive(go, fast) && fast->active.fn(go, fast->active.info) &&
           NeedsCameraMaterials(mask, fast->layer.fn(go, fast->layer.info), noShadows);
  }
#endif
  if (!renderer->get_enabled()) return false;
  auto* go = renderer->get_gameObject().unsafePtr();
  return Alive(go) && go->get_activeInHierarchy() && NeedsCameraMaterials(mask, go->get_layer(), noShadows);
}
// Borrow the list only until the next material query. Multi-slot renderers
// retain every slot; a single slot avoids the managed List fill entirely.
struct RendererMaterials {
  int count = 0;
  UnityEngine::Material* single = nullptr;
  bool one = false;
  bool directList = false;
  UnityEngine::Material* At(int i) const {
    if (one) return single;
    if (directList) return materialList->__cordl_internal_get__items()[i].unsafePtr();
    return materialList->get_Item(i).unsafePtr();
  }
};
RendererMaterials ReadRendererMaterials(UnityEngine::Renderer* renderer, AetherRendererAccess* fast) {
#ifndef VIVIFY_GAME_1_45_3
  if (fast) {
    int n = fast->count.fn(renderer, fast->count.info);
    if (n == 0) return {};
    if (n == 1) return {1, fast->single.fn(renderer, fast->single.info), true, false};
    if (!materialList) materialList = MaterialList::New_ctor();
    fast->all.fn(renderer, materialList.ptr(), fast->all.info);
    auto const size = materialList->__cordl_internal_get__size();
    auto const& items = materialList->__cordl_internal_get__items();
    if (size >= 0 && (size == 0 || (items && static_cast<size_t>(size) <= items.size())))
      return {size, nullptr, false, true};
  }
#endif
  if (!materialList) materialList = MaterialList::New_ctor();
  renderer->GetSharedMaterials(materialList.ptr());
  return {materialList->get_Count(), nullptr, false, false};
}
void CaptureMaterials(std::vector<Swap>& swaps, UnityEngine::Camera* camera, bool optimizeAether = false) {

  ++nativeCheckEpoch;
  bool const noShadows = ShadowsDisabled();
  uint32_t const mask = Alive(camera) ? static_cast<uint32_t>(camera->get_cullingMask()) : ~uint32_t(0);
  for (auto& swap : swaps) swap.active = false;
  auto* fast = FastRendererAccess(optimizeAether || (!preparedNativeWireframe && !FastRuntimeR129::Strict()));
  size_t used = 0;
  for (auto it = sceneRenderers.begin(); it != sceneRenderers.end();) {
    auto* renderer = it->ptr();
    if (!RendererAlive(renderer, fast)) { rendererIndex.erase(renderer); particleRendererIndex.erase(renderer); it = sceneRenderers.erase(it); continue; }
    ++it;
    if (!RendererVisible(renderer, mask, noShadows, fast)) continue;
    auto const read = ReadRendererMaterials(renderer, fast);
    int const count = read.count;
    // These renderers are registered map/replacement instances. An unknown
    // material must participate in classification, never disappear from the
    // proof and accidentally authorize native rendering.
    if (count == 0) continue;
    if (preparedNativeWireframe) {
      bool wanted = false;
      for (int i=0; i<count; ++i) {
        auto* material=read.At(i);
        if (!Alive(material) || !Alive(material->get_shader().unsafePtr())) continue;
        if (SelectedNativeShader(std::string(material->get_shader()->get_name()))) {
          RememberMaterial(material); wanted=true;
        }
      }
      if (!wanted) continue;
    }
    if (used == swaps.size()) swaps.emplace_back();
    auto& swap = swaps[used++];
    if (!swap.renderer || swap.renderer.ptr() != renderer) swap.renderer = renderer;
    swap.particle=nullptr; swap.particleWasInstanced=false;
    if(auto p=particleRendererIndex.find(renderer);p!=particleRendererIndex.end()&&Alive(p->second)) {
      swap.particle=p->second; swap.particleWasInstanced=p->second->get_enableGPUInstancing();
    }
    if (swap.projector) swap.projector = nullptr;
    swap.active = true;
    auto arrayFor = [count](SafePtr<Array<UnityEngine::Material*>>& storage) {
      if (!storage || ArrayW<UnityEngine::Material*>(storage.ptr()).size() != count)
        storage = static_cast<Array<UnityEngine::Material*>*>(ArrayW<UnityEngine::Material*>(static_cast<il2cpp_array_size_t>(count)));
      return ArrayW<UnityEngine::Material*>(storage.ptr());
    };
    auto saved = arrayFor(swap.original);
    for (int i = 0; i < count; ++i) saved[i] = read.At(i);

  }
  if (preparedNativeWireframe) return;
  // A Projector is not a Renderer. Its own GameObject layer does not select
  // which receiver layers it projects onto, so do not cull it by that layer.
  for (auto it = sceneProjectors.begin(); it != sceneProjectors.end();) {
    auto* projector = it->ptr();
    if (!Alive(projector)) { projectorIndex.erase(projector); it = sceneProjectors.erase(it); continue; }
    ++it;
    if (!projector->get_enabled() || !projector->get_gameObject()->get_activeInHierarchy()) continue;
    auto* material = Projectors::GetMaterial(projector);
    if (!Alive(material)) continue;
    if (used == swaps.size()) swaps.emplace_back();
    auto& swap = swaps[used++];
    if (swap.renderer) swap.renderer = nullptr;
    swap.particle=nullptr; swap.particleWasInstanced=false;
    if (!swap.projector || swap.projector.ptr() != projector) swap.projector = projector;
    swap.active = true;
    if (!swap.original || ArrayW<UnityEngine::Material*>(swap.original.ptr()).size() != 1)
      swap.original = static_cast<Array<UnityEngine::Material*>*>(ArrayW<UnityEngine::Material*>(static_cast<il2cpp_array_size_t>(1)));
    ArrayW<UnityEngine::Material*>(swap.original.ptr())[0] = material;
  }
  // Keep inactive slots rooted for reuse as pooled notes enter/leave the scene.
}
void RestoreMaterials(std::vector<Swap>& swaps) noexcept {
  for (auto& swap : swaps) try {
    if (swap.installed && OwnerAlive(swap) && swap.original)
      SetMaterials(swap, ArrayW<UnityEngine::Material*>(swap.original.ptr()));
    swap.installed = false;
  } catch (...) { failed = true; (void)0; }
}
struct TextureCameraScope {
  explicit TextureCameraScope(void const* value) : owner(value) {}
  void const* owner;
  std::vector<Swap> swaps;
  CameraBindings bindings;
  bool donors = false;
};
std::list<TextureCameraScope> textureScopes;
void RestoreTextureScope(TextureCameraScope& scope) {
  RestoreMaterials(scope.swaps);
  if (!scope.bindings.Restore()) {
    (void)0;
    if (scope.donors) failed = true;
  }
}
void UnwindTextureCameras() {
  while (!textureScopes.empty()) {
    RestoreTextureScope(textureScopes.back());
    if (textureScopes.back().donors) freeTextureSwaps.push_back(std::move(textureScopes.back().swaps));
    textureScopes.pop_back();
  }
}

// What each eye's renamed GrabPass texture holds right after that eye drew
// (0.15.39), every 2 s while the eyes are drawn separately. Aether's glass
// rocks ghost and smear only on this route; the map's grab is named
// ("_GrabTexture1"), Unity grabs a name once per frame, and each eye's copy of
// the shader grabs "<name>__VivifyEye<N>". Whether that texture is fresh this
// frame (a new texture each frame, or the same one kept), its size, and
// whether it is the eye's own target tell a stale grab from one read while
// being drawn into.


// Per-eye screen grabs (0.15.49). Unity takes a named GrabPass ("_GrabTexture1")
// once a frame, so on this route the second eye's glass refracted the first
// eye's image: Aether's flat ghost inside its glass rocks while the rift kept
// the scene here. Each eye camera now copies its own image and binds it under
// the map's grab names (and their per-eye donor names) at two points: before
// the opaque pass, where Aether's glass (queues 1050-1900) takes its grab, and
// before the transparent pass, for shockwaves (queue 3002). Unity's own grab
// is skipped on the second eye, so that eye keeps its own copy.
std::array<std::array<SafePtr<UnityEngine::RenderTexture>, 2>, 2> grabCopies;
std::array<std::array<SafePtr<UnityEngine::Rendering::CommandBuffer>, 2>, 2> grabCommands;
std::array<std::array<std::set<std::string>, 2>, 2> grabCommandNames;
std::array<std::array<UnityEngine::RenderTexture*, 2>, 2> grabCommandTargets{};
std::array<std::array<bool, 2>, 2> grabCommandResolved{};
bool grabSceneBoundary = false;
bool ReferenceGrabMap() { auto& runtime=Runtime::Instance();return preparedReferenceGrab && runtime.UsingPcConversion() && preparedLevel==runtime.SelectedLevelPath(); }
bool AuthoredOnlyGrabMap() {
  auto& runtime = Runtime::Instance();
  return preparedAether && preparedLevel == runtime.SelectedLevelPath() && runtime.UsingPcConversion();
}
std::set<std::string> PlainGrabNames() {
  auto names = ActiveGrabNames();
  // Unnamed GrabPass keeps its authored capture, not an early manual copy.
  if (ReferenceGrabMap()) names.insert("_GrabTexture");
  return names;
}
bool OwnedGrab(UnityEngine::Texture* texture) {
  if (!texture) return false;
  for (auto const& eye : grabCopies) for (auto const& copy : eye)
    if (copy && texture == static_cast<UnityEngine::Texture*>(copy.ptr())) return true;
  return false;
}
bool UsableNativeGrab(UnityEngine::Texture* texture) {
  if (!Alive(texture) || OwnedGrab(texture)) return false;
  auto* rt = il2cpp_utils::try_cast<UnityEngine::RenderTexture>(texture).value_or(nullptr);
  if (!Alive(rt)) return true;
  auto d = rt->get_descriptor();
  return GrabLifecycle::RestoreSaved(true, false, true, rt->IsCreated(),
      d.get_dimension() == UnityEngine::Rendering::TextureDimension::Tex2DArray, d.get_volumeDepth());
}
void ClearStaleNativeGrabs() {
  if (!ReferenceGrabMap()) return;
  for (auto const& name : PlainGrabNames()) try {
    auto* texture = UnityEngine::Shader::GetGlobalTexture(StringW(name)).unsafePtr();
    if (Alive(texture) && !UsableNativeGrab(texture)) {
      UnityEngine::Shader::SetGlobalTexture(StringW(name), static_cast<UnityEngine::Texture*>(nullptr));
      (void)0;
    }
  } catch (...) { (void)0; }
}
void RetireGrabCopy(int eye, int point) {
  auto& texture = grabCopies[eye][point];
#ifndef VIVIFY_GAME_1_45_3
  if (grabCommands[eye][point]) grabCommands[eye][point]->Clear();
  if (texture && Alive(texture.ptr())) {
    // Only unbind textures we own, never another camera's authored capture.
    for (auto const& name : NativeGrabFix::BindingNames(grabCommandNames[eye][point])) try {
      auto* current = UnityEngine::Shader::GetGlobalTexture(StringW(name)).unsafePtr();
      if (current == static_cast<UnityEngine::Texture*>(texture.ptr()))
        UnityEngine::Shader::SetGlobalTexture(StringW(name), static_cast<UnityEngine::Texture*>(nullptr));
    } catch (...) { (void)0; }
  }
#endif
  if (texture && Alive(texture.ptr())) { texture->Release(); UnityEngine::Object::Destroy(texture.ptr()); }
  texture = nullptr;
  grabCommandTargets[eye][point] = nullptr;
  grabCommandResolved[eye][point] = false;
  grabCommandNames[eye][point].clear();
}
void ReleaseGrabCopies() {
  for (int eye = 0; eye < 2; ++eye) for (int point = 0; point < 2; ++point) RetireGrabCopy(eye, point);
  grabCommandTargets = {}; grabCommandNames = {}; grabCommandResolved = {};
}
void InstallEyeGrabs(UnityEngine::Camera* camera, int eye, UnityEngine::RenderTexture* target) {
#ifndef VIVIFY_GAME_1_45_3
  if (eye < 0 || eye > 1 || !Alive(camera) || !Alive(target)) return;
  // Diagnostic: do not copy the framebuffer before opaque/alpha for Aether.
  // The actual authored GrabPass must populate its own per-eye donor name.
  if (AuthoredOnlyGrabMap() || (preparedNativeWireframe && !Runtime::Instance().HasNativeResolvedGrabCandidate())) return;
  auto names = ActiveGrabNames();
  // Ignore obsolete authored-capture aliases if an old scan is still present.
  std::erase_if(names, [](auto const& name) { return NativeGrabFix::AuthoredCaptureName(name); });
  if (names.empty()) return;
  using RTI = UnityEngine::Rendering::RenderTargetIdentifier;
  constexpr int32_t kPoints[2] = {
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_BeforeForwardOpaque),
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_BeforeForwardAlpha)};
  for (int point = 0; point != 2; ++point) {
    auto& copy = grabCopies[eye][point];
    if (!copy || !Alive(copy.ptr()) || copy->get_width() != target->get_width() ||
        copy->get_height() != target->get_height() || !copy->IsCreated() ||
        copy->get_descriptor().get_graphicsFormat() != target->get_descriptor().get_graphicsFormat()) {
      RetireGrabCopy(eye, point);
      auto descriptor = target->get_descriptor();
      descriptor.set_depthBufferBits(0); descriptor.set_msaaSamples(1);
      descriptor.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
      descriptor.set_useMipMap(false); descriptor.set_autoGenerateMips(false);
      auto* texture = UnityEngine::RenderTexture::New_ctor(descriptor);
      texture->set_name(eye == 0 ? u"Vivify Eye Grab Left" : u"Vivify Eye Grab Right");
      texture->set_hideFlags(UnityEngine::HideFlags::HideAndDontSave);
      if (!texture->Create()) { UnityEngine::Object::Destroy(texture); copy = nullptr; return; }
      copy = texture;
    }
    auto& command = grabCommands[eye][point];
    if (!command) command = UnityEngine::Rendering::CommandBuffer::New_ctor();
    auto* cb = command.ptr();
    // CurrentActive is evaluated when the buffer executes, not when recorded.
    bool const resolved=Runtime::Instance().HasNativeResolvedGrabCandidate();
    if (grabCommandTargets[eye][point] != copy.ptr() || grabCommandNames[eye][point] != names || grabCommandResolved[eye][point] != resolved) {
    cb->Clear();
    RTI source{};
    source._ctor(UnityEngine::Rendering::BuiltinRenderTextureType::CurrentActive);
    auto destination = RTI::op_Implicit___UnityEngine__Rendering__RenderTargetIdentifier(copy.ptr());
    cb->Blit(source, destination);
    for (auto const& name : names) {
      cb->SetGlobalTexture(StringW(name), destination);
      cb->SetGlobalTexture(StringW(name + "__VivifyEye" + std::to_string(eye)), destination);
      if(name=="_GrabTexture1" && resolved)
        cb->SetGlobalTexture(StringW(NativeGrabFix::ResolvedEyeName(name,eye)), destination);
    }
    grabCommandTargets[eye][point] = copy.ptr();
    grabCommandNames[eye][point] = names;
    grabCommandResolved[eye][point] = resolved;
    }
    camera->AddCommandBuffer(UnityEngine::Rendering::CameraEvent(kPoints[point]), cb);
  }
#endif
}

void EnsureTargets(UnityEngine::RenderTextureDescriptor descriptor) {
  int const nextFormat = descriptor.get_graphicsFormat().value__;
  // Fixed full-resolution targets; never reduce quality based on frame time.
  int const nextWidth = std::max(16, descriptor.get_width());
  int const nextHeight = std::max(16, descriptor.get_height());
  sourceWidth = descriptor.get_width(); sourceHeight = descriptor.get_height();
  if (width == nextWidth && height == nextHeight && format == nextFormat &&
      colors[0] && colors[1] && colors[0]->IsCreated() && colors[1]->IsCreated()) return;
  for (auto& texture : colors) { if (texture) texture->Release(); Destroy(texture); }
  if (staging) staging->Release();
  Destroy(staging);
  (void)0;
  width = nextWidth; height = nextHeight; format = nextFormat;
  descriptor.set_width(nextWidth); descriptor.set_height(nextHeight);
  descriptor.set_msaaSamples(1); descriptor.set_depthBufferBits(0);
  descriptor.set_useMipMap(false); descriptor.set_autoGenerateMips(false);
  descriptor.set_useDynamicScale(false); descriptor.set_vrUsage(UnityEngine::VRTextureUsage::None);
  descriptor.set_dimension(UnityEngine::Rendering::TextureDimension::Tex2D);
  descriptor.set_volumeDepth(1); descriptor.set_depthBufferBits(24);
  descriptor.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
  for (auto& texture : colors) {
    texture = ClampWrap(UnityEngine::RenderTexture::New_ctor(descriptor));
    texture->set_name(&texture == &colors[0] ? u"Vivify Eye Color Left" : u"Vivify Eye Color Right");
    if (!texture->Create()) throw std::runtime_error("could not create ordinary eye target");
  }
}

void SyncEyeBloom(UnityEngine::Camera* main, UnityEngine::Camera* eyeCamera, int eye) {
  auto* prior = eyeBloom[eye] ? eyeBloom[eye].ptr() : nullptr;
  auto* copy = SyncCameraBloom(main, eyeCamera, prior);
  eyeBloom[eye] = copy;
}
} // namespace

bool IsPrivateMirror(GlobalNamespace::MirrorRendererSO* renderer) { return privateMirrors.contains(renderer); }
GlobalNamespace::MirrorRendererSO* MirrorForCurrentCamera(GlobalNamespace::MirrorRendererSO* source) {
#ifdef VIVIFY_GAME_1_45_3
  // 1.45.3 (URP) has no MirrorRendererSO render hooks to call this.
  return source;
#else
  auto& runtime = Runtime::Instance();
  if (!GetExperimentalSeparateEye() || !Alive(source) || privateMirrors.contains(source) ||
      !runtime.GetCurrentBeatmapData() || runtime.IsResetting() || runtime.IsRenderSuspended()) return source;
  auto* camera = UnityEngine::Camera::get_current().unsafePtr();
  if (!Alive(camera)) return source;
  auto& entry = mirrorSources[source]; entry.source = source;
  int const id = camera->GetInstanceID();
  auto at = std::find_if(entry.copies.begin(), entry.copies.end(), [&](auto const& item) {
    return item.camera.ptr() == camera && item.cameraId == id && item.renderer && Alive(item.renderer.ptr());
  });
  if (at == entry.copies.end()) {
    auto* copy = UnityEngine::Object::Instantiate<GlobalNamespace::MirrorRendererSO*>(source);
    if (!Alive(copy)) throw std::runtime_error("could not create a camera-specific mirror cache");
    copy->set_hideFlags(UnityEngine::HideFlags::HideAndDontSave);
    // Never inherit a mutable dictionary, camera or temporary texture from
    // the source, even if Unity changes its ScriptableObject clone rules.
    copy->____renderTextures = MirrorCache::New_ctor();
    copy->____mirrorCamera = nullptr;
    copy->____bloomPrePassRenderTexture = nullptr;
    privateMirrors.insert(copy);
    entry.copies.emplace_back(MirrorCopy{camera, copy, id});
    at = std::prev(entry.copies.end());
    (void)0;
  }
  auto* copy = at->renderer.ptr();
  // Follow the source's live quality/settings values, while each copy retains
  // its own camera, render textures and native lifecycle.
  copy->____reflectLayers = source->____reflectLayers;
  copy->____stereoTextureWidth = source->____stereoTextureWidth;
  copy->____stereoTextureHeight = source->____stereoTextureHeight;
  copy->____monoTextureWidth = source->____monoTextureWidth;
  copy->____monoTextureHeight = source->____monoTextureHeight;
  copy->____maxAntiAliasing = source->____maxAntiAliasing;
  copy->____disableDepthTexture = source->____disableDepthTexture;
  copy->____enableBloomPrePass = source->____enableBloomPrePass;
  copy->____bloomPrePassRenderer = source->____bloomPrePassRenderer;
  copy->____bloomPrePassEffect = source->____bloomPrePassEffect;
  copy->____clearDepthShader = source->____clearDepthShader;
  return copy;
#endif
}
std::vector<GlobalNamespace::MirrorRendererSO*> MirrorCopies(GlobalNamespace::MirrorRendererSO* source) {
  std::vector<GlobalNamespace::MirrorRendererSO*> result;
  auto found = mirrorSources.find(source);
  if (found == mirrorSources.end()) return result;
  auto& copies = found->second.copies;
  for (auto it = copies.begin(); it != copies.end();) {
    if (!it->renderer || !Alive(it->renderer.ptr()) || !it->camera || !Alive(it->camera.ptr()) ||
        it->camera->GetInstanceID() != it->cameraId) {
      if (it->renderer && Alive(it->renderer.ptr())) UnityEngine::Object::Destroy(it->renderer.ptr());
      privateMirrors.erase(it->renderer.ptr()); it = copies.erase(it);
    } else { result.push_back(it->renderer.ptr()); ++it; }
  }
  return result;
}
void ForgetMirrorCopies(GlobalNamespace::MirrorRendererSO* source) {
  auto found = mirrorSources.find(source);
  if (found == mirrorSources.end()) return;
  auto copies = std::move(found->second.copies);
  mirrorSources.erase(found);
  for (auto& copy : copies) {
    privateMirrors.erase(copy.renderer.ptr());
    if (copy.renderer && Alive(copy.renderer.ptr())) UnityEngine::Object::Destroy(copy.renderer.ptr());
  }
}

bool NativeDonorShader(std::string const& name) { return NativeWireframeDonors() && SelectedNativeShader(name); }
bool UsesReferenceProjection() { return ReferenceGrabMap(); }

bool NativeWireframeDonors() {
  return preparedNativeWireframe && !failed && !preparedGeometryNames.empty() && preparedLevel == Runtime::Instance().SelectedLevelPath();
}

void RememberMaterial(UnityEngine::Material* material) {
  if (!GetExperimentalSeparateEye() || !Alive(material) || originals.contains(material)) return;
  auto* shader = material->get_shader().unsafePtr();
  if (!Alive(shader)) return;
  if (preparedNativeWireframe && !SelectedNativeShader(std::string(shader->get_name()))) return;
  OriginalMaterial info; info.source = material; info.sourceShader = shader;
  info.shader = MaterialSpecialization::Canonical(std::string(shader->get_name()));
  if (material->HasProperty(u"_Color")) info.color = material->GetColor(u"_Color");
  originals.emplace(material, std::move(info));
}
void RememberAsset(UnityEngine::Object* asset, std::string const& bundlePath) {
  if (!GetExperimentalSeparateEye() || bundlePath.empty()) return;
  auto* shader = AssetShader(asset);
  if (!Alive(shader) || IsDonorShaderName(std::string(shader->get_name()))) return;
  auto [at, inserted] = sourceShaderAssets.try_emplace(shader, SourceShaderAsset{shader, {bundlePath}});
  if (!inserted && std::find(at->second.paths.begin(), at->second.paths.end(), bundlePath) == at->second.paths.end())
    at->second.paths.push_back(bundlePath);
}
void RememberRenderers(UnityEngine::GameObject* root) {

  if (!GetExperimentalSeparateEye() || !Alive(root)) return;
  for (auto* renderer : root->GetComponentsInChildren<UnityEngine::Renderer*>(true)) {
    if (!Alive(renderer)) continue;
    if (rendererIndex.emplace(renderer).second) {
      sceneRenderers.emplace_back(renderer);
      if (nativeProof.frame>=0) pendingNativeRenderers.emplace_back(renderer);
    }
  }
  if (InstancingR121::Enabled() && !preparedNativeWireframe && Runtime::Instance().UsingPcConversion())
    for (auto* particle : root->GetComponentsInChildren<UnityEngine::ParticleSystemRenderer*>(true))
      if (Alive(particle)) particleRendererIndex[particle]=particle;
  for (auto* projector : Projectors::InChildren(root))
    if (Alive(projector) && projectorIndex.emplace(projector).second) sceneProjectors.emplace_back(projector);
}
void InvalidateNativeProof() {
  nativeProof.Invalidate();nativeHazards.clear();pendingNativeRenderers.clear();
  nativeAuditRenderers.clear();
}
void RememberReflectionProbe(UnityEngine::ReflectionProbe* probe) {
  if (Alive(probe) && knownProbeIndex.emplace(probe).second) knownProbes.emplace_back(probe);
}
static bool HasRealtimeProbes() {

  if (FastRuntimeR129::Strict()) {
    for (auto* probe:UnityEngine::Object::FindObjectsOfType<UnityEngine::ReflectionProbe*>())
      if (Alive(probe) && probe->get_enabled() && probe->get_mode().value__==1) return true;
    return false;
  }
  int const frame=UnityEngine::Time::get_frameCount();
  if (FastRuntimeR129::Due(frame,lastProbeDiscovery,FastRuntimeR129::ProbeDiscoveryFrames)) {
    lastProbeDiscovery=frame;
    for (auto* probe:UnityEngine::Object::FindObjectsOfType<UnityEngine::ReflectionProbe*>()) RememberReflectionProbe(probe);
  }
  for (auto it=knownProbes.begin();it!=knownProbes.end();) {
    auto* p=it->ptr();
    if(!Alive(p)){knownProbeIndex.erase(p);it=knownProbes.erase(it);continue;}
    ++it;
    if(p->get_enabled() && p->get_mode().value__==1) {
      auto* go=p->get_gameObject().unsafePtr();
      if(Alive(go)&&go->get_activeInHierarchy())return true;
    }
  }
  return false;
}
void RememberFallback(UnityEngine::Material* material) {
  auto original = originals.find(material);
  if (original != originals.end() && Alive(material)) {
    original->second.fallbackShader = material->get_shader().unsafePtr();
    if (material->HasProperty(u"_Color")) original->second.fallbackColor = material->GetColor(u"_Color");
  }
}
void NoteTextureCameras() {} // Authored cameras now use their own scoped mono donors.

bool BeginTextureCamera(void const* owner, UnityEngine::Camera* camera) {

  auto& runtime = Runtime::Instance();
  if (!GetExperimentalSeparateEye() || failed || !preflightComplete || !ready[2] ||
      preparedLevel != runtime.SelectedLevelPath() || runtime.IsResetting() ||
      runtime.IsRenderSuspended() || runtime.IsMultiplayerGameplayForEyeRenderer()) return false;
  if (std::any_of(textureScopes.begin(), textureScopes.end(), [owner](auto const& scope) { return scope.owner == owner; })) return true;
  textureScopes.emplace_back(owner);
  auto& scope = textureScopes.back();
  scope.donors = true;
  if (!freeTextureSwaps.empty()) { scope.swaps = std::move(freeTextureSwaps.back()); freeTextureSwaps.pop_back(); }

  auto reportFailure = [&]() {
    RestoreTextureScope(scope); textureScopes.pop_back(); failed = true;
    (void)0;
  };
  try {
    // Texture cameras can overwrite parent depth, screen and bloom state.
    // Do not restore authored render-target contents or custom shader globals.
    scope.bindings.Capture(camera);
    (void)0;
    CaptureMaterials(scope.swaps, camera);

    PrepareEyeMaterials(scope.swaps, true);

    for (auto& swap : scope.swaps) if (swap.active && OwnerAlive(swap)) {
      auto next=ArrayW<UnityEngine::Material*>(swap.eye[0].ptr());
      auto saved=ArrayW<UnityEngine::Material*>(swap.original.ptr());
      bool identical=next.size()==saved.size();
      for(int i=0;identical && i<saved.size();++i) identical=next[i]==saved[i];
      if(identical)continue;
      swap.installed = true;
      SetMaterials(swap, next);
    }
    return true;
  } catch (Vivify::CSharpException const& ex) {
    reportFailure();
  } catch (std::exception const& ex) {
    reportFailure();
  } catch (...) { reportFailure(); }
  return false;
}
bool BeginTextureCameraBindings(void const* owner, UnityEngine::Camera* camera) {
  auto& runtime = Runtime::Instance();
  if (!Alive(camera) || !Alive(camera->get_targetTexture().unsafePtr()) ||
      runtime.GetCurrentBeatmapData() == nullptr || runtime.IsResetting() ||
      runtime.IsRenderSuspended() || runtime.IsMultiplayerGameplayForEyeRenderer()) return false;
  if (std::any_of(textureScopes.begin(), textureScopes.end(), [owner](auto const& scope) { return scope.owner == owner; })) return true;
  textureScopes.emplace_back(owner);
  auto& scope = textureScopes.back();
  try {
    scope.bindings.Capture(camera);
    (void)0;
    return true;
  } catch (...) {
    (void)0;
    RestoreTextureScope(scope);
    textureScopes.pop_back();
    return false;
  }
}
void RecoverTextureCameraScopes() {
  // Called at a frame or main-camera boundary, never within an explicit-eye pass.
  if (!rendering && blitEye < 0 && !textureScopes.empty()) {
    (void)0;
    UnwindTextureCameras();
  }
}
void EndTextureCamera(void const* owner) {
  auto at = std::find_if(textureScopes.begin(), textureScopes.end(), [owner](auto const& scope) { return scope.owner == owner; });
  if (at == textureScopes.end()) return;
  // Unwind inner scopes first even if Unity disables/destroys an outer camera.
  while (!textureScopes.empty()) {
    bool const last = textureScopes.back().owner == owner;
    RestoreTextureScope(textureScopes.back());
    if (textureScopes.back().donors) freeTextureSwaps.push_back(std::move(textureScopes.back().swaps));
    textureScopes.pop_back();
    if (last) break;
  }
}
bool CanUseNativeMaterial(UnityEngine::Material* source) {
  if (!source) return true; // unshaded passthrough blit
  if (preparedNativeWireframe) {
    if (!Alive(source) || !Alive(source->get_shader().unsafePtr())) return false;
    bool const wire=SelectedNativeShader(std::string(source->get_shader()->get_name()));
    return !wire;
  }
  if (!completeStageInfo || !Alive(source)) return false;
  // A renderer-created material using the exact loaded map shader is not
  // unknown provenance. Preserve all stage/identity checks below.
  if (!originals.contains(source)) RememberRuntimeCopy(source);
  auto original = originals.find(source);
  if (original == originals.end()) return false; // unknown provenance is conservative
  if (WireframeMap() && WireframePolicy::Shader(original->second.shader)) return false;
  auto* shader = source->get_shader().unsafePtr();
  // Callbacks can replace a material's shader after this capture epoch was
  // classified. A cached native permission only belongs to the proven source
  // shader; recheck that live identity before taking the cached shortcut.
  if (!Alive(shader) || shader != original->second.sourceShader.ptr()) return false;
  auto cached = nativeChecks.find(source);
  if (cached != nativeChecks.end() && cached->second.epoch == nativeCheckEpoch) return cached->second.compatible;
  NativeMaterialConditions material;
  material.completeStageInfo = completeStageInfo; material.rememberedSource = true;
  // The scene path draws a material when its validated tessellation pair adds
  // the requested hull/domain stages (untranslated tessellation alone cannot
  // justify extra scene draws), and -- since 0.15.31 -- whenever its shader
  // has a geometry stage. The native two-eye program cannot give a geometry
  // stage a correct second eye on the Quest: without the right-eye copy one
  // eye drew the other's view, and with it (0.15.12) each eye drew both
  // views on top of each other, whether or not the driver reported per-view
  // geometry (Aether's wireframes stayed doubled and z-fought in 0.15.31).
  // The scene eyes run it single-view, once per eye, as the PC does.
  std::string const& sourceName = original->second.shader;
  bool const geometryStage = separateEyeShaderNames.contains(sourceName) &&
      std::find(tessellationShaderNames.begin(), tessellationShaderNames.end(), sourceName) == tessellationShaderNames.end();
  material.sceneEyeTessellation = activeSceneEyeTessellationNames.contains(sourceName) || geometryStage;
  material.supported = Alive(shader) && shader->get_isSupported();
  material.sourceShaderMatches = Alive(shader) && shader == original->second.sourceShader.ptr() &&
      MaterialSpecialization::Canonical(std::string(shader->get_name())) == original->second.shader;
  bool const compatible = CanReuseNativeMaterial(material);
  nativeChecks[source] = NativeCheck{nativeCheckEpoch, compatible};
  return compatible;
}
// R128F strict proof retained as the comparison/fallback path.
bool ProveAetherNative(UnityEngine::Camera* camera, bool noShadows) {
  if (!suspendedGeometryShaders.empty() || !sceneProjectors.empty()) return false;
  ++nativeCheckEpoch;
  auto* fast = FastRendererAccess(true);
  uint32_t const mask = static_cast<uint32_t>(camera->get_cullingMask());
  std::unordered_set<UnityEngine::Material*> proven;
  for (auto it = sceneRenderers.begin(); it != sceneRenderers.end();) {
    auto* renderer = it->ptr();
    if (!RendererAlive(renderer, fast)) { rendererIndex.erase(renderer); particleRendererIndex.erase(renderer); it = sceneRenderers.erase(it); continue; }
    ++it;
    if (!RendererVisible(renderer, mask, noShadows, fast)) continue;
    auto const read = ReadRendererMaterials(renderer, fast);
    if (read.count < 0) return false;
    for (int i = 0; i < read.count; ++i) {
      auto* material = read.At(i);
      if (proven.insert(material).second && !CanUseNativeMaterial(material)) return false;
    }
  }
  return true;
}
// Only cache a positive native proof. All known potentially unsafe renderers
// retain immediate activation checks; material-reference animation on a formerly
// safe renderer is covered by the short full-audit interval. Structural events
// invalidate explicitly and newly spawned renderers are checked before drawing.
bool ProveFastNative(UnityEngine::Camera* camera, bool noShadows) {

  if (FastRuntimeR129::Strict()) return ProveAetherNative(camera,noShadows);
  if (!suspendedGeometryShaders.empty() || !sceneProjectors.empty()) {InvalidateNativeProof();return false;}
  auto* fast=FastRendererAccess(true);
  int const frame=UnityEngine::Time::get_frameCount();
  uint32_t const mask=static_cast<uint32_t>(camera->get_cullingMask());
  uintptr_t const identity=reinterpret_cast<uintptr_t>(camera);
  ++nativeCheckEpoch;
  SmallMaterialCache<UnityEngine::Material*> tested;
  auto classify=[&](UnityEngine::Renderer* renderer) {
    if(!RendererAlive(renderer,fast))return true;
    auto const slots=ReadRendererMaterials(renderer,fast);
    if(slots.count<0)return false;
    bool ok=true;
    for(int i=0;i<slots.count;++i) {
      auto* m=slots.At(i);
      if(!tested.Get(m,[](auto* material){return CanUseNativeMaterial(material);}))ok=false;
    }
    return ok;
  };
  if(nativeProof.Reusable(frame,identity,mask,noShadows)) {
    // Inactive incompatible objects are cheap to track, and may enter the
    // view on an animation frame without an InstantiatePrefab event.
    for(auto const& entry:nativeHazards) {
      if(!RendererAlive(entry.ptr(),fast)){nativeDeadRenderers=true;continue;}
      if(RendererVisible(entry.ptr(),mask,noShadows,fast)){InvalidateNativeProof();return false;}
    }
    for(auto const& entry:pendingNativeRenderers) {
      auto* renderer=entry.ptr();
      if(!RendererAlive(renderer,fast)){nativeDeadRenderers=true;continue;}
      if(classify(renderer)){nativeAuditRenderers.emplace_back(renderer);continue;}
      if(RendererVisible(renderer,mask,noShadows,fast)){InvalidateNativeProof();return false;}
      nativeHazards.emplace_back(renderer);
    }
    pendingNativeRenderers.clear();
    // Spread the periodic material-slot audit across rendered frames rather
    // than putting the entire intro's 969+ renderer queries into one hitch.
    if(frame!=nativeProof.frame) {
      size_t const budget=(nativeAuditRenderers.size()+FastRuntimeR129::NativeAuditFrames-1)/FastRuntimeR129::NativeAuditFrames;
      for(size_t n=0;n<budget&&!nativeAuditRenderers.empty();++n) {
        auto current=nativeAuditRenderers.begin();
        auto* renderer=current->ptr();
        bool const alive=RendererAlive(renderer,fast);
        if(alive&&classify(renderer)){
          // Rotate the audited node without moving or assigning its GC handle.
          nativeAuditRenderers.splice(nativeAuditRenderers.end(),nativeAuditRenderers,current);
          continue;
        }
        if(alive&&RendererVisible(renderer,mask,noShadows,fast)){InvalidateNativeProof();return false;}
        if(alive)nativeHazards.emplace_back(renderer);else nativeDeadRenderers=true;
        // Node erase preserves the round-robin order and releases only this handle.
        nativeAuditRenderers.erase(current);
      }
      if(nativeDeadRenderers && FastRuntimeR129::Due(frame,lastNativePrune,30)) {
        lastNativePrune=frame;nativeDeadRenderers=false;
        for(auto it=sceneRenderers.begin();it!=sceneRenderers.end();) {
          auto* renderer=it->ptr();
          if(!RendererAlive(renderer,fast)){rendererIndex.erase(renderer);particleRendererIndex.erase(renderer);it=sceneRenderers.erase(it);}else ++it;
        }
        nativeHazards.remove_if([&](auto const& x){return !RendererAlive(x.ptr(),fast);});
      }
    }
    nativeProof.Commit(frame,identity,mask,noShadows);
    return true;
  }
  InvalidateNativeProof();
  bool compatible=true;
  for(auto it=sceneRenderers.begin();it!=sceneRenderers.end();) {
    auto* renderer=it->ptr();
    if(!RendererAlive(renderer,fast)){rendererIndex.erase(renderer);particleRendererIndex.erase(renderer);it=sceneRenderers.erase(it);continue;}
    ++it;
    if(classify(renderer)){nativeAuditRenderers.emplace_back(renderer);continue;}
    if(RendererVisible(renderer,mask,noShadows,fast))compatible=false;
    else nativeHazards.emplace_back(renderer);
  }
  if(compatible)nativeProof.Commit(frame,identity,mask,noShadows);
  else InvalidateNativeProof();
  return compatible;
}
UnityEngine::Material* BlitMaterial(UnityEngine::Material* source) {
  int const eye = rendering && captureEye >= 0 ? captureEye : blitEye;
  return eye >= 0 && source ? CopyMaterial(source, eye + 3) : source;
}
CameraTextureUsageR138::Mask BlitCameraTextureMask(UnityEngine::Material* source) {
  if(!source)return 0;
  if(!Alive(source)||!Alive(source->get_shader().unsafePtr()))return CameraTextureUsageR138::All;
  if(auto clone=cloneSources.find(source);clone!=cloneSources.end())source=clone->second;
  if(!Alive(source))return CameraTextureUsageR138::All;
  RememberRuntimeCopy(source);
  CameraTextureUsageR138::Mask mask=0;
  for(int mode:{3,4}){
    auto* donor=FindDonor(source,mode);
    if(!Alive(donor))return CameraTextureUsageR138::All;
    auto at=shaderCameraTextures.find(donor);
    if(at==shaderCameraTextures.end())return CameraTextureUsageR138::All;
    mask|=at->second;
  }
  return mask;
}
bool IsBlitEye() { return blitEye >= 0; }
bool IsRenderingEye() { return (rendering && captureEye >= 0) || blitEye >= 0; }
bool RenderingSeparately() { return GetExperimentalSeparateEye() && sceneRoute == SceneRoute::Separate; }
bool BeginBlitEye(UnityEngine::Camera* camera, int eye) {
  auto& runtime = Runtime::Instance();
  if (preparedNativeWireframe || eye < 0 || eye > 1 || rendering || blitEye >= 0 || !GetExperimentalSeparateEye() || failed ||
      !Alive(camera) || !camera->get_stereoEnabled() || !preflightComplete || !ready[3] || !ready[4] ||
      preparedLevel != runtime.SelectedLevelPath() ||
      !runtime.GetCurrentBeatmapData() || runtime.IsResetting() || runtime.IsRenderSuspended() ||
      runtime.IsMultiplayerGameplayForEyeRenderer() || (CopySupport() & 5) != 5) return false;
  if (eye == 0) UpdateStereo(camera);
  ++materialEpoch;
  blitEye = eye;
  return true;
}
void EndBlitEye() { blitEye = -1; }
void RenderEyeImage(UnityEngine::Camera* camera, UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest) {
  if (!rendering || captureEye < 0 || !imageEffects || camera != cameras[captureEye].ptr()) {
    UnityEngine::Graphics::Blit(src, dest); return;
  }
  try {
    if (captureNeedsDepth) {
      auto* depth = UnityEngine::Shader::GetGlobalTexture(u"_CameraDepthTexture").unsafePtr();
      auto* depthRT = Alive(depth) ? il2cpp_utils::try_cast<UnityEngine::RenderTexture>(depth).value_or(nullptr) : nullptr;
      if (!Alive(depthRT) || depthRT->get_descriptor().get_dimension() != UnityEngine::Rendering::TextureDimension::Tex2D ||
          depthRT->get_width() != src->get_width() || depthRT->get_height() != src->get_height())
        throw std::runtime_error("eye camera did not supply an ordinary scene-depth texture");
    }
    // Execute while Unity's current camera, depth texture, _ZBufferParams and
    // projection uniforms still belong to THIS mono render. Processing the
    // composited array later would read the original main camera's depth.
    ++materialEpoch; // refresh post-effect properties after this scene's callbacks
    imageEffects->RenderEffects(src, dest);
    captureComplete = true;
  } catch (std::exception const& ex) {
    failed = true; (void)0;
  } catch (...) {
    failed = true; (void)0;
  }
  if (!captureComplete) UnityEngine::Graphics::Blit(src, dest);
}

bool CanUsePerspectiveEmpty(UnityEngine::Material* source, bool perspective, bool noShadows);
std::vector<std::string> SuspendStalledGeometryEffects() {
  std::vector<std::string> names;
  if (sceneRoute != SceneRoute::Separate || rendering) return names;
  for (auto& swap : sceneSwaps) {
    if (!swap.active || !swap.renderer || !Alive(swap.renderer.ptr())) continue;
    for (auto* material : ArrayW<UnityEngine::Material*>(swap.original.ptr())) {
      auto name = GeometryShaderOf(material);
      // A proven orthographic light-pass donor cannot have caused a
      // perspective-eye stall. Do not remove AreaLit lighting for the map.
      if (!name.empty() && CanUsePerspectiveEmpty(material, true, true)) continue;
      if (!name.empty() && suspendedGeometryShaders.insert(name).second) names.push_back(name);
    }
  }
  // Materials are restored between frames; turning the renderers off is what
  // keeps the next frame from drawing them.
  for (auto& swap : sceneSwaps) SuspendIfGeometry(swap);
  return names;
}

void Reset(bool unloadDonors) {
  if (rendering || blitEye >= 0) return; // the enclosing camera/effect scope owns restoration
  CancelFrame();
#ifndef VIVIFY_GAME_1_45_3
  ResetOrderedHybrid();
#endif
  while (!mirrorSources.empty()) ForgetMirrorCopies(mirrorSources.begin()->first);
  mainDescriptor.reset(); descriptorCamera = nullptr;
  UnwindTextureCameras();
  RestoreMaterials(sceneSwaps);
  sceneSwaps.clear(); freeTextureSwaps.clear();
  for (auto& renderer : suspendedGeometryRenderers)
    if (renderer && Alive(renderer.ptr())) renderer->set_enabled(true);
  suspendedGeometryRenderers.clear();
  for (auto& renderer : pausedGeometryRenderers)
    if (renderer && Alive(renderer.ptr())) renderer->set_enabled(true);
  pausedGeometryRenderers.clear();
  InvalidateNativeProof(); nativeDeadRenderers=false;lastNativePrune=-1; knownProbes.clear(); knownProbeIndex.clear(); lastProbeDiscovery=-1; proceduralDonorObjects.clear();
  sceneRenderers.clear(); rendererIndex.clear(); particleRendererIndex.clear(); materialList = nullptr;
  sceneProjectors.clear(); projectorIndex.clear();
  captureEye = blitEye = -1; imageEffects = nullptr;
  cloneSources.clear();
  nativeChecks.clear();
  for (auto& [_, pair] : materials) for (auto& copy : pair.copies) Destroy(copy);
  materials.clear();
  for (auto& camera : cameras) {
    if (camera && Alive(camera.ptr())) UnityEngine::Object::Destroy(camera->get_gameObject());
    camera = nullptr;
  }
  for (auto& bloom : eyeBloom) bloom = nullptr;
  ClearStaleNativeGrabs();
  grabSceneBoundary = false;
  ReleaseGrabCopies();
  for (auto& texture : colors) { if (texture) texture->Release(); Destroy(texture); }
  if (staging) staging->Release();
  Destroy(staging);
  width = height = 0; format = -1; sourceWidth = sourceHeight = 0;
  if (msaaOverridden) {
    UnityEngine::QualitySettings::set_antiAliasing(msaaRestoreValue);
    (void)0;
    msaaOverridden = false;
  }
  failed = false; sceneRoute = SceneRoute::Unreported;
  if (unloadDonors) {
    preparedWireframe = preparedNativeWireframe = false;
    preparedGeometryNames.clear();
    ++generation; preparedLevel.clear(); preparedGrabNames.clear(); preparedReferenceGrab = false; preparedAether = false; ready = {};
    pending.reset();
    shaderChecks.clear(); preflightStarted = preflightComplete = preparationErrorShown = false;
    if (preparingGate) SongCore::API::PlayButton::EnablePlayButton(kPlayGate);
    preparingGate = false;
    completeStageInfo = false; separateEyeShaderNames.clear(); tessellationShaderNames.clear();
    suspendedGeometryShaders.clear();
    activeSceneEyeTessellationNames.clear(); preparedSource.clear(); preparedCache.clear();
    originals.clear();
    sourceShaderAssets.clear();
    shaderBindings.clear(); shaderCameraTextures.clear();
    for (auto& catalog : bindingCatalogs) catalog.clear();
    for (auto& catalog : cameraTextureCatalogs) catalog.clear();
    for (auto& catalog : instanceCatalogs) catalog.clear();
    for (auto& catalog : particleCatalogs) catalog.clear();
    for (int mode = 0; mode != 6; ++mode) {
      shaders[mode].clear(); donorAssets[mode].clear(); ambiguousNames[mode].clear();
      for (auto& [_, shader] : donorObjects[mode]) Destroy(shader);
      donorObjects[mode].clear();
    }
    // In-flight Unity requests cannot be cancelled. Poll drains stale loads.
  }
}

static void PrepareImpl(std::string const& level, std::string const& source, std::string const& cache,
                        bool tessellationRequested, bool deviceTessellation, bool force = false, bool nativeWireframeOnly = false, std::set<std::string> const& geometryNames = {}) {
  if (!GetExperimentalSeparateEye() || source.empty()) return;
  if (!force && preparedLevel == level) return;
  // Bundle loading has already remembered this selection's original shader
  // names/colors before shader repair. Reset donors without forgetting them.
  auto loadedMaterials = std::move(originals);
  auto loadedShaderAssets = std::move(sourceShaderAssets);
  Reset(true);
  originals = std::move(loadedMaterials);
  sourceShaderAssets = std::move(loadedShaderAssets);
  preparedLevel = level;
  preparedWireframe = std::any_of(geometryNames.begin(),geometryNames.end(),WireframePolicy::Shader);
  preparedNativeWireframe = nativeWireframeOnly && !geometryNames.empty();
  preparedGeometryNames=geometryNames;
  (void)0;
  preparedReferenceGrab = false;
  preparedAether = false; // populated from the prepared source scan
  preparedSource = source; preparedCache = cache;
  preparationStarted = std::chrono::steady_clock::now();
  SongCore::API::PlayButton::DisablePlayButton(kPlayGate, "Preparing map effects..."); preparingGate = true;
  uint64_t const epoch = generation;
  std::thread([epoch, level, source, cache, tessellationRequested, deviceTessellation, nativeWireframeOnly, geometryNames]() {
    std::lock_guard lock(conversionMutex);
    std::array<std::string, 6> paths;
    std::array<BindingCatalog, 6> catalogs, textureCatalogs;
    auto scanBindings=[&](int eye,std::string const& path){
      auto scan=BundleConvert::ScanShaders(path);
      catalogs[eye]=std::move(scan.stereoBindingMasks);
      textureCatalogs[eye]=std::move(scan.cameraTextureMasks);
    };
    std::array<std::set<std::string>, 6> instanceCandidates, particleCandidates;
    std::array<std::vector<std::string>, 6> wireframePaths;
    std::array<std::map<std::string,std::string>,3> verifiedGeometryPaths;
    auto acceptedGeometry=geometryNames;
    uint64_t geometryIdentity=14695981039346656037ull;
    for(auto const& name:geometryNames){for(unsigned char c:name){geometryIdentity^=c;geometryIdentity*=1099511628211ull;}geometryIdentity^=255;geometryIdentity*=1099511628211ull;}
    bool success = true, refusedOnly = false;
    TessellationCache::Result tessellation;
    BundleConvert::ShaderScan stageScan;
    try {
    stageScan = BundleConvert::ScanShaders(source);
    // Prebaked uniform grass is no longer a hardware tessellation candidate.
    // Require a marker from a converted bundle, never the source shader name.
    if(PackedCache::Exists(cache)){
      auto baked=BundleConvert::ScanShaders(cache).grassBakedShaderNames;
      for(auto const& name:baked){std::erase(stageScan.tessellationShaderNames,name);std::erase(stageScan.separateEyeShaderNames,name);}
    }
    auto hasShader = [&](std::string const& name) {
      return std::find(stageScan.shaderNames.begin(), stageScan.shaderNames.end(), name) != stageScan.shaderNames.end();
    };
    bool const wireframeMono = std::any_of(stageScan.shaderNames.begin(),stageScan.shaderNames.end(),WireframePolicy::Shader);
    bool const pointGrass = hasShader("Custom/Grass");
    bool const tessGrass = hasShader("Bytesized/Grass");
    // Only scene-eye donors with the repaired capture family need regeneration.
    std::string const grabVersion=stageScan.nativeResolvedGrabCandidate?"-red-grab-pass-binding-v1":"";
    std::string const tessDonorVersion = std::string(kVersion) + grabVersion + (tessGrass ? "-point-grass-v1" : "") + (wireframeMono ? "-wireframe-mono-r114f" : "");
    if (tessellationRequested && !stageScan.tessellationShaderNames.empty()) {
      TessellationCache::Context context{source,
          cache + "|" + BundleConvert::ShaderCacheVersion(tessDonorVersion + (pointGrass ? "-triangle-grass-v1" : "")),
          cache + ".tess-scene-pair.proof",
          {cache + ".tess-scene-left.vivify", cache + ".tess-scene-right.vivify"},
          stageScan.tessellationShaderNames};
      tessellation = TessellationCache::Prepare(true, deviceTessellation,
          stageScan.sceneStageInfoComplete && stageScan.glslSourcePrograms == 0, context,
          [&](std::string const& destination, int eye) {
            BundleConvert::ShaderConversionOptions options;
            options.singleViewOnly = true; options.singleViewStereoEye = eye;
            options.wireframeMonoDonors = wireframeMono;
            options.namespaceEyeShaders = true; options.renameArchiveFiles = true;
            options.skipQuestUnusedVariants = true; options.exposeRenderDependencies = true;
            options.specializeImmutableMaterialFeatures = MapAllowsImmutableMaterialFeatures(source);
            options.uniformTriangleTessellation = true;
            auto converted = BundleConvert::ConvertShadersToGles(source, destination, options);
            if (!converted.ok() || converted.shadersRefused || converted.variantsRefused)
              (void)0;
            return TessellationCache::Conversion{converted.ok() && !converted.shadersRefused && !converted.variantsRefused,
                converted.tessellationShadersTranslated, converted.tessellationShadersUntranslated,
                std::move(converted.tessellationShaderNamesTranslated)};
          });
      if (tessellation.selected)
        (void)0;
      else
        (void)0;
    }
    // Only our DXBC -> GLSL naming/parameter mapping is proved here. A bundle
    // containing pre-existing GLSL can use other aliases and keeps all calls.
    bool const analyzeBindings = stageScan.sceneStageInfoComplete && stageScan.glslSourcePrograms == 0;
    for (int eye = 0; eye != (nativeWireframeOnly ? 3 : 6); ++eye) {
      constexpr char const* suffix[] = {".eye-left.vivify", ".eye-right.vivify", ".mono-isolated.vivify",
                                      ".blit-left.vivify", ".blit-right.vivify", ".native-perspective.vivify"};
      paths[eye] = cache + (nativeWireframeOnly ? ".r131-geometry-"+std::to_string(geometryIdentity) : "") + suffix[eye];
      if (eye < 2 && tessellation.selected) {
        paths[eye] = tessellation.paths[eye];
        if (analyzeBindings) scanBindings(eye,paths[eye]);
        continue;
      }
      // The mono donor draws map-authored texture cameras and, since 0.15.31,
      // the Replay mod's render camera. Where both scene eyes translated the
      // map's tessellation, the mono donor translates it too, or rendered
      // replays and map cameras drew no tessellated geometry at all. Its own
      // cache file; a refusal keeps the ordinary mono donor.
      bool const monoTessellation = eye == 2 && tessellation.selected;
      if (monoTessellation) {
        std::string const tessPath = cache + ".tess-mono-isolated.vivify";
        std::string const tessVersion = BundleConvert::ShaderCacheVersion(tessDonorVersion + "-tess-mono");
        std::string stored; PackedCache::ReadText(tessPath + ".version") >> stored;
        bool ready = stored == tessVersion && PackedCache::Exists(tessPath);
        if (!ready) {
          BundleConvert::ShaderConversionOptions options;
          options.singleViewOnly = true; options.singleViewStereoEye = -1;
          options.namespaceSingleViewShaders = true; options.renameArchiveFiles = true;
          options.skipQuestUnusedVariants = true; options.exposeRenderDependencies = true;
          options.specializeImmutableMaterialFeatures = MapAllowsImmutableMaterialFeatures(source);
          options.uniformTriangleTessellation = true;
          auto result = BundleConvert::ConvertShadersToGles(source, tessPath, options);
          ready = result.ok() && !result.shadersRefused && !result.variantsRefused &&
                  result.tessellationShadersUntranslated == 0;
          if (ready) PackedCache::WriteText(tessPath+".version",tessVersion+"\n");
          else (void)0;
        }
        if (ready) {
          paths[eye] = tessPath;
          (void)0;
          continue;
        }
      }
      std::string version; PackedCache::ReadText(paths[eye] + ".version") >> version;
      std::string const cacheVersion = BundleConvert::ShaderCacheVersion(
          eye == 5 ? "perspective-native-v7-upstream0159-typed-names" :
          std::string(kVersion) + (eye < 2 ? grabVersion : "") + (eye < 2 && (pointGrass || tessGrass) ? "-triangle-grass-v1" : "") + (eye < 2 && wireframeMono ? "-wireframe-mono-r114f" : ""));
      std::string const instanceVersion = cacheVersion + (nativeWireframeOnly ? "-r131-geometry-only" : "") + (InstancingR121::Enabled() && (eye<3 || eye==5) ? "-instancing-r128" : "");
      auto inspectInstanceDonor=[&]() {
        if (InstancingR121::Enabled() && (eye<3 || eye==5)) {
          auto scan=BundleConvert::ScanShaders(paths[eye]);
          if(scan.parsed && !scan.undecodableShaders) {
            instanceCandidates[eye]=std::move(scan.meshInstancingShaderNames);
            particleCandidates[eye]=std::move(scan.particleInstancingShaderNames);
          }
        }
      };
      auto inspectWireframeDonor=[&]() {
        if (!nativeWireframeOnly) return true;
        auto scan=BundleConvert::ScanShaders(paths[eye]);
        if(!scan.parsed)return false;
        auto& foundPaths=verifiedGeometryPaths[eye];foundPaths.clear();
        std::string prefix=eye==0?"__VivifyEye0__/":eye==1?"__VivifyEye1__/":"__VivifyMono__/";
        std::set<std::string> supported;
        for(auto const& name:geometryNames){
          auto const& catalog=NativeGrabFix::Candidate(name,"_GrabTexture1")?scan.resolvedGrabDonorAssets:scan.geometryDonorAssets;
          auto found=catalog.find(prefix+name);
          if(found!=catalog.end()&&GeometryDonorR131::Unique(scan.shaderNames,prefix+name)){
            foundPaths.emplace(name,found->second);supported.insert(name);
          }
        }
        if(supported.empty())return false;
        return true;
      };
      if (version == instanceVersion && PackedCache::Exists(paths[eye]) && inspectWireframeDonor()) {
        inspectInstanceDonor();
        if (analyzeBindings && eye != 2 && eye != 5) scanBindings(eye,paths[eye]);
        continue;
      }
      BundleConvert::ShaderConversionOptions options;
      options.singleViewOnly = true; options.singleViewStereoEye = eye == 2 ? -1 : (eye == 5 ? 0 : (eye >= 3 ? eye - 3 : eye));
      options.wireframeMonoDonors = wireframeMono && eye < 2;
      options.wireframeOnly = nativeWireframeOnly;
      options.selectedGeometryDonorNames=geometryNames;
      options.namespaceEyeShaders = eye != 2; options.namespaceSingleViewShaders = eye == 2;
      options.singleViewBlit = eye == 3 || eye == 4;
      options.nativePerspectiveDonor = eye == 5;
      options.renameArchiveFiles = true; options.skipQuestUnusedVariants = true;
      options.preserveInstancingVariants = InstancingR121::Enabled() && (eye<3 || eye==5);
      options.preserveProceduralVariants = options.preserveInstancingVariants && !nativeWireframeOnly;
      // Preserve authored geometry in the explicit-eye donors, independently
      // of the ordinary renderer's upstream flat-geometry fallback setting.
      options.dropGeometryStages = false; options.dropUntranslatableGeometry = false;
      options.specializeImmutableMaterialFeatures = MapAllowsImmutableMaterialFeatures(source);
      options.exposeRenderDependencies = true;
      auto result = BundleConvert::ConvertShadersToGles(source, paths[eye], options);
      // An experimental instance variant must never make the entire scene-eye
      // donor unavailable. Rebuild that donor with the known non-instanced route.
      if (options.preserveProceduralVariants && (!result.ok() || result.shadersRefused || result.variantsRefused)) {
        options.preserveProceduralVariants=false;
        result=BundleConvert::ConvertShadersToGles(source,paths[eye],options);
      }
      if (options.preserveInstancingVariants && (!result.ok() || (!nativeWireframeOnly && (result.shadersRefused || result.variantsRefused)) || (nativeWireframeOnly && result.shadersTranslated==0))) {
        options.preserveInstancingVariants=false;
        result=BundleConvert::ConvertShadersToGles(source,paths[eye],options);
      }
      if (!result.ok() || (!nativeWireframeOnly && (result.shadersRefused || result.variantsRefused)) || !inspectWireframeDonor()) {
        (void)0;
        success = false; refusedOnly = result.ok() && (result.shadersRefused || result.variantsRefused); break;
      }
      PackedCache::WriteText(paths[eye]+".version",instanceVersion+"\n");
      inspectInstanceDonor();
      if (analyzeBindings && eye != 2 && eye != 5) scanBindings(eye,paths[eye]);
    }
    if(nativeWireframeOnly && success) {
      for(int eye=0;eye<3;++eye){std::set<std::string> supported;for(auto const& [name,path]:verifiedGeometryPaths[eye])supported.insert(name);GeometryDonorR131::Intersect(acceptedGeometry,supported);}
      if(acceptedGeometry.empty())success=false;
      else for(int eye=0;eye<3;++eye)for(auto const& name:acceptedGeometry)wireframePaths[eye].push_back(verifiedGeometryPaths[eye].at(name));
    }
    } catch (std::exception const& ex) {
      (void)0; success = false;
    } catch (...) { success = false; }
    BSML::MainThreadScheduler::Schedule([epoch, level, paths, success, refusedOnly, catalogs = std::move(catalogs), textureCatalogs=std::move(textureCatalogs), instanceCandidates = std::move(instanceCandidates), particleCandidates = std::move(particleCandidates),
                                         covered = std::move(tessellation.covered), stageScan = std::move(stageScan), wireframePaths=std::move(wireframePaths), acceptedGeometry=std::move(acceptedGeometry), nativeWireframeOnly]() mutable {
      if (epoch != generation || level != preparedLevel || !GetExperimentalSeparateEye()) return;
      if (!success) {
        if (refusedOnly) FallBackToNormalRenderer("some of the map's shaders could not be converted for it");
        else { failed = true; PreparationFailed(); }
        return;
      }
      (void)0;
      if(nativeWireframeOnly) preparedGeometryNames=std::move(acceptedGeometry);
      preparedWireframe=std::any_of(stageScan.shaderNames.begin(),stageScan.shaderNames.end(),WireframePolicy::Shader);
      preparedReferenceGrab=GrabLifecycle::ReferenceProjection(stageScan.hasCensorScreenProjection);
      preparedAether=stageScan.sceneStageInfoComplete && CompatibilityR132::AuthoredOnly(stageScan.hasAuthoredGlassCapture,stageScan.nativeResolvedGrabCandidate,stageScan.hasCensorScreenProjection);
      completeStageInfo = stageScan.sceneStageInfoComplete;
      preparedGrabNames = std::set<std::string>(stageScan.grabTextureNames.begin(), stageScan.grabTextureNames.end());
      bindingCatalogs = std::move(catalogs);
      cameraTextureCatalogs=std::move(textureCatalogs);
      instanceCatalogs=std::move(instanceCandidates); particleCatalogs=std::move(particleCandidates);
      (void)0;
      separateEyeShaderNames = std::unordered_set<std::string>(stageScan.separateEyeShaderNames.begin(), stageScan.separateEyeShaderNames.end());
      tessellationShaderNames = std::move(stageScan.tessellationShaderNames);
      activeSceneEyeTessellationNames = std::unordered_set<std::string>(covered.begin(), covered.end());
      (void)0;
      pending = QueuedLoad{epoch, level, paths, std::move(wireframePaths)};
    });
  }).detach();
}

void Prepare(std::string const& level, std::string const& source, std::string const& cache, bool nativeWireframeOnly, std::set<std::string> const& geometryNames) {
  (void)0;
  if (!GetExperimentalSeparateEye() || source.empty() || preparedLevel == level) return;
  // Capture the user setting and read Unity capability on the main thread.
  // Default off does not query or change any device state.
  // Legacy selection can request tessellation; the actual shader stage scan
  // and capability proof still gate donor creation.
  bool const requested = GetUniformTriangleTessellation() || GetLegacyCompatibilityForMap(level);
  bool supported = false;
  if (requested) {
    try {
      using Supports = bool (*)();
      static auto supports = reinterpret_cast<Supports>(il2cpp_functions::resolve_icall("UnityEngine.SystemInfo::SupportsTessellationShaders"));
      supported = supports && supports();
    } catch (...) {}
  }
  PrepareImpl(level, source, cache, !nativeWireframeOnly && requested, !nativeWireframeOnly && supported, false, nativeWireframeOnly, geometryNames);
}

static bool RetryWithoutTessellation() {
  if (activeSceneEyeTessellationNames.empty() || preflightComplete || preparedSource.empty() ||
      Runtime::Instance().GetCurrentBeatmapData() != nullptr) return false;
  auto const level = preparedLevel, source = preparedSource, cache = preparedCache;
  (void)0;
  PrepareImpl(level, source, cache, false, false, true);
  return true;
}

void PollImpl() {
  if (GetExperimentalSeparateEye() && preparingGate && !preparationErrorShown &&
      std::chrono::steady_clock::now() - preparationStarted > std::chrono::minutes(3)) {
    if (RetryWithoutTessellation()) return;
    failed = true; (void)0;
    PreparationFailed();
  }
  if (!GetExperimentalSeparateEye() && preparingGate) {
    SongCore::API::PlayButton::EnablePlayButton(kPlayGate); preparingGate = false;
  }
  for (auto it = loads.begin(); it != loads.end();) {
    auto& load = *it;
    bool const current = load.generation == generation && GetExperimentalSeparateEye();
    if (load.create) {
      if (!load.create->get_isDone()) { ++it; continue; }
      load.bundle = load.create->get_assetBundle().unsafePtr(); load.create = nullptr;
      if (!load.bundle || !current) {
        if (current && !load.bundle) { failed = true; (void)0; }
        if (load.bundle) load.bundle->Unload(true);
        it = loads.erase(it); continue;
      }
      if (preparedNativeWireframe) {
        for (auto const& path : load.wireframePaths) {
          auto* shader=AssetShader(load.bundle->LoadAsset(StringW(path)).unsafePtr());
          Remember(shader, load.eye);
        }
        // Every expected direct shader alias must resolve uniquely; never silently
        // switch a whole native map over to PC materials.
        ready[load.eye]=true; // exact supported intersection is computed once all three load
        (void)0;
        load.bundle->Unload(false); it=loads.erase(it); continue;
      }
      load.assets = load.bundle->LoadAllAssetsAsync<UnityEngine::Object*>();
      if (!load.assets) { failed = true; (void)0; }
    }
    if (load.assets && !load.assets->get_isDone()) { ++it; continue; }
    if (current && load.assets) {
      for (auto asset : load.assets->get_allAssets()) Collect(asset.unsafePtr(), load.eye);
      // The conversion preserves authored container keys and material PPtrs.
      // Private dependency aliases expose animation-only references too.
      for (auto path : load.bundle->GetAllAssetNames()) {
        if (!path) continue;
        auto* shader = AssetShader(load.bundle->LoadAsset(path).unsafePtr());
        Remember(shader, load.eye);
        if (donorObjects[load.eye].contains(shader)) donorAssets[load.eye].emplace(std::string(path), shader);
      }
      ready[load.eye] = load.eye == 5 || !donorObjects[load.eye].empty();
      if (!ready[load.eye]) failed = true;
      (void)0;
    }
    if (load.bundle) load.bundle->Unload(!current);
    it = loads.erase(it);
  }
  // A stale request must finish/unload before a new request can load the same
  // cabinet names. Unity refuses simultaneously loaded duplicate bundles.
  if (loads.empty() && pending) {
    auto next = std::move(*pending); pending.reset();
    if (next.generation != generation || next.level != preparedLevel || !GetExperimentalSeparateEye()) return;
    if (preparedNativeWireframe) ready[3]=ready[4]=ready[5]=true; // unused routes
    for (int eye = 0; eye != (preparedNativeWireframe ? 3 : 6); ++eye) {
      if (!BundleIntegrity::Usable(BundleIntegrity::Verify(next.paths[eye]).status)) { failed=true;continue; }
      auto* request = PackedUnity::LoadAsync(next.paths[eye]);
      if (request == nullptr) { failed = true; continue; }
      loads.push_back({next.generation, eye, request, {}, {}, std::move(next.wireframePaths[eye])});
    }
  }
  if (!GetExperimentalSeparateEye() || preparedLevel.empty()) return;
  if (failed) { if (RetryWithoutTessellation()) return; if (preparingGate) PreparationFailed(); return; }
  bool const donorsReady = loads.empty() && !pending && std::all_of(ready.begin(), ready.end(), [](bool value) { return value; });
  if (!donorsReady || preflightComplete) return;
  if (!preflightStarted) {
    if(preparedNativeWireframe) {
      std::erase_if(preparedGeometryNames,[](auto const& name){
        for(int eye=0;eye<3;++eye){auto it=shaders[eye].find(name);if(it==shaders[eye].end()||!Alive(it->second.ptr())||!it->second->get_isSupported())return true;}
        return false;
      });
      if(preparedGeometryNames.empty()){FallBackToNormalRenderer("no complete native geometry donor pair");return;}
    }
    bool needsSeparate = !completeStageInfo;
    for (auto const& name : separateEyeShaderNames) if (!shaders[5].contains(name)) needsSeparate = true;
    if (needsSeparate && (!GetProjectionFunction() || (CopySupport() & 5) != 5)) {
      failed = true; (void)0;
      PreparationFailed(); return;
    }
    if(!preparedNativeWireframe) for (int mode = 0; mode != 5; ++mode) for (auto const& [_, shader] : donorObjects[mode]) shaderChecks.emplace_back(shader.ptr());
    preflightStarted = true;
  }
  // Spread support queries across menu frames. This is a capability check,
  // not a claim that all keyword variants have been drawn or warmed on GPU.
  for (int budget = 0; budget != 4 && !shaderChecks.empty(); ++budget) {
    auto* shader = shaderChecks.front().ptr();
    if (!Alive(shader) || !shader->get_isSupported()) {
      std::string const name = Alive(shader) ? std::string(shader->get_name()) : "<destroyed>";
      // These maps can contain unused incompatible donors. CopyMaterial still
      // rejects unsupported shaders on actual use; do not fail the whole map
      // merely because an unrelated, unused donor cannot run.
      if (WireframeMap() && Alive(shader)) {
        // Only exact scene-eye edge shaders are mandatory at preparation.
        // The serialized names are donor-namespaced, not the original names.
        std::string_view canonical = name;
        bool sceneDonor = false;
        for (auto prefix : {std::string_view("__VivifyEye0__/"), std::string_view("__VivifyEye1__/")}) {
          if (canonical.starts_with(prefix)) { canonical.remove_prefix(prefix.size()); sceneDonor = true; break; }
        }
        if (!sceneDonor || !WireframePolicy::Shader(canonical)) {
          shaderChecks.pop_front(); continue;
        }
      }
      failed = true;
      if (RetryWithoutTessellation()) return;
      // One donor shader this device cannot run is no reason to block the
      // map (0.15.33: 42-flux could not be played at all with the renderer
      // on). It plays with the normal renderer, as a refused conversion does.
      FallBackToNormalRenderer("its per-eye copy of shader '" + name + "' cannot run on this device");
      return;
    }
    shaderChecks.pop_front();
  }
  if (shaderChecks.empty()) {
    preflightComplete = true;
    (void)0;
    SongCore::API::PlayButton::EnablePlayButton(kPlayGate); preparingGate = false;
    if (tessellationShaderNames.empty())
      (void)0;
    else
      (void)0;
  }
}

std::string PreparationState() {
  return failed ? "failed" : preflightComplete ? "ready" : preparedLevel.empty() ? "not-requested" : "preparing";
}
int PreparedDonorCount() { return static_cast<int>(std::count(ready.begin(), ready.end(), true)); }
int SourceTessellationShaderCount() { return static_cast<int>(tessellationShaderNames.size()); }
int ActiveSceneEyeTessellationShaderCount() { return preflightComplete && !failed ? static_cast<int>(activeSceneEyeTessellationNames.size()) : 0; }
int UntranslatedTessellationShaderCount() {
  return static_cast<int>(std::count_if(tessellationShaderNames.begin(), tessellationShaderNames.end(), [](auto const& name) {
    return !preflightComplete || failed || !activeSceneEyeTessellationNames.contains(name);
  }));
}


void Poll() {
  try { PollImpl(); }
  catch (std::exception const& ex) {
    failed = true; (void)0;
    if (RetryWithoutTessellation()) return;
    if (GetExperimentalSeparateEye() && !preparedLevel.empty()) PreparationFailed();
  } catch (...) {
    failed = true; (void)0;
    if (RetryWithoutTessellation()) return;
    if (GetExperimentalSeparateEye() && !preparedLevel.empty()) PreparationFailed();
  }
}

bool CanUsePerspectiveEmpty(UnityEngine::Material* source, bool perspective, bool noShadows) {
  if (!Alive(source)) return false;
  auto original = originals.find(source);
  if (original == originals.end()) return false;
  // An authored edge pass must not be classified as empty perspective geometry.
  if (WireframeMap() && WireframePolicy::Shader(original->second.shader)) return false;
  auto* donor = FindDonor(source, 5);
  EmptyGeometryConditions conditions;
  conditions.provedEveryVariant = completeStageInfo && ready[5] && Alive(donor);
  conditions.perspectiveCamera = perspective; conditions.shadowsDisabled = noShadows; conditions.rememberedSource = true;
  conditions.donorSupported = Alive(donor) && donor->get_isSupported();
  return CanUseEmptyGeometry(conditions);
}
void InstallNativeMaterials(std::vector<Swap>& swaps, UnityEngine::Camera* main, bool perspective, bool noShadows) {
  ++materialEpoch;
  SmallMaterialCache<UnityEngine::Material*> donorNeeded;
  auto needsDonor=[&](UnityEngine::Material* material){return donorNeeded.Get(material,[&](auto* m){return !CanUseNativeMaterial(m)&&CanUsePerspectiveEmpty(m,perspective,noShadows);});};
  for (auto& swap : swaps) {
    if (!swap.active) continue;
    auto saved = ArrayW<UnityEngine::Material*>(swap.original.ptr());
    bool changes = false;
    for (auto* source : saved) if (needsDonor(source)) {changes=true;break;}
    if (!changes) continue;
    if (!swap.eye[0] || ArrayW<UnityEngine::Material*>(swap.eye[0].ptr()).size() != saved.size())
      swap.eye[0] = static_cast<Array<UnityEngine::Material*>*>(ArrayW<UnityEngine::Material*>(static_cast<il2cpp_array_size_t>(saved.size())));
    auto array = ArrayW<UnityEngine::Material*>(swap.eye[0].ptr());
    for (int i = 0; i < saved.size(); ++i)
      array[i] = needsDonor(saved[i]) ? CopyMaterial(saved[i], 5) : saved[i];
    // Arm restoration before a setter can throw after partially applying.
    nativeMaterialsInstalled = true; nativeMaterialCamera = main; swap.installed = true;
    SetMaterials(swap, array);
  }
}

void HidePausedGeometry(UnityEngine::Camera* camera) {
  if (!pausedGeometryRenderers.empty() || !completeStageInfo) return;
  std::vector<Swap> swaps;
  CaptureMaterials(swaps, camera);
  bool const perspective = Alive(camera) && !camera->get_orthographic();
  bool const noShadows = ShadowsDisabled();
  for (auto& swap : swaps) {
    if (!swap.active || !swap.renderer || !Alive(swap.renderer.ptr())) continue;
    for (auto* material : ArrayW<UnityEngine::Material*>(swap.original.ptr())) {
      if (GeometryShaderOf(material).empty()) continue;
      if (CanUseNativeMaterial(material) || CanUsePerspectiveEmpty(material, perspective, noShadows)) continue;
      swap.renderer->set_enabled(false);
      pausedGeometryRenderers.emplace_back(swap.renderer.ptr());
      break;
    }
  }
}
void ShowPausedGeometry() {
  for (auto& renderer : pausedGeometryRenderers)
    if (renderer && Alive(renderer.ptr())) renderer->set_enabled(true);
  pausedGeometryRenderers.clear();
}
#ifndef VIVIFY_GAME_1_45_3
namespace {
using HybridCB = UnityEngine::Rendering::CommandBuffer;
using HybridEvent = UnityEngine::Rendering::CameraEvent;
using HybridRTI = UnityEngine::Rendering::RenderTargetIdentifier;
constexpr int HybridEventId(int phase) {
  return phase==0 ? static_cast<int>(HybridEvent::__CameraEvent_Unwrapped::__E_BeforeForwardAlpha)
                  : static_cast<int>(HybridEvent::__CameraEvent_Unwrapped::__E_AfterForwardAlpha);
}
// Unity's public wrapper is stripped in the 1.40.8 generated SDK. Resolve
// the actual Unity 2021 CommandBuffer binding; never change XRSettings or the
// display provider's layout. The mode commands execute ONLY in this buffer.
struct HybridStereoCommand {
  using ICall=void(*)(HybridCB*,int32_t);
  MethodInfo const* method=nullptr;
  ICall icall=nullptr;
  HybridStereoCommand() {
    try {
      auto* m=il2cpp_utils::FindMethodUnsafe("UnityEngine.Rendering","CommandBuffer","SetSinglePassStereo",1);
      if(m) {
        auto* klass=il2cpp_functions::class_from_type(il2cpp_functions::method_get_param(m,0));
        if(klass && il2cpp_functions::class_is_enum(klass) &&
           std::string_view(il2cpp_functions::class_get_name(klass))=="SinglePassStereoMode") method=m;
      }
      if(!method) {
        icall=reinterpret_cast<ICall>(il2cpp_functions::resolve_icall("UnityEngine.Rendering.CommandBuffer::Internal_SetSinglePassStereo"));
        if(!icall) icall=reinterpret_cast<ICall>(il2cpp_functions::resolve_icall("UnityEngine.Rendering.CommandBuffer::Internal_SetSinglePassStereo(UnityEngine.Rendering.SinglePassStereoMode)"));
      }
    } catch(...) { method=nullptr;icall=nullptr; }
    (void)0;
  }
  bool Available() const { return method||icall; }
  void Record(HybridCB* cb,int32_t mode) const {
    if(method) {
      void* args[]={&mode}; Il2CppException* exception=nullptr;
      il2cpp_functions::runtime_invoke(method,cb,args,&exception);
      if(exception) throw std::runtime_error("SetSinglePassStereo managed exception");
    } else if(icall) icall(cb,mode);
    else throw std::runtime_error("command-buffer stereo mode unavailable");
  }
};
void SetHybridTarget(HybridCB* cb,int eye) {
  HybridRTI target{};target._ctor(UnityEngine::Rendering::BuiltinRenderTextureType::CameraTarget);
  target.m_DepthSlice=eye;
  // Load/store BOTH attachments. In particular do not clear or synthesize
  // stencil from the depth prepass. A slice of CameraTarget must resolve to
  // the existing color and depth/stencil attachment, not an overlay RT.
  cb->SetRenderTargetSingle_Internal(target, UnityEngine::Rendering::RenderBufferLoadAction::Load,
      UnityEngine::Rendering::RenderBufferStoreAction::Store,
      UnityEngine::Rendering::RenderBufferLoadAction::Load, UnityEngine::Rendering::RenderBufferStoreAction::Store);
}
void RestoreOrderedHybrid(UnityEngine::Camera* main) noexcept {
  if(!orderedHybrid.main || (main && main!=orderedHybrid.main.ptr())) return;
  auto* camera=orderedHybrid.main.ptr();
  for(int phase=0;phase<2;++phase) if(orderedHybrid.attached[phase]) try {
    if(Alive(camera)) camera->RemoveCommandBuffer(HybridEvent(HybridEventId(phase)),orderedHybrid.commands[phase].ptr());
    orderedHybrid.attached[phase]=false;
  } catch(...) { orderedHybrid.rejected=true;failed=true; }
  try { if(orderedHybrid.maskChanged && Alive(camera)) camera->set_cullingMask(orderedHybrid.mask);orderedHybrid.maskChanged=false; }
  catch(...) { orderedHybrid.rejected=true;failed=true; }
  for(auto it=orderedHybrid.queues.begin();it!=orderedHybrid.queues.end();) try {
    if(it->material && Alive(it->material.ptr())) it->material->set_renderQueue(it->raw);
    it=orderedHybrid.queues.erase(it);
  } catch(...) { orderedHybrid.rejected=true;failed=true;++it; }
  for(auto it=orderedHybrid.layers.begin();it!=orderedHybrid.layers.end();) try {
    if(it->object && Alive(it->object.ptr())) it->object->set_layer(it->original);
    it=orderedHybrid.layers.erase(it);
  } catch(...) { orderedHybrid.rejected=true;failed=true;++it; }
  if(!orderedHybrid.maskChanged && orderedHybrid.layers.empty() && orderedHybrid.queues.empty() &&
     !orderedHybrid.attached[0] && !orderedHybrid.attached[1]) orderedHybrid.main=nullptr;
}
void ResetOrderedHybrid() {
  RestoreOrderedHybrid(nullptr);
  if(orderedHybrid.main) return;
  for(auto& cb:orderedHybrid.commands) if(cb) {
    try { cb->Clear();cb->ReleaseBuffer();cb->Dispose(); } catch(...) {}
    cb=nullptr;
  }
  orderedHybrid.rejected=false;
}
void OrderedDecline(std::string_view, bool permanent=false) { if(permanent) orderedHybrid.rejected=true; }
struct OrderedDraw { UnityEngine::Renderer* renderer; UnityEngine::Material* source; int submesh,queue;float distance; };
// Cull against both original eye frusta. Bounds are the same conservative
// world AABB Unity uses; a non-finite value never authorizes dropping a draw.
bool OrderedEyeVisible(UnityEngine::Bounds bounds, Matrix vp) {
  auto c=bounds.get_center(),e=bounds.get_extents();
  auto r3=vp.GetRow(3);
  for(int axis=0;axis<3;++axis) {
    auto r=vp.GetRow(axis);
    for(float sign:{-1.f,1.f}) {
      float x=r3.x+sign*r.x,y=r3.y+sign*r.y,z=r3.z+sign*r.z,w=r3.w+sign*r.w;
      float support=x*c.x+y*c.y+z*c.z+w+std::abs(x)*e.x+std::abs(y)*e.y+std::abs(z)*e.z;
      if(std::isfinite(support)&&support<0) return false;
    }
  }
  return true;
}
bool PrepareOrderedHybrid(UnityEngine::Camera* main,std::vector<Swap>& swaps,FrameConditions const& frame,NativeSceneConditions const& native) {

  auto& runtime=Runtime::Instance();
  if(!AuthoredOnlyGrabMap() || orderedHybrid.rejected || orderedHybrid.main || failed || runtime.IsRenderSuspended()) return false;
  if(!native.nativeMultiview || !native.completeStageInfo || !frame.resolved || !frame.copySupported ||
     !frame.clearsBackground || frame.croppedViewport || main->get_actualRenderingPath().value__!=1) return false;
  try {
    std::vector<OrderedDraw> draws;
    std::vector<int> geoQueues,glassQueues,nativeQueues;
    std::unordered_map<UnityEngine::Material*,int> nativeMaterials;
    std::unordered_map<UnityEngine::Material*,std::string> geometryNames;
    std::unordered_map<UnityEngine::Material*,int> geometryQueues;
    std::unordered_set<UnityEngine::GameObject*> isolatedObjects;
    std::unordered_set<UnityEngine::Renderer*> isolatedRenderers;
    uint32_t mask=static_cast<uint32_t>(main->get_cullingMask());
    auto position=main->get_transform()->get_position();
    std::array<Matrix,2> view,proj,vp;
    for(int eye=0;eye<2;++eye) {
      auto e=UnityEngine::Camera_StereoscopicEye(eye);
      view[eye]=main->GetStereoViewMatrix(e);proj[eye]=main->GetStereoProjectionMatrix(e);
      vp[eye]=Matrix::op_Multiply(proj[eye],view[eye]);
    }
    for(auto& s:swaps) {
      if(!s.active || !s.original) continue;
      if(!s.renderer || !Alive(s.renderer.ptr())) { if(s.projector) return false;continue; }
      auto* r=s.renderer.ptr();auto* go=r->get_gameObject().unsafePtr();
      if(!Alive(go)) continue;
      int l=go->get_layer();if(l<0||l>31||!(mask&(uint32_t(1)<<l))) continue;
      auto saved=ArrayW<UnityEngine::Material*>(s.original.ptr());
      int geometrySlots=0;
      for(auto* m:saved) {
        if(!Alive(m)) continue;
        auto [entry,inserted]=geometryNames.try_emplace(m);
        if(inserted)entry->second=GeometryShaderOf(m);
        auto const& name=entry->second;
        if(CompatibilityR132::OrderedGeometry(name)) ++geometrySlots;
        else if(!name.empty()) return false;
      }
      if(!geometrySlots) {
        for(auto* m:saved) if(Alive(m)) {
          auto [at,inserted]=nativeMaterials.try_emplace(m,0);
          if(inserted) {at->second=m->get_renderQueue();nativeQueues.push_back(at->second);if(CompatibilityR132::GlassShader(MaterialShaderName(m)))glassQueues.push_back(at->second);}
        }
        continue;
      }
      if(geometrySlots!=saved.size() || !isolatedObjects.insert(go).second) {OrderedDecline("mixed geometry renderer slots");return false;}
      isolatedRenderers.insert(r);
      auto bounds=r->get_bounds();
      auto center=bounds.get_center();float dx=center.x-position.x,dy=center.y-position.y,dz=center.z-position.z;
      float d=dx*dx+dy*dy+dz*dz;if(!std::isfinite(d))d=0;
      bool visible=OrderedEyeVisible(bounds,vp[0])||OrderedEyeVisible(bounds,vp[1]);
      // All geometry objects are hidden from native rendering even when their
      // bounds are culled; the same objects must not leak the native base pass.
      if(!visible) continue;
      for(int sub=0;sub<saved.size();++sub) {
        UnityEngine::Material* m=saved[sub];auto [at,inserted]=geometryQueues.try_emplace(m,0);
        if(inserted)at->second=m->get_renderQueue();int q=at->second;
        draws.push_back({r,m,sub,q,d});geoQueues.push_back(q);
      }
    }
    auto plan=AetherHybridOrder::Make(geoQueues,glassQueues,nativeQueues,false);
    if(!plan.valid) {
      if(!geoQueues.empty()&&!glassQueues.empty()) OrderedDecline("authored queue ordering cannot be split safely");
      return false; // no glass or unsplittable ordering: normal full-eye path
    }
    static HybridStereoCommand stereo;
    if(!stereo.Available()) {OrderedDecline("Unity command-buffer stereo binding stripped",true);return false;}
    // Unlike the late overlay, ordinary geometry-only scenes use the original
    // complete per-eye camera, preserving all authored mask/sky relationships.
    uint32_t occupied=0;auto* fast=FastRendererAccess(true);
    for(auto* r:UnityEngine::Object::FindObjectsOfType<UnityEngine::Renderer*>()) {
      if(!RendererAlive(r,fast))continue;
      auto* go=fast?fast->object.fn(r,fast->object.info):r->get_gameObject().unsafePtr();
      if(!RendererAlive(go,fast))continue;
      int l=fast?fast->layer.fn(go,fast->layer.info):go->get_layer();
      if(l>=0&&l<32)occupied|=uint32_t(1)<<l;
      if(isolatedObjects.contains(go)&&!isolatedRenderers.contains(r)){OrderedDecline("geometry object shares a non-geometry renderer");return false;}
    }
    int layer=-1;for(int l=30;l>=23;--l)if(!(occupied&(uint32_t(1)<<l))){layer=l;break;}
    if(layer<0){OrderedDecline("no unused geometry layer");return false;}
    std::stable_sort(draws.begin(),draws.end(),[](auto const& a,auto const& b){
      if(a.queue!=b.queue)return a.queue<b.queue;
      return a.queue<=2500?a.distance<b.distance:a.distance>b.distance;
    });
    // Construct all GPU commands before mutating live materials or layers.
    UpdateStereo(main);++materialEpoch;
    std::array<int,2> drawCounts{};
    static int const cameraPosition=UnityEngine::Shader::PropertyToID(u"_WorldSpaceCameraPos");
    for(int phase=0;phase<2;++phase) {
      drawCounts[phase]=std::count_if(draws.begin(),draws.end(),[&](auto const& d){return plan.Stage(d.queue)==phase;});
      if(!drawCounts[phase])continue;
      if(!orderedHybrid.commands[phase])orderedHybrid.commands[phase]=HybridCB::New_ctor();
      auto* cb=orderedHybrid.commands[phase].ptr();cb->Clear();
      stereo.Record(cb,0); // disable single-pass stereo ONLY for the explicit draws
      for(int eye=0;eye<2;++eye) {
        SetHybridTarget(cb,eye);
        cb->SetViewProjectionMatrices(view[eye],proj[eye]);
        auto p=Matrix::Inverse(view[eye]).GetColumn(3);cb->SetGlobalVector(cameraPosition,p);
        for(auto const& d:draws) if(plan.Stage(d.queue)==phase) {
          auto* m=CopyMaterial(d.source,eye);
          if(!Alive(m)||m==d.source||m->get_passCount()<=0)throw std::runtime_error("missing geometry eye material");
          // -1 records all authored passes, including TriangleExplosion's two
          // stencil writes and its conditional base pass, in shader order.
          cb->DrawRenderer(d.renderer,m,d.submesh,-1);
        }
      }
      cb->SetViewProjectionMatrices(main->get_worldToCameraMatrix(),main->get_projectionMatrix());
      cb->SetGlobalVector(cameraPosition,UnityEngine::Vector4(position.x,position.y,position.z,1));
      stereo.Record(cb,3); // restore multiview before rebinding BOTH layers
      SetHybridTarget(cb,-1);
    }
    orderedHybrid.main=main;orderedHybrid.mask=main->get_cullingMask();
    for(auto const& [m,q]:nativeMaterials)if(auto it=plan.promoted.find(q);it!=plan.promoted.end()&&it->second!=q){
      orderedHybrid.queues.push_back({m,m->get_rawRenderQueue()});m->set_renderQueue(it->second);
    }
    for(auto* go:isolatedObjects){orderedHybrid.layers.push_back({go,go->get_layer()});go->set_layer(layer);}
    orderedHybrid.maskChanged=true;main->set_cullingMask(static_cast<int>(mask&~(uint32_t(1)<<layer)));
    for(int phase=0;phase<2;++phase)if(drawCounts[phase]){
      orderedHybrid.attached[phase]=true;main->AddCommandBuffer(HybridEvent(HybridEventId(phase)),orderedHybrid.commands[phase].ptr());
    }
    sceneRoute=SceneRoute::Hybrid;
    (void)0;
    (void)0; (void)0; return true;
  } catch(Vivify::CSharpException const& e){OrderedDecline(Vivify::ExceptionText(e),true);}
    catch(std::exception const& e){OrderedDecline(e.what(),true);}
    catch(...){OrderedDecline("command recording exception",true);}
  RestoreOrderedHybrid(nullptr);return false;
}
} // namespace
#endif

bool RenderEyes(UnityEngine::Camera* main, UnityEngine::RenderTextureDescriptor desc, CameraApplier* effects) {

  if (!GetExperimentalSeparateEye() || rendering || !Alive(main) || !Alive(effects)) return false;
  auto& runtime = Runtime::Instance();
  FrameConditions frame;
  frame.requested = true;
  frame.ready = !failed && preflightComplete && std::all_of(ready.begin(), ready.end(), [](bool value) { return value; }) && preparedLevel == runtime.SelectedLevelPath();
  frame.playing = runtime.GetCurrentBeatmapData() != nullptr && (runtime.UsingPcConversion() || NativeWireframeDonors());
  frame.paused = runtime.IsRenderSuspended(); frame.resetting = runtime.IsResetting();
  frame.multiplayer = runtime.IsMultiplayerGameplayForEyeRenderer();
  ShowPausedGeometry();
  if (!frame.ready || !frame.playing || frame.paused || frame.resetting || frame.multiplayer) {
    InvalidateNativeProof();
    return false;
  }
  // A probe renders additional cameras while our material swaps are active.
  // Its per-face uniforms/compositing are outside this prototype's scope.
  frame.midEffects = runtime.HasMidRenderEffects(); frame.secondaryCameras = runtime.HasSecondaryCameras();
  frame.sharedEffectTargets = runtime.HasSharedEyeEffectTargets();
  frame.externalCommands = main->get_commandBufferCount() != 0;
  // If any other condition already forbids this route, no probe discovery is
  // needed. The next eligible frame will query the registry normally.
  if (!frame.midEffects && !frame.secondaryCameras && !frame.sharedEffectTargets && !frame.externalCommands)
    frame.reflections = HasRealtimeProbes();
  auto const clearFlags = main->get_clearFlags();
  frame.clearsBackground = clearFlags == UnityEngine::CameraClearFlags::SolidColor ||
      (WireframeMap() && clearFlags == UnityEngine::CameraClearFlags::Skybox);
  auto rect = main->get_rect();
  frame.croppedViewport = rect.m_XMin != 0 || rect.m_YMin != 0 || rect.m_Width != 1 || rect.m_Height != 1 ||
                          UnityEngine::XR::XRSettings::get_renderViewportScale() != 1;
  bool const needsDepth = runtime.ImportedMapShadersNeedSceneDepth().value_or(true) || main->get_depthTextureMode().value__ != 0;
  frame.stereo = main->get_stereoEnabled();
  frame.twoLayerArray = desc.get_dimension() == UnityEngine::Rendering::TextureDimension::Tex2DArray &&
                        desc.get_volumeDepth() == 2;
  frame.resolved = desc.get_msaaSamples() == 1;
#ifdef VIVIFY_GAME_1_45_3
  // URP: the eye images are blitted into the main image's layers, not
  // copied raw, so neither MSAA nor cross-type copy support matters.
  frame.resolved = true;
#endif
  // This SystemInfo wrapper/enum is stripped from the game's managed API.
  // Unity 2021.3 CopyTextureSupport: Basic=1, DifferentTypes=4.
  int const copy = CopySupport();
  frame.copySupported = (copy & 1) != 0 && (copy & 4) != 0;
#ifdef VIVIFY_GAME_1_45_3
  frame.copySupported = true;
#endif
  // An anti-aliased (MSAA) eye texture is the one obstacle the game's own
  // settings can bring back: Yoi Okashi's tessellated scene ran on 0.15.20,
  // then from Nov 15 every play logged "resolved cross-type texture copies
  // are unavailable". When MSAA is all that stands in the way, turn the
  // game's anti-aliasing off for this level (0.15.25); Reset restores it.
  if (!frame.resolved && frame.copySupported && !msaaOverridden) {
    FrameConditions withoutMsaa = frame;
    withoutMsaa.resolved = true;
    if (Rejection(withoutMsaa, false).empty()) {
      msaaRestoreValue = UnityEngine::QualitySettings::get_antiAliasing();
      UnityEngine::QualitySettings::set_antiAliasing(1);
      msaaOverridden = true;
      (void)0;
    }
  }
  auto reason = Rejection(frame, false);
  if (!reason.empty()) {
    return false;
  }
  auto& swaps = sceneSwaps;
  rendering = true;
  Restore restore(swaps);
  try {
    NativeSceneConditions native;
    native.completeStageInfo = completeStageInfo;
    native.nativeMultiview = UnityEngine::XR::XRSettings::get_stereoRenderingMode().value__ == 3;
    native.effectsCompatible = runtime.CanUseNativeStereoEffects();
    native.sceneMaterialsCompatible = true;
    bool const perspective = !main->get_orthographic(), noShadows = ShadowsDisabled();
    // All material identities remain unchanged during this synchronous classification.
    // Avoid managed shader/property lookups for every renderer sharing a material.
    SmallMaterialCache<UnityEngine::Material*> aetherNative;
    bool aetherNeedsPerspectiveDonor = false;
    bool const optimizeAether = preparedAether && preparedLevel == runtime.SelectedLevelPath();
    // Separate frames still use their full snapshots. Only try the cheap
    // proof while native (or on the first frame); a return to native is
    // decided by the full existing classifier, never delayed or forced.
    bool const fastProof = optimizeAether || (!preparedNativeWireframe && !FastRuntimeR129::Strict());
    if (fastProof && sceneRoute != SceneRoute::Separate && CanReuseMultiview(native) &&
        (ReferenceGrabMap() || !GetLegacyPerEyeCompatibility()) && ProveFastNative(main, noShadows)) {
      for (auto& swap : swaps) swap.active = false;
      restore.retainMaterials = true;
      (void)0; (void)0;
      if (sceneRoute != SceneRoute::Native) {
        (void)0;
        sceneRoute = SceneRoute::Native;
        (void)0;
      }
      return false;
    }
    InvalidateNativeProof();
    CaptureMaterials(swaps, main, optimizeAether);
    if (preparedNativeWireframe && std::none_of(swaps.begin(),swaps.end(),[](auto const& swap){return swap.active;})) return false;
    auto compatible = [&](UnityEngine::Material* source) {
      if (FastRuntimeR129::Strict() && !optimizeAether) return CanUseNativeMaterial(source) || CanUsePerspectiveEmpty(source,perspective,noShadows);
      return aetherNative.Get(source,[&](UnityEngine::Material* material){
        if (CanUseNativeMaterial(material)) return true;
        if (CanUsePerspectiveEmpty(material,perspective,noShadows)) {
          aetherNeedsPerspectiveDonor=true; return true;
        }
        return false;
      });
    };
    for (auto& swap : swaps) {
      if (!swap.active || SuspendIfGeometry(swap)) continue;
      for (auto* source : ArrayW<UnityEngine::Material*>(swap.original.ptr())) {
        if (!compatible(source)) {
          native.sceneMaterialsCompatible = false;

        }
      }
    }
    if (CanReuseMultiview(native) && (ReferenceGrabMap() || !GetLegacyPerEyeCompatibility())) {
      (void)0;
      if (sceneRoute == SceneRoute::Separate) ClearStaleNativeGrabs();
      // Ordinary native frames have no perspective-empty donor to install.
      if ((FastRuntimeR129::Strict() && !optimizeAether) || aetherNeedsPerspectiveDonor)
        InstallNativeMaterials(swaps, main, perspective, noShadows);
      restore.retainMaterials = true;
      (void)0; (void)0;
      if (sceneRoute != SceneRoute::Native) {
        (void)0;
        sceneRoute = SceneRoute::Native;
        (void)0;
      }
      return false;
    }
#ifndef VIVIFY_GAME_1_45_3
    if(optimizeAether && PrepareOrderedHybrid(main,swaps,frame,native)) return false;
#endif
    if (auto separateReason = Rejection(frame); !separateReason.empty()) {
      return false;
    }
    restore.Capture(main);
    EnsureTargets(desc);
    UpdateStereo(main);
    PrepareEyeMaterials(swaps, false);
    (void)0;
    if (sceneRoute != SceneRoute::Separate) {
      (void)0;
      (void)0;
      sceneRoute = SceneRoute::Separate;
      (void)0;
    }
    if (runtime.GetPreEffectsEmpty() && runtime.GetPostEffectsEmpty() &&
        std::none_of(swaps.begin(), swaps.end(), [](auto const& swap) { return swap.active; })) return false;
    imageEffects = effects; captureNeedsDepth = needsDepth;
#ifndef VIVIFY_GAME_1_45_3
    // Each eye's grab copy is also published under the map's plain grab
    // name, for that eye's scene. Left there, the two-eye shaders drawn in
    // later normal frames read a one-eye 2D texture under a name they sample
    // as a two-layer array: Aether's glass and shockwaves showed a frozen,
    // wrong picture (0.16.6). What was bound before is put back afterwards.
    struct GrabNameRestore {
      std::vector<std::pair<std::string, SafePtr<UnityEngine::Texture>>> saved;
      bool const redCapture=Runtime::Instance().HasNativeResolvedGrabCandidate();
      bool const reference=ReferenceGrabMap();
      GrabNameRestore() {
        // Save even an absent native binding; eye cameras must not leak their
        // single-view texture into the next native multiview draw.
        auto names=reference ? PlainGrabNames() : Runtime::Instance().GrabTextureNames();
        // Native assets keep their real authored grabs. Scope their global
        // names across explicit-eye draws without replacing the captures.
        if(preparedNativeWireframe){names.insert(preparedGrabNames.begin(),preparedGrabNames.end());if(preparedReferenceGrab)names.insert("_GrabTexture");}
        if(redCapture)names=NativeGrabFix::BindingNames(std::move(names));
        for (auto const& name : names) {
          auto* texture = UnityEngine::Shader::GetGlobalTexture(StringW(name)).unsafePtr();
          saved.emplace_back(name, Alive(texture) ? SafePtr<UnityEngine::Texture>(texture) : SafePtr<UnityEngine::Texture>());
        }
      }
      ~GrabNameRestore() noexcept {
        for (auto& [name, texture] : saved)try {
          auto* previous=texture&&Alive(texture.ptr())?texture.ptr():nullptr;
          if(reference) {
            if(!UsableNativeGrab(previous)) previous=nullptr;
            UnityEngine::Shader::SetGlobalTexture(StringW(name),previous);
          } else if(redCapture){
            for(auto const& eye:grabCopies)for(auto const& copy:eye)
              if(copy&&previous==static_cast<UnityEngine::Texture*>(copy.ptr()))previous=nullptr;
            if(previous)if(auto* rt=il2cpp_utils::try_cast<UnityEngine::RenderTexture>(previous).value_or(nullptr);Alive(rt)&&!rt->IsCreated())previous=nullptr;
            UnityEngine::Shader::SetGlobalTexture(StringW(name),previous);
          }else {
            if (OwnedGrab(previous)) previous=nullptr;
            UnityEngine::Shader::SetGlobalTexture(StringW(name),previous);
          }
        }catch(...){(void)0;}
      }
    } grabNameRestore;
#endif
    for (int eye = 0; eye != 2; ++eye) {
      if (!cameras[eye] || !Alive(cameras[eye].ptr())) {
        auto* go = UnityEngine::GameObject::New_ctor(u"Vivify Experimental Eye Camera");
        go->set_hideFlags(UnityEngine::HideFlags::HideAndDontSave);
        cameras[eye] = go->AddComponent<UnityEngine::Camera*>();
        go->AddComponent<SeparateEyeCapture*>();
      }
      auto* camera = cameras[eye].ptr();
      camera->CopyFrom(main); camera->set_enabled(false);
      camera->RemoveAllCommandBuffers();
      camera->set_stereoTargetEye(UnityEngine::StereoTargetEyeMask::None);
      camera->set_targetTexture(colors[eye].ptr());
      InstallEyeGrabs(camera, eye, colors[eye].ptr());
      camera->set_depthTextureMode(UnityEngine::DepthTextureMode(main->get_depthTextureMode().value__ | (needsDepth ? 1 : 0)));
      camera->set_allowMSAA(false); camera->set_allowDynamicResolution(false);
      if(runtime.HasNativeResolvedGrabCandidate())camera->set_forceIntoRenderTexture(true);
      camera->set_rect(UnityEngine::Rect(0, 0, 1, 1));
      auto const e = UnityEngine::Camera_StereoscopicEye(eye);
      auto view = main->GetStereoViewMatrix(e);
      auto inverse = UnityEngine::Matrix4x4::Inverse(view);
      auto position = inverse.GetColumn(3);
      auto back = inverse.GetColumn(2), up = inverse.GetColumn(1);
      camera->get_transform()->set_position(UnityEngine::Vector3(position.x, position.y, position.z));
      camera->get_transform()->set_rotation(UnityEngine::Quaternion::LookRotation(
          UnityEngine::Vector3(-back.x, -back.y, -back.z), UnityEngine::Vector3(up.x, up.y, up.z)));
      camera->set_worldToCameraMatrix(view);
      auto projection = main->GetStereoProjectionMatrix(e);
      camera->set_projectionMatrix(projection);
      camera->set_nonJitteredProjectionMatrix(main->GetStereoNonJitteredProjectionMatrix(e));
      camera->set_cullingMatrix(UnityEngine::Matrix4x4::op_Multiply(projection, view));
      SyncEyeBloom(main, camera, eye);
      for (auto& swap : swaps) if (swap.active && OwnerAlive(swap)) {
        auto next = ArrayW<UnityEngine::Material*>(swap.eye[eye].ptr());
        if (!swap.installed) {
          auto saved = ArrayW<UnityEngine::Material*>(swap.original.ptr());
          bool identical = saved.size() == next.size();
          for (int i = 0; identical && i < saved.size(); ++i) identical = saved[i] == next[i];
          if (identical) continue;
        }
        swap.installed = true;
        SetMaterials(swap, next);
      }
      captureEye = eye; captureComplete = false;
      {
        // The original main camera has not reached OnPreRender yet. Set its
        // bloom/fade shader state for scene drawing as well as image filtering.
        struct SceneEffect {
          GlobalNamespace::MainEffectController* controller;
          bool opened=false;
          explicit SceneEffect(CameraApplier* effects) : controller(effects->hasMainEffect && Alive(effects->mainEffectController)
                                                                    ? effects->mainEffectController : nullptr) {}
          void Begin() { if (controller) { opened=true; MainEffectPreRender(controller); } }
          ~SceneEffect() noexcept { try { if (opened && Alive(controller)) MainEffectPostRender(controller); } catch (...) {} }
        } sceneEffect(effects);
        sceneEffect.Begin();
        camera->Render();
      }
#ifdef VIVIFY_GAME_1_45_3
      // URP calls no OnRenderImage: the camera rendered straight into its
      // eye target, and the map's effects run on both eyes together later,
      // in the game's post-processing pass (UrpPresent).
      captureComplete = true;
#endif
      (void)0;
      captureEye = -1;
      if (failed || !captureComplete) throw std::runtime_error("eye image callback did not complete");
      RestoreMaterials(swaps);
    }
    // Both complete images stay in their ordinary targets until presentation.
    // Unity's XR-aware blit presents them; no third scene draw is needed.
    return true;
  } catch (std::exception const& ex) {
    failed = true; (void)0;
  } catch (...) {
    failed = true; (void)0;
  }
  return false;
}
void RestoreMainCamera(UnityEngine::Camera* main) {
#ifndef VIVIFY_GAME_1_45_3
  RestoreOrderedHybrid(main);
#endif
  if (nativeMaterialsInstalled && (!main || main == nativeMaterialCamera.ptr())) {
    RestoreMaterials(sceneSwaps); nativeMaterialsInstalled = false; nativeMaterialCamera = nullptr;
  }
  if (!suppressed || (main && main != suppressedCamera.ptr())) return;
  auto* camera = suppressedCamera ? suppressedCamera.ptr() : nullptr;
  try {
    if (Alive(camera)) {
      camera->set_cullingMask(suppressedMask);
      camera->set_depthTextureMode(UnityEngine::DepthTextureMode(suppressedDepth));
    }
    if (suppressedBloom && Alive(suppressedBloom.ptr())) suppressedBloom->set_enabled(suppressedBloomEnabled);
    suppressedBloom = nullptr;
    suppressed = false; suppressedCamera = nullptr;
  } catch (...) {
    failed = true;
    (void)0;
  }
}
void RejectFixedMaterialFeatures() {
  failed = true;
  CancelFrame();
  PreparationFailed();
}
void RejectCameraBindings() {
  failed = true;
  CancelFrame();
  (void)0;
}

void CancelFrame() {
  RestoreMainCamera(); completedFrame.Clear();
}

void NotifySceneTransition() { InvalidateNativeProof(); lastProbeDiscovery=-1; if (ReferenceGrabMap()) grabSceneBoundary = true; }
void PrepareFrame(UnityEngine::Camera* main, CameraApplier* effects) {
  if (rendering) return;
  CancelFrame();
  if (grabSceneBoundary) {
    grabSceneBoundary = false;
    // The verified screen projection shader requests this scene-boundary lifecycle.
    ClearStaleNativeGrabs();
    mainDescriptor.reset();
    (void)0;
  }
  (void)0;
  if (!GetExperimentalSeparateEye() || !Alive(main) || !Alive(effects) || !mainDescriptor ||
      !descriptorCamera || descriptorCamera.ptr() != main) return;
  // Learn the actual image-effect descriptor from a normal frame. Do not guess
  // HDR/array formats from XR's display descriptor. Relearn after quality changes.
  if (main->get_allowHDR() != descriptorHdr || UnityEngine::XR::XRSettings::get_eyeTextureWidth() != xrWidth ||
      UnityEngine::XR::XRSettings::get_eyeTextureHeight() != xrHeight ||
      UnityEngine::XR::XRSettings::get_renderViewportScale() != xrScale) {
    mainDescriptor.reset(); return;
  }
  int const frame = UnityEngine::Time::get_frameCount();
  completedFrame.Begin(frame, reinterpret_cast<uintptr_t>(main));
  bool const complete = RenderEyes(main, *mainDescriptor, effects) && !failed;
  if (!complete) { completedFrame.Clear(); return; }
#ifndef VIVIFY_GAME_1_45_3
  try {
    auto expected = colors[0]->get_descriptor();
    if (!staging || !staging->IsCreated()) {
      expected.set_dimension(UnityEngine::Rendering::TextureDimension::Tex2DArray);
      expected.set_volumeDepth(2); expected.set_depthBufferBits(0);
      staging = ClampWrap(UnityEngine::RenderTexture::New_ctor(expected));
      staging->set_name(u"Vivify Stereo Staging");
      if (!staging->Create()) throw std::runtime_error("could not create presentation staging array");
    }
    for (int eye = 0; eye != 2; ++eye)
      UnityEngine::Graphics::CopyTexture(colors[eye].ptr(), 0, 0, staging.ptr(), eye, 0);
  } catch (...) {
    completedFrame.Clear(); failed = true;
    (void)0; return;
  }
#endif
  completedFrame.Complete();
  (void)0;
  // No culling state is touched on failure. A complete, current stereo image
  // exists before skipping the redundant main-camera geometry and depth pass.
  if (!completedFrame.Ready(frame, reinterpret_cast<uintptr_t>(main))) return;
#ifdef VIVIFY_GAME_1_45_3
  // Keep Scene Depth: the main camera still draws, for _CameraDepthTexture.
  if (GetSeparateEyeKeepSceneDepth()) return;
#endif
  try {
    suppressedCamera = main;
    suppressedMask = main->get_cullingMask(); suppressedDepth = main->get_depthTextureMode().value__;
    suppressed = true;
    main->set_cullingMask(0);
    main->set_depthTextureMode(UnityEngine::DepthTextureMode::None);
    auto* bloom = main->GetComponent<GlobalNamespace::BloomPrePass*>();
    if (Alive(bloom)) {
      suppressedBloom = bloom; suppressedBloomEnabled = bloom->get_enabled();
      bloom->set_enabled(false); // the completed eyes already contain their lighting
    }
  } catch (...) {
    CancelFrame(); failed = true;
    (void)0;
  }
}

bool TryRender(UnityEngine::Camera* main, UnityEngine::RenderTexture* source, UnityEngine::RenderTexture* destination, CameraApplier*) {
  if (!Alive(main) || !Alive(source)) { CancelFrame(); return false; }
  RestoreMainCamera(main); // also covers engines that run image filters before OnPostRender
  auto actual = source->get_descriptor();
  (void)0;
  mainDescriptor = actual; descriptorCamera = main; descriptorHdr = main->get_allowHDR();
  xrWidth = UnityEngine::XR::XRSettings::get_eyeTextureWidth(); xrHeight = UnityEngine::XR::XRSettings::get_eyeTextureHeight();
  xrScale = UnityEngine::XR::XRSettings::get_renderViewportScale();
  bool const current = completedFrame.Ready(UnityEngine::Time::get_frameCount(), reinterpret_cast<uintptr_t>(main));
  completedFrame.Clear();
  if (!current || !colors[0] || !colors[1]) return false;
  try {
    if (!staging || !staging->IsCreated()) return false;
    auto& runtime = Runtime::Instance();
    if (!runtime.CopyStereoRenderTexture(staging.ptr(), destination)) {
      runtime.ApplyBlits(staging.ptr(), source, "_Main", -1);
      runtime.ApplyBlits(source, destination, "_Main", -1);
    }
    (void)0; (void)0;
    (void)0;
    return true;
  } catch (...) {
    failed = true;
    (void)0;
    return false;
  }
}
#ifdef VIVIFY_GAME_1_45_3
namespace {
int urpPostPassFrame = -1;
}
void NoteUrpPostPass(UnityEngine::Camera* main, UnityEngine::RenderTexture* color) {
  urpPostPassFrame = UnityEngine::Time::get_frameCount();
  if (!Alive(main) || !Alive(color)) return;
  mainDescriptor = color->get_descriptor(); descriptorCamera = main; descriptorHdr = main->get_allowHDR();
  xrWidth = UnityEngine::XR::XRSettings::get_eyeTextureWidth(); xrHeight = UnityEngine::XR::XRSettings::get_eyeTextureHeight();
  xrScale = UnityEngine::XR::XRSettings::get_renderViewportScale();
}
void UrpPrepareFrame(UnityEngine::Camera* main) {
  RestoreMainCamera(); // last frame's suppression and native materials
  completedFrame.Clear();
  if (!GetExperimentalSeparateEye() || !Alive(main)) return;
  // Only the game's post-processing pass can show the eye images. Without it
  // (bloom off), a main camera with its scene taken away would show black.
  if (urpPostPassFrame < UnityEngine::Time::get_frameCount() - 1) {
    (void)0;
    return;
  }
  auto* effects = main->GetComponent<CameraApplier*>();
  if (!Alive(effects)) { (void)0; return; }
  PrepareFrame(main, effects);
}
bool UrpPresent(UnityEngine::Rendering::CommandBuffer* commands, UnityEngine::RenderTexture* color) {
  auto* main = descriptorCamera ? descriptorCamera.ptr() : nullptr;
  bool const current = Alive(main) && completedFrame.Ready(UnityEngine::Time::get_frameCount(), reinterpret_cast<uintptr_t>(main));
  if (!current || !commands || !Alive(color) || !colors[0] || !colors[1]) return false;
  try {
    for (int eye = 0; eye != 2; ++eye) RecordEyeIntoLayer(commands, colors[eye].ptr(), color, eye);
    static bool presentedOnce = false;
    if (!presentedOnce) {
      presentedOnce = true;
      (void)0;
    }
    return true;
  } catch (...) {
    failed = true;
    (void)0;
    return false;
  }
}
#endif
} // namespace Vivify::SeparateEye
