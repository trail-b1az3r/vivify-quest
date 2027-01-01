#include "VivifyRenderPerformanceR139.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifyMirrorProbe.hpp"
#include "VivifyRuntimeInternal.hpp"
#include "VivifyComponents.hpp"
#include "GlobalNamespace/SaberMovementData.hpp"
#include "UnityEngine/Color32.hpp"
#include <fstream>
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/MeshFilter.hpp"
#include "UnityEngine/Bounds.hpp"
#include "UnityEngine/Matrix4x4.hpp"
#include "UnityEngine/RenderTextureDescriptor.hpp"
#include "UnityEngine/RenderTextureMemoryless.hpp"
#include <algorithm>
#include <cmath>

DEFINE_TYPE(Vivify, OffsetBladeMovementData);
DEFINE_TYPE(Vivify, FollowedSaberTrail);
DEFINE_TYPE(Vivify, RuntimeBehaviour);
DEFINE_TYPE(Vivify, MultipassKeywordController);
DEFINE_TYPE(Vivify, SingleViewCameraShaders);
DEFINE_TYPE(Vivify, CameraApplier);
DEFINE_TYPE(Vivify, SeparateEyeCapture);
DEFINE_TYPE(Vivify, CullingCameraController);
DEFINE_TYPE(Vivify, SecondaryCameraController);

namespace Vivify {

GlobalNamespace::BloomPrePass* SyncCameraBloom(UnityEngine::Camera* sourceCamera, UnityEngine::Camera* target,
                                             GlobalNamespace::BloomPrePass* previous, bool inheritEnabled) {
  if (!IsManagedAlive(sourceCamera) || !IsManagedAlive(target)) return previous;
  auto* source = sourceCamera->GetComponent<GlobalNamespace::BloomPrePass*>();
  auto* copy = IsManagedAlive(previous) ? previous : target->GetComponent<GlobalNamespace::BloomPrePass*>();
  if (!IsManagedAlive(source)) {
    if (IsManagedAlive(copy)) copy->set_enabled(false);
    return copy;
  }
  bool const enabled = inheritEnabled ? source->get_enabled() : (!IsManagedAlive(copy) || copy->get_enabled());
  bool const changed = IsManagedAlive(copy) &&
      (copy->____bloomPrepassRenderer != source->____bloomPrepassRenderer ||
       copy->____bloomPrePassEffectContainer != source->____bloomPrePassEffectContainer ||
       copy->____bloomPrePassRenderData != source->____bloomPrePassRenderData);
  if (changed) { copy->set_enabled(false); UnityEngine::Object::Destroy(copy); copy = nullptr; }
  if (!IsManagedAlive(copy)) {
    // The same serialized fields PC Vivify copies onto LateBloomPrePass.
    // Quest 1.40.8 initializes in LazyInit, so supplying them before its
    // first OnPreRender preserves a private _renderData and render texture.
    copy = target->get_gameObject()->AddComponent<GlobalNamespace::BloomPrePass*>();
    copy->set_enabled(false);
    copy->____bloomPrepassRenderer = source->____bloomPrepassRenderer;
    copy->____bloomPrePassEffectContainer = source->____bloomPrePassEffectContainer;
    copy->____bloomPrePassRenderData = source->____bloomPrePassRenderData;
  }
  copy->____mode = source->____mode;
  copy->set_enabled(enabled);
  return copy;
}

namespace {
inline int StereoActiveEyePropertyId() {

  static int id = UnityEngine::Shader::PropertyToID(u"_StereoActiveEye");
  return id;
}
}

void SetMultipassShaderState(bool enabled, UnityEngine::XR::XRSettings_StereoRenderingMode stereoMode, int eye) {
  // _StereoActiveEye is a physical-eye selector only for true MultiPass.
  // Quest commonly runs Multiview (mode 3), where the two eyes are slices of
  // the same Tex2DArray. Feeding Camera.stereoActiveEye into a multiview shader
  // can make one eye sample/render a different slice and produce duplicated or
  // divergent whole-frame output. Keep the global neutral in every non-
  // MultiPass mode; explicit per-eye array Blits temporarily override it in
  // their own command buffer and restore it to zero afterwards.
  bool const trueMultipass = enabled && UnityEngine::XR::XRSettings::get_enabled() &&
                             stereoMode.value__ == 0;

  static int lastEye = -2;
  static bool lastEnabled = false;
  static int lastStereoMode = -1;
  int const selectedEye = trueMultipass ? (eye > 0 ? 1 : 0) : 0;
  if (lastEye == selectedEye && lastEnabled == trueMultipass &&
      lastStereoMode == stereoMode.value__) return;
  lastEye = selectedEye;
  lastEnabled = trueMultipass;
  lastStereoMode = stereoMode.value__;

  UnityEngine::Shader::SetGlobalInt(StereoActiveEyePropertyId(), selectedEye);
}

void SetMultipassShaderStateForCamera(UnityEngine::Camera* camera) {
  bool const hasCamera = IsManagedAlive(camera);
  auto const stereoMode = UnityEngine::XR::XRSettings::get_stereoRenderingMode();
  bool const trueMultipass = UnityEngine::XR::XRSettings::get_enabled() && stereoMode.value__ == 0;
  bool const isStereoCamera = hasCamera && trueMultipass &&
                              camera->get_stereoTargetEye().value__ != UnityEngine::StereoTargetEyeMask::None.value__;
  int const activeEye = isStereoCamera ? camera->get_stereoActiveEye().value__ : 0;
  SetMultipassShaderState(isStereoCamera, stereoMode, activeEye);
}

void OffsetBladeMovementData::Init(GlobalNamespace::IBladeMovementData* followed, UnityEngine::Transform* parent,
                                   UnityEngine::Vector3 topPos, UnityEngine::Vector3 bottomPos) {
  if(followed)_followed.emplace(followed);else _followed.clear();
  _parent = parent;
  _topPos = topPos;
  _bottomPos = bottomPos;
}

float_t OffsetBladeMovementData::get_bladeSpeed() {
  // Match desktop Vivify's SimpleOffsetMovementData contract. The followed
  // trail positions are offset, but the replacement movement adapter does not
  // expose source blade-speed state.
  return 0.0f;
}

GlobalNamespace::BladeMovementDataElement OffsetBladeMovementData::get_lastAddedData() {
  if (!_followed) return {};
  auto original=_followed->get_lastAddedData();auto modified=Modify(original);
  (void)0;return modified;
}

GlobalNamespace::BladeMovementDataElement OffsetBladeMovementData::get_prevAddedData() {
  if (!_followed) return {};
  auto original=_followed->get_prevAddedData();auto modified=Modify(original);
  (void)0;return modified;
}

GlobalNamespace::BladeMovementDataElement OffsetBladeMovementData::Modify(GlobalNamespace::BladeMovementDataElement original) {
  if (!IsManagedAlive(_parent)) return original;
  return GlobalNamespace::BladeMovementDataElement(
      original.time,
      original.segmentAngle,
      AddVectors(original.bottomPos, _parent->TransformVector(_topPos)),
      AddVectors(original.bottomPos, _parent->TransformVector(_bottomPos)),
      original.segmentNormal);
}

void FollowedSaberTrail::Awake() {}

void FollowedSaberTrail::InitFollowed(GlobalNamespace::SaberTrail* followed, UnityEngine::Transform* parent,
                                      UnityEngine::Material* material, UnityEngine::Vector3 topPos,
                                      UnityEngine::Vector3 bottomPos, float_t duration,
                                      int32_t samplingFrequency, int32_t granularity) {
  if (!IsManagedAlive(followed) || !IsManagedAlive(parent) || !IsManagedAlive(material)) return;
  auto* followedRenderer = followed->____trailRenderer.unsafePtr();
  auto* rendererPrefab = followed->____trailRendererPrefab.unsafePtr();
  if (!IsManagedAlive(followedRenderer) || !IsManagedAlive(rendererPrefab)) return;

  _followed = followed;
  _saber = nullptr;
  _controller = nullptr;
  auto sourceParent = followedRenderer->get_transform()->get_parent();
  Setup(followed->____movementData, rendererPrefab, sourceParent.unsafePtr(), parent, material, topPos, bottomPos,
        duration, samplingFrequency, granularity, followed->____whiteSectionMaxDuration, followed->____color);
}

void FollowedSaberTrail::InitFromSaber(GlobalNamespace::Saber* saber, GlobalNamespace::SaberModelController* controller,
                                       GlobalNamespace::SaberTrailRenderer* rendererPrefab,
                                       UnityEngine::Transform* parent, UnityEngine::Material* material,
                                       UnityEngine::Color color, UnityEngine::Vector3 topPos,
                                       UnityEngine::Vector3 bottomPos, float_t duration,
                                       int32_t samplingFrequency, int32_t granularity) {
  if (!IsManagedAlive(saber) || !IsManagedAlive(parent) || !IsManagedAlive(material) ||
      !IsManagedAlive(rendererPrefab)) {
    return;
  }
  // The same data the game hands its own trail in SaberModelController.Init.
  auto* movementData = saber->get_movementDataForVisualEffects();
  if (movementData == nullptr) return;

  _followed = nullptr;
  _saber = saber;
  _controller = controller;
  // 0.03 is the white section the game's saber prefab serialises.
  Setup(movementData->i___GlobalNamespace__IBladeMovementData(), rendererPrefab, nullptr, parent, material, topPos,
        bottomPos, duration, samplingFrequency, granularity, 0.03f, color);
}

void FollowedSaberTrail::Setup(GlobalNamespace::IBladeMovementData* movementData,
                               GlobalNamespace::SaberTrailRenderer* rendererPrefab,
                               UnityEngine::Transform* rendererParent, UnityEngine::Transform* parent,
                               UnityEngine::Material* material, UnityEngine::Vector3 topPos,
                               UnityEngine::Vector3 bottomPos, float_t duration, int32_t samplingFrequency,
                               int32_t granularity, float_t whiteSectionMaxDuration, UnityEngine::Color color) {
  if (!_offsetMovementData) {
    _offsetMovementData.emplace(OffsetBladeMovementData::New_ctor());
  }
  if (!_offsetMovementData || movementData == nullptr) {(void)0;return;}
  _offsetMovementData->Init(movementData, parent, topPos, bottomPos);

  ____trailDuration = duration;
  ____samplingFrequency = samplingFrequency;
  ____granularity = granularity;
  ____whiteSectionMaxDuration = whiteSectionMaxDuration;
  ____movementData = reinterpret_cast<GlobalNamespace::IBladeMovementData*>(_offsetMovementData.ptr());
  ____color = color;

  auto* trailRenderer = ____trailRenderer.unsafePtr();
  if (!IsManagedAlive(trailRenderer)) {
    // Keep the CustomModels clone-name guard; it is independent of movement data.
    auto* prefabObject = rendererPrefab->get_gameObject().unsafePtr();
    if (IsManagedAlive(prefabObject)) {
      auto originalName = prefabObject->get_name();
      prefabObject->set_name(u"VivifyTrailRendererPrefab");
      try {
        trailRenderer = UnityEngine::Object::Instantiate<GlobalNamespace::SaberTrailRenderer*>(
            rendererPrefab, UnityEngine::Vector3(0.0f, 0.0f, 0.0f), UnityEngine::Quaternion::get_identity());
      } catch (...) { prefabObject->set_name(originalName); throw; }
      prefabObject->set_name(originalName);
    } else {
      trailRenderer = UnityEngine::Object::Instantiate<GlobalNamespace::SaberTrailRenderer*>(
          rendererPrefab, UnityEngine::Vector3(0.0f, 0.0f, 0.0f), UnityEngine::Quaternion::get_identity());
    }
    ____trailRenderer = trailRenderer;
    if (!IsManagedAlive(trailRenderer)) return;
    if (IsManagedAlive(rendererParent)) {
      trailRenderer->get_transform()->SetParent(rendererParent);
    }
  }

  if (trailRenderer->____meshRenderer) {
    trailRenderer->____meshRenderer->set_material(material);
  }

  Init();
  (void)0;
  Update();
  auto gameObject = get_gameObject();
  if (IsManagedAlive(gameObject.unsafePtr())) {
    gameObject->SetActive(true);
  }
}

bool FollowedSaberTrail::SourceAlive() const {
  return _followed != nullptr ? IsManagedAlive(_followed) : IsManagedAlive(_saber);
}

UnityEngine::Color FollowedSaberTrail::SourceColor() {
  // The saber's colour from the game's colour manager first (0.15.9). The
  // game trail's own colour is not reliable: a custom saber mod hides that
  // trail by making its colour transparent, and the map's trail, copying it,
  // went invisible too.
  if (IsManagedAlive(_controller) && _controller->____colorManager != nullptr && IsManagedAlive(_saber)) {
    return _controller->____colorManager->ColorForSaberType(_saber->get_saberType());
  }
  if (IsManagedAlive(_followed) && _followed->____color.a > 0.01f) return _followed->____color;
  return ____color;
}

void FollowedSaberTrail::SetColorSource(GlobalNamespace::Saber* saber,
                                        GlobalNamespace::SaberModelController* controller) {
  _saber = saber;
  _controller = controller;
  _hasLastAppliedColor = false;
}

void FollowedSaberTrail::Update() {
  if (!SourceAlive()) return;
  auto* trailRenderer = ____trailRenderer.unsafePtr();
  if (!IsManagedAlive(trailRenderer) || !trailRenderer->____meshRenderer) return;
  ____color = SourceColor();
  if (_hasLastAppliedColor && NearlySameColor(____color, _lastAppliedColor)) return;

  if (!_colorPropertyBlock) _colorPropertyBlock.emplace(UnityEngine::MaterialPropertyBlock::New_ctor());
  if (!_colorPropertyBlock) return;
  auto* block = _colorPropertyBlock.ptr();
  trailRenderer->____meshRenderer->GetPropertyBlock(block);
  block->SetColor(ColorPropertyId(), ____color);
  trailRenderer->____meshRenderer->SetPropertyBlock(block);
  _lastAppliedColor = ____color;
  _hasLastAppliedColor = true;
}

void FollowedSaberTrail::LateUpdate() {
  auto* trailRenderer = ____trailRenderer.unsafePtr();
  auto* meshRenderer = IsManagedAlive(trailRenderer) ? trailRenderer->____meshRenderer.unsafePtr() : nullptr;
  if (!SourceAlive() || ____movementData == nullptr || !IsManagedAlive(meshRenderer)) {
    (void)0;
    Cleanup();
    auto gameObject = get_gameObject();
    if (IsManagedAlive(gameObject.unsafePtr())) {
      gameObject->SetActive(false);
    }
    return;
  }
  static_cast<GlobalNamespace::SaberTrail*>(this)->LateUpdate();
  (void)0;
}

void FollowedSaberTrail::Cleanup() {
  (void)0;
  auto* trailRenderer = ____trailRenderer.unsafePtr();
  if (IsManagedAlive(trailRenderer)) {
    UnityEngine::Object::Destroy(trailRenderer->get_gameObject());
  }
  ____trailRenderer = nullptr;
  _followed = nullptr;
  _saber = nullptr;
  _controller = nullptr;
  ____movementData = nullptr;
  _offsetMovementData.clear();
  _colorPropertyBlock.clear();
  _hasLastAppliedColor = false;
}

namespace {

constexpr int kCullingLayer = 22;

bool HasSecondaryCameraController(UnityEngine::MonoBehaviour* self) {
  auto go = self->get_gameObject();
  if (!IsManagedAlive(go.unsafePtr())) return false;
  return go->GetComponent<SecondaryCameraController*>() != nullptr;
}

bool IsMenuMainCamera(UnityEngine::MonoBehaviour* self) {
  if (self == nullptr) return false;
  auto go = self->get_gameObject();
  return IsManagedAlive(go.unsafePtr()) && go->get_name() == "MenuMainCamera";
}
}

void CullingCameraController::OnPreCull() {
  if (HasSecondaryCameraController(this)) return;
  CullingPreCull();
}

void CullingCameraController::OnPostRender() {
  if (HasSecondaryCameraController(this)) return;
  CullingPostRender();
}

void CullingCameraController::CullingPreCull() {
  if (_camera == nullptr) _camera = GetComponent<UnityEngine::Camera*>();
  if (!IsManagedAlive(_camera)) return;
  if (!_hasCullingData) return;

  CullingPostRender();

  // Preserve the map-authored whitelist/blacklist isolation and restore every
  // temporary layer mutation as soon as the helper camera finishes.

  _cachedMask = _camera->get_cullingMask();
  if (_whitelist) {
    _camera->set_cullingMask(1 << kCullingLayer);
  } else {
    // Blacklist cameras move tracked renderers onto Vivify's private layer. The
    // camera must exclude that layer as well; otherwise the moved notes are
    // still rendered and later compositors see the original note plus the
    // secondary-camera copy (the transparent/window-note failure).
    _camera->set_cullingMask(_cachedMask.value() & ~(1 << kCullingLayer));
  }

  _seenTrackedRoots.clear();
  _seenRendererGameObjects.clear();
  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  for (auto const& track : _tracks) {
    if (!track) continue;
    for (auto* go : track.GetGameObjects()) {
      if (!IsManagedAlive(go)) continue;
      if (!_seenTrackedRoots.emplace(go).second) continue;

      auto transform = go->get_transform();
      auto* transformPtr = transform.unsafePtr();
      int const directChildCount = IsManagedAlive(transformPtr) ? transformPtr->get_childCount() : -1;
      auto [cacheIt, inserted] = _rendererCache.try_emplace(go);
      auto& cache = cacheIt->second;
      bool const needsRefresh = inserted || cache.directChildCount != directChildCount ||
                                frame >= cache.nextRefreshFrame;
      if (needsRefresh) {
        cache.renderers.clear();
        auto renderers = go->GetComponentsInChildren<UnityEngine::Renderer*>(true);
        if (renderers) {
          cache.renderers.reserve(renderers.size());
          for (auto* renderer : renderers) {
            if (IsManagedAlive(renderer)) cache.renderers.emplace_back(renderer);
          }
        }
        cache.directChildCount = directChildCount;
        cache.nextRefreshFrame = frame +
            StaggeredRefreshDelay(reinterpret_cast<std::uintptr_t>(go));
      }

      for (auto* renderer : cache.renderers) {
        if (!IsManagedAlive(renderer)) continue;
        // Disabled/inactive renderers cannot contribute to this camera. Not
        // moving them avoids thousands of native SetLayer calls on dense
        // pooled-note tracks while preserving the authored visible result.
        if (!renderer->get_enabled()) continue;
        auto renderGo = renderer->get_gameObject();
        auto* renderGoPtr = renderGo.unsafePtr();
        if (!IsManagedAlive(renderGoPtr) || !renderGoPtr->get_activeInHierarchy()) continue;
        if (!_seenRendererGameObjects.emplace(renderGoPtr).second) continue;
        _cachedLayers.emplace_back(renderGoPtr, renderGoPtr->get_layer());
        renderGoPtr->set_layer(kCullingLayer);
      }
    }
  }

  // Track-owned gameplay objects are frequently pooled or destroyed. Keep the
  // renderer cache bounded without turning pruning into another per-frame
  // traversal; entries seen in this culling pass are always retained.
  if (frame >= _nextRendererCachePruneFrame) {
    _nextRendererCachePruneFrame = frame + 300;
    for (auto it = _rendererCache.begin(); it != _rendererCache.end();) {
      if (!IsManagedAlive(it->first) || !_seenTrackedRoots.contains(it->first)) {
        it = _rendererCache.erase(it);
      } else {
        ++it;
      }
    }
  }

  (void)0;
  (void)0;
}

void CullingCameraController::OnDisable() {
  CullingPostRender();
}

void CullingCameraController::CullingPostRender() {
  auto& runtime = Runtime::Instance();
  if (runtime.GetCurrentBeatmapData() == nullptr) {
    // A transition reset intentionally invalidates all old scene wrappers.
    // Forget cached layers without probing them; Unity is already destroying
    // those objects and any op_Implicit/SetLayer call can dereference freed
    // native memory.
    _cachedMask.reset();
    _cachedLayers.clear();
    _camera = nullptr;
    return;
  }
  if (_camera != nullptr && UnityEngine::Object::op_Implicit_bool(_camera) && _cachedMask.has_value()) {
    _camera->set_cullingMask(_cachedMask.value());
    _cachedMask.reset();
  }
  for (auto const& [go, layer] : _cachedLayers) {
    if (IsManagedAlive(go)) {
      go->set_layer(layer);
    }
  }
  _cachedLayers.clear();
}

void SecondaryCameraController::OnPreCull() {
  auto* camera = GetCamera();
  if (!IsManagedAlive(camera)) return;

  // A secondary camera may be disabled/destroyed or otherwise miss its matching
  // OnPostRender callback. Before any helper camera applies its own whitelist,
  // restore every outstanding temporary layer mutation from earlier helpers.
  // This prevents gameplay notes/environment renderers from getting stranded on
  // Vivify's private culling layer and then disappearing from the main camera or
  // a later secondary-camera composite.
  Runtime::Instance().RestoreSecondaryCullingLayers();

  auto mainCam = UnityEngine::Camera::get_main();
  auto* other = mainCam.unsafePtr();
  if (IsManagedAlive(other) && other != camera) {
    // Preserve the same stereo target and matrices as the main camera.
    if (camera->get_stereoTargetEye().value__ != other->get_stereoTargetEye().value__ ||
        camera->get_cullingMask() != other->get_cullingMask() ||
        camera->get_fieldOfView() != other->get_fieldOfView() ||
        camera->get_nearClipPlane() != other->get_nearClipPlane() ||
        camera->get_farClipPlane() != other->get_farClipPlane()) {
      camera->set_stereoTargetEye(other->get_stereoTargetEye());
      camera->set_fieldOfView(other->get_fieldOfView());
      camera->set_aspect(other->get_aspect());
      camera->set_depth(other->get_depth() - 1.0f);
      camera->set_nearClipPlane(other->get_nearClipPlane());
      camera->set_farClipPlane(other->get_farClipPlane());
      camera->set_layerCullDistances(other->get_layerCullDistances());
      // Do not clear the secondary camera output here. CreateCamera may have
      // attached a RenderTexture or explicit color/depth buffers. Clearing the
      // target during OnPreCull makes the camera render to the headset instead
      // of the map texture, leaving composited notes/sabers invisible on Quest.
      camera->set_cullingMask(other->get_cullingMask());
    }
    auto transform = get_transform();
    if (IsManagedAlive(transform.unsafePtr())) {
      transform->set_localPosition(UnityEngine::Vector3::get_zero());
      transform->set_localRotation(UnityEngine::Quaternion::get_identity());
    }
    bool const actualMultipass = UnityEngine::XR::XRSettings::get_enabled() &&
                                 UnityEngine::XR::XRSettings::get_stereoRenderingMode().value__ == 0;
    int const stereoMode = UnityEngine::XR::XRSettings::get_stereoRenderingMode().value__;
    bool const textureArrayStereo = UnityEngine::XR::XRSettings::get_enabled() &&
                                    (stereoMode == 2 || stereoMode == 3) &&
                                    other->get_stereoTargetEye().value__ !=
                                        UnityEngine::StereoTargetEyeMask::None.value__;
    if (textureArrayStereo) {
      // SetStereoProjectionMatrix is only legal in physical MultiPass. Quest
      // reports an error for it in Multiview and can retain a partial override,
      // making the two eyes diverge. Leave both eye matrices to XR and copy only
      // the camera's generic state used by authored shaders.
      try {
        if (_stereoMatricesApplied) {
          camera->ResetStereoProjectionMatrices();
          camera->ResetStereoViewMatrices();
          _stereoMatricesApplied = false;
        }
        camera->set_projectionMatrix(other->get_projectionMatrix());
        camera->set_nonJitteredProjectionMatrix(other->get_nonJitteredProjectionMatrix());
        camera->set_worldToCameraMatrix(other->get_worldToCameraMatrix());
        camera->ResetCullingMatrix();

        (void)0;
      } catch (std::exception const& ex) {
        // Never leave only one eye overridden after a partial failure.
        camera->ResetStereoProjectionMatrices();
        camera->ResetStereoViewMatrices();
        camera->ResetCullingMatrix();
        _stereoMatricesApplied = false;
        (void)0;
      } catch (...) {
        camera->ResetStereoProjectionMatrices();
        camera->ResetStereoViewMatrices();
        camera->ResetCullingMatrix();
        _stereoMatricesApplied = false;
        (void)0;
      }
    } else if (!actualMultipass) {
      if (_stereoMatricesApplied) {
        camera->ResetStereoProjectionMatrices();
        camera->ResetStereoViewMatrices();
        _stereoMatricesApplied = false;
      }
      camera->set_cullingMatrix(
          UnityEngine::Matrix4x4::op_Multiply(other->get_projectionMatrix(), other->get_worldToCameraMatrix()));
      camera->set_projectionMatrix(other->get_projectionMatrix());
      camera->set_nonJitteredProjectionMatrix(other->get_nonJitteredProjectionMatrix());
      camera->set_worldToCameraMatrix(other->get_worldToCameraMatrix());
    } else if (_stereoMatricesApplied) {
      camera->ResetStereoProjectionMatrices();
      camera->ResetStereoViewMatrices();
      camera->ResetCullingMatrix();
      _stereoMatricesApplied = false;
    }
  }

  auto* culling = GetComponent<CullingCameraController*>();
  if (IsManagedAlive(culling)) {
    culling->CullingPreCull();
  }
}

void SecondaryCameraController::OnPostRender() {
  auto* culling = GetComponent<CullingCameraController*>();
  if (IsManagedAlive(culling)) {
    culling->CullingPostRender();
  }
}

void SecondaryCameraController::OnRenderImage(UnityEngine::RenderTexture* src,
                                              UnityEngine::RenderTexture* dest) {
  (void)dest;
  auto* camera = GetCamera();
  if (!IsManagedAlive(camera) || !IsManagedAlive(src) || cameraName.empty()) return;
  Runtime::Instance().CaptureSecondaryCameraFrame(cameraName, camera, src);
  // Deliberately do not blit to dest. This targetless helper camera renders
  // immediately before the main camera, which overwrites the headset target.
  // A second blit here adds a full-screen GPU pass without affecting the map's
  // captured texture (matching upstream Vivify's secondary-camera path).
}

UnityEngine::Camera* SecondaryCameraController::GetCamera() {
  if (!IsManagedAlive(_camera)) {
    auto go = get_gameObject();
    _camera = IsManagedAlive(go.unsafePtr()) ? go->GetComponent<UnityEngine::Camera*>() : nullptr;
  }
  return _camera;
}

void SecondaryCameraController::OnDisable() {
  auto& runtime = Runtime::Instance();
  if (runtime.GetCurrentBeatmapData() == nullptr) return;
  auto* culling = GetComponent<CullingCameraController*>();
  if (IsManagedAlive(culling)) {
    culling->CullingPostRender();
  }
}

void SecondaryCameraController::OnDestroy() {
  auto& runtime = Runtime::Instance();
  if (runtime.GetCurrentBeatmapData() != nullptr) {
    auto* culling = GetComponent<CullingCameraController*>();
    if (IsManagedAlive(culling)) culling->CullingPostRender();
  }
  _camera = nullptr;
  _stereoMatricesApplied = false;
  cameraName.clear();
}

void MultipassKeywordController::Awake() {
  auto gameObject = get_gameObject();
  if (IsManagedAlive(gameObject.unsafePtr())) {
    _camera = gameObject->GetComponent<UnityEngine::Camera*>();
  }
}

void MultipassKeywordController::OnPreRender() {
  if (!IsManagedAlive(_camera)) {
    auto gameObject = get_gameObject();
    _camera = IsManagedAlive(gameObject.unsafePtr()) ? gameObject->GetComponent<UnityEngine::Camera*>() : nullptr;
  }
  SetMultipassShaderStateForCamera(_camera);
}

void MultipassKeywordController::OnDisable() {
  SetMultipassShaderState(false);
}

void RuntimeBehaviour::Update() {
  Runtime::Instance().Update();
}

void RuntimeBehaviour::OnApplicationPause(bool paused) {
  Runtime::Instance().SetApplicationPaused(paused);
}

void RuntimeBehaviour::OnApplicationFocus(bool focused) {
  Runtime::Instance().SetApplicationFocused(focused);
}

void RuntimeBehaviour::OnDestroy() {
  Runtime::Instance().OnBehaviourDestroyed(this);
}

void SingleViewCameraShaders::OnPreCull() {
  // Recover a missed callback before capturing fresh state. Do not swap any
  // shader on native bundles; the binding-only guard is independent of donors.
  if (_importSeparateScope || _importLegacyScope || _importBindingScope) OnPostRender();
  auto* camera = GetComponent<UnityEngine::Camera*>();
  if (Runtime::Instance().UsingPcConversion() || SeparateEye::NativeWireframeDonors()) _importSeparateScope = SeparateEye::BeginTextureCamera(this, camera);
  if (!_importSeparateScope && protectAuthoredBindings) _importBindingScope = SeparateEye::BeginTextureCameraBindings(this, camera);
}
void SingleViewCameraShaders::OnPreRender() {
  if (!_importSeparateScope && !_importLegacyScope && GetSingleViewMapCameras() && Runtime::Instance().UsingPcConversion()) _importLegacyScope = Runtime::Instance().BeginSingleViewCamera();
}
void SingleViewCameraShaders::OnPostRender() {
  if (_importLegacyScope) Runtime::Instance().EndSingleViewCamera();
  if (_importSeparateScope || _importBindingScope) SeparateEye::EndTextureCamera(this);
  _importSeparateScope = _importLegacyScope = _importBindingScope = false;
}
void SingleViewCameraShaders::OnDisable() { OnPostRender(); }
void SeparateEyeCapture::OnRenderImage(UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest) {
  SeparateEye::RenderEyeImage(GetComponent<UnityEngine::Camera*>(), src, dest);
}

void CameraApplier::OnPreCull() {
  auto& runtime = Runtime::Instance();
  if (IsMenuMainCamera(this) || !runtime.IsCameraApplierCurrent(this)) return;
  runtime.RestoreSecondaryCullingLayers();
  if (cameraName == "_Main") {
    // Recover an interrupted texture/probe callback before the actual XR camera.
    SeparateEye::RecoverTextureCameraScopes();
    runtime.RestoreMainViewMaterials();
    runtime.FieldOfViewPreCull(GetComponent<UnityEngine::Camera*>());
  }
  (void)0;
  if (cameraName == "_Main" && (runtime.UsingPcConversion() || SeparateEye::NativeWireframeDonors()) && runtime.BeginCameraRender(this)) {
    struct Scope { Runtime& r; CameraApplier* c; ~Scope() { r.EndCameraRender(c); } } scope{runtime, this};
    try { SeparateEye::PrepareFrame(GetComponent<UnityEngine::Camera*>(), this); }
    catch (...) { SeparateEye::CancelFrame(); }
  }
}

void CameraApplier::OnPreRender() {

  auto& runtime = Runtime::Instance();
  if (IsMenuMainCamera(this) || !runtime.IsCameraApplierCurrent(this)) return;
  runtime.BindSecondaryCameraTextures();

  auto go = get_gameObject();
  auto* camera = IsManagedAlive(go.unsafePtr()) ? go->GetComponent<UnityEngine::Camera*>() : nullptr;
  runtime.AddMidRenderCommandBuffers(camera, this);
}

void CameraApplier::OnPostRender() {
  if (cameraName == "_Main") SeparateEye::RestoreMainCamera(GetComponent<UnityEngine::Camera*>());
  // Mid-render buffers are immutable for a given generation/render signature
  // and remain attached across identical frames. They are rebuilt when an
  // event, texture, camera or descriptor changes, and are still removed
  // synchronously by OnDisable/OnDestroy and every runtime reset.
}

void CameraApplier::OnDisable() {
  if (cameraName == "_Main") SeparateEye::CancelFrame();
  // Unity may disable the gameplay camera without delivering the matching
  // OnPostRender callback (level completion, retry and menu transitions all do
  // this). Remove authored command buffers synchronously so they cannot retain
  // map materials into a later menu/result render.
  Runtime::Instance().RemoveMidRenderCommandBuffers(this);
}

void CameraApplier::OnDestroy() {
  if (cameraName == "_Main") SeparateEye::CancelFrame();
  Runtime::Instance().OnCameraApplierDestroyed(this);
  sessionGeneration = 0;
  hasMainEffect = false;
  imageEffectController = nullptr;
  mainEffectController = nullptr;
}

void CameraApplier::OnRenderImage(UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest) {
  auto& runtime = Runtime::Instance();
  if (IsMenuMainCamera(this) || !runtime.BeginCameraRender(this)) {
    // Keep the stable baseline's camera-boundary stereo copy behavior outside
    // active gameplay ownership.
    if (!runtime.CopyStereoRenderTexture(src, dest)) {
      UnityEngine::Graphics::Blit(src, dest);
    }
    return;
  }

  struct RenderScope final {
    Runtime& runtime;
    CameraApplier* owner;
    ~RenderScope() { runtime.EndCameraRender(owner); }
  } renderScope{runtime, this};

  if (cameraName == "_Main" && (runtime.UsingPcConversion() || SeparateEye::NativeWireframeDonors())) {
    (void)0;
    if (runtime.UsingPcConversion()) MirrorProbe::Run(src);
    if (GetExperimentalSeparateEye() && SeparateEye::TryRender(GetComponent<UnityEngine::Camera*>(), src, dest, this)) {
      runtime.CacheMainRenderDescriptor(src);
      return;
    }
  }

  RenderEffects(src, dest);
}


void CameraApplier::RenderEffects(UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest) {
  auto& runtime = Runtime::Instance();
  if (!SeparateEye::IsRenderingEye() && (!runtime.FluxR99Active() || cameraName=="_Main")) runtime.CacheMainRenderDescriptor(src);

  // 0.5.5 outer image-effect ownership: render Beat Saber's MainEffectSO
  // directly between Vivify's pre/post chains instead of invoking the broader
  // ImageEffectController callback. This was the path that produced the large
  // FPS recovery on-device. The stable compositor underneath is intentionally
  // left intact so Lumi keeps its proven mirror fix.
  bool const cheapFlux= cameraName=="_Main" && runtime.FluxBloomCompatibilityActive();
  if ((hasMainEffect || cheapFlux) && IsManagedAlive(mainEffectController) &&
      mainEffectController->_mainEffectContainer.ptr() != nullptr &&
      IsManagedAlive(mainEffectController->_mainEffectContainer)) {
    auto mainEffectSO = mainEffectController->_mainEffectContainer->get_mainEffect();
    if (mainEffectSO.ptr() != nullptr && IsManagedAlive(mainEffectSO) &&
        mainEffectSO->get_hasPostProcessEffect()) {
      bool const ownMainEffectState = !SeparateEye::IsRenderingEye();
      // R121: close the game lighting scope even if a render or blit throws.
      bool mainStateOpen = false;
      auto beginMain = [&]() { if (ownMainEffectState) { mainStateOpen = true; mainEffectController->OnPreRender(); } };
      auto endMain = [&]() { if (mainStateOpen) { mainStateOpen = false; mainEffectController->OnPostRender(); } };
      struct CloseMainState { decltype(endMain)& close; ~CloseMainState() { try { close(); } catch (...) {} } } closeMainState{endMain};
      // Same pre/main/post boundaries and camera setup as the successful
      // bloom-on run, but replace only the main effect's costly render call.
      auto renderMain = [&](UnityEngine::RenderTexture* input, UnityEngine::RenderTexture* output) {
        if (cheapFlux) {
          (void)0;
          if (input!=output && !runtime.CopyStereoRenderTexture(input,output)) UnityEngine::Graphics::Blit(input,output);
        } else mainEffectSO->Render(input,output,mainEffectController->____fadeValue);
      };
      bool const hasPreEffects = !runtime.GetPreEffectsEmpty();
      bool const hasPostEffects = !runtime.GetPostEffectsEmpty();
      if (runtime.IsResetting() || GetDisableAllBlits() ||
          (!hasPreEffects && !hasPostEffects)) {
        beginMain();
        renderMain(src, dest);
        endMain();
        return;
      }

      if(cheapFlux && runtime.FluxR99Active()) {
        // There is no game pyramid Render in this path. Preserve the setup
        // callbacks and authored order, but don't shuttle an unchanged image
        // through two full-resolution stereo temporaries.
        if(!hasPreEffects && hasPostEffects) {
          beginMain();
          endMain();
          runtime.ApplyBlits(src,dest,cameraName,2);
          return;
        }
        auto directDesc=src->get_descriptor();
        directDesc.set_msaaSamples(1); directDesc.set_depthBufferBits(0);
        directDesc.set_useDynamicScale(false);
        directDesc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
        auto direct=UnityEngine::RenderTexture::GetTemporary(directDesc);
        if(IsManagedAlive(direct.unsafePtr())) {
          struct Release { UnityEngine::RenderTexture* rt; ~Release(){if(IsManagedAlive(rt))UnityEngine::RenderTexture::ReleaseTemporary(rt);} } release{direct.unsafePtr()};
          runtime.ApplyBlits(src,direct.unsafePtr(),cameraName,1);
          beginMain();
          if(!hasPostEffects)renderMain(direct.unsafePtr(),dest);
          endMain();
          if(hasPostEffects)runtime.ApplyBlits(direct.unsafePtr(),dest,cameraName,2);
          return;
        }
      }
      auto desc = src->get_descriptor();
      desc.set_msaaSamples(1);
      desc.set_depthBufferBits(0);
      // These images are sampled by subsequent passes, not transient tile
      // attachments. Inheriting memoryless color can discard their contents.
      desc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
      struct ReleaseScratch {
        UnityEngine::RenderTexture* rt;
        ~ReleaseScratch() { try { if (IsManagedAlive(rt)) UnityEngine::RenderTexture::ReleaseTemporary(rt); } catch (...) {} }
      };
      auto temp = UnityEngine::RenderTexture::GetTemporary(desc);
      ReleaseScratch release1{temp.unsafePtr()};
      auto temp2 = UnityEngine::RenderTexture::GetTemporary(desc);
      ReleaseScratch release2{temp2.unsafePtr()};
      bool const tempValid = IsManagedAlive(temp.unsafePtr());
      bool const temp2Valid = IsManagedAlive(temp2.unsafePtr());

      // R139: the empty half of a pre/main/post chain is just a color
      // transfer. Use the same game main effect once, with equivalent resolved
      // arrays, and omit only that transfer. Keep the existing paths for native
      // maps, explicit eye rendering, shared/in-place targets and unknown RTs.
      if(tempValid && temp2Valid && !cheapFlux && cameraName=="_Main" && !SeparateEye::IsRenderingEye()) {
        auto contract=[](UnityEngine::RenderTexture* rt){
          using Vivify::RenderPerformanceR139::ImageContract;
          if(!IsManagedAlive(rt))return ImageContract{};
          auto a=rt->get_descriptor(),fixed=a;
          fixed.set_useDynamicScale(false);fixed.set_useMipMap(false);fixed.set_autoGenerateMips(false);
          bool const array=a.get_dimension()==UnityEngine::Rendering::TextureDimension::Tex2DArray;
          return ImageContract{a.get_width(),a.get_height(),a.get_graphicsFormat().value__,a.get_depthStencilFormat().value__,a.get_dimension().value__,
            a.get_volumeDepth(),rt->get_vrUsage().value__,a.get_msaaSamples(),static_cast<int>(a._flags.value__),
            rt->get_filterMode().value__,rt->get_wrapMode().value__,array&&a._flags.value__==fixed._flags.value__,
            a._memoryless_k__BackingField.value__==UnityEngine::RenderTextureMemoryless::None.value__,rt->IsCreated()};
        };
        using namespace Vivify::RenderPerformanceR139;
        auto boundary=Select(hasPreEffects,hasPostEffects,runtime.UsingPcConversion(),true,src!=dest&&IsManagedAlive(dest),
          hasPreEffects?Equivalent(contract(temp2.unsafePtr()),contract(dest)):Equivalent(contract(src),contract(temp.unsafePtr())));
        if(boundary==Boundary::PreOnly){
          runtime.ApplyBlits(src,temp.unsafePtr(),cameraName,1);
          beginMain();renderMain(temp.unsafePtr(),dest);endMain();return;
        }
        if(boundary==Boundary::PostOnly){
          beginMain();renderMain(src,temp2.unsafePtr());endMain();
          runtime.ApplyBlits(temp2.unsafePtr(),dest,cameraName,2);return;
        }
      }
      if (tempValid && temp2Valid) {
        runtime.ApplyBlits(src, temp.unsafePtr(), cameraName, 1);
        beginMain();
        renderMain(temp.unsafePtr(), temp2.unsafePtr());
        endMain();
        runtime.ApplyBlits(temp2.unsafePtr(), dest, cameraName, 2);
      } else if (tempValid) {
        runtime.ApplyBlits(src, temp.unsafePtr(), cameraName, 1);
        beginMain();
        renderMain(temp.unsafePtr(), dest);
        endMain();
        runtime.ApplyBlits(dest, dest, cameraName, 2);
      } else {
        beginMain();
        renderMain(src, dest);
        endMain();
        runtime.ApplyBlits(dest, dest, cameraName, 2);
      }

      return;
    }
  }

  runtime.ApplyBlits(src, dest, cameraName, 0);
}

}
