#pragma once
#include <string>
#include <set>
#include "VivifyCompat.hpp"
#include "UnityEngine/TextureWrapMode.hpp"
#include "UnityEngine/Matrix4x4.hpp"
#include "UnityEngine/ReflectionProbe.hpp"
#include "GlobalNamespace/Mirror.hpp"
#include <vector>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <optional>
#include <chrono>
#include <functional>
#include <mutex>
#include <memory>
#include "UnityEngine/AssetBundleCreateRequest.hpp"
#include "UnityEngine/AssetBundleRequest.hpp"
#include <cstdint>
#include "VivifyNativeGrabFix.hpp"
#include "VivifyGrabLifecycle.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include "VivifyFluxR99Policy.hpp"
#include "VivifyLifecycle.hpp"
#include "VivifyQuestPerformance.hpp"
#include "VivifyTypes.hpp"
#include "VivifyBundleConvert.hpp"
#include "VivifyModelCatalog.hpp"
#include "UnityEngine/Rendering/CommandBuffer.hpp"
#include "beatsaber-hook/shared/utils/typedefs-wrappers.hpp"

namespace Vivify {
inline UnityEngine::Matrix4x4 BothEyesCulling(UnityEngine::Matrix4x4 const& left, UnityEngine::Matrix4x4 const& right) {
  auto tangents = [](UnityEngine::Matrix4x4 const& m, float& l, float& r, float& b, float& t) {
    l = (m.m02 - 1.0f) / m.m00;
    r = (m.m02 + 1.0f) / m.m00;
    b = (m.m12 - 1.0f) / m.m11;
    t = (m.m12 + 1.0f) / m.m11;
  };
  float l0, r0, b0, t0, l1, r1, b1, t1;
  tangents(left, l0, r0, b0, t0);
  tangents(right, l1, r1, b1, t1);
  // A little extra for the eyes sitting either side of the head's centre.
  float const margin = 0.05f;
  float const l = std::min(l0, l1) - margin, r = std::max(r0, r1) + margin;
  float const b = std::min(b0, b1) - margin, t = std::max(t0, t1) + margin;
  UnityEngine::Matrix4x4 m = left;
  m.m00 = 2.0f / (r - l);
  m.m01 = 0.0f;
  m.m02 = (r + l) / (r - l);
  m.m10 = 0.0f;
  m.m11 = 2.0f / (t - b);
  m.m12 = (t + b) / (t - b);
  return m;
}
inline UnityEngine::RenderTexture* ClampWrap(UnityEngine::RenderTexture* texture) {
  if (texture && IsManagedAlive(texture)) texture->set_wrapMode(UnityEngine::TextureWrapMode::Clamp);
  return texture;
}

struct FollowedSaberTrail;
struct RuntimeBehaviour;
struct CullingCameraController;
struct MultipassKeywordController;
struct CameraApplier;

class Runtime {
public:

  // Donor bundle-selection API; retained alongside the original lifecycle.
  void ReselectCurrentLevel();
  // Queue the real single-player launch, not level selection. Callbacks own their managed roots.
  bool QueueSelectedPlay(std::string const& levelId, std::function<bool()> valid, std::function<void()> resume);
  bool HasQueuedPlay() const { return static_cast<bool>(_queuedPlayResume); }
  void PollQueuedPlay();
  void CancelQueuedPlay();
  std::string const& SelectedLevelPath() const { return _selectedLevelPath; }
  bool SelectedMapHasVivify() const { return _selectedMapHasVivifyRequirement; }
  bool StockNoodleMirrorSession() const {return _stockNoodleMirrorSession && !_isResetting;}
  static Runtime& Instance();

  CustomJSONData::CustomBeatmapData* GetCurrentBeatmapData() const { return _currentBeatmapData; }
  bool IsResetting() const { return _isResetting; }
  bool IsPauseMenuActive() const { return _pauseMenuActive; }
  bool IsVisiblePause() const { return _pauseMenuActive && _pauseMenuRequested && !_applicationPaused && _applicationFocused; }
  bool IsRenderSuspended() const { return _applicationPaused || !_applicationFocused || (_pauseMenuActive && !IsVisiblePause()); }
  void SetPausedRenderSuspended(bool suspended);
  bool HasSecondaryCameras() const { return !_secondaryCameras.empty(); }
  // Camera property state intentionally survives DestroyObject, until level reset.
  // Keep nested-camera isolation for the rest of a native map, including the
  // main-only outro after its final authored camera has been destroyed.
  bool HasAuthoredSecondaryCameraHistory() const {
    for (auto const& [id, properties] : _cameraProperties)
      if (id != kMainCameraId) return true;
    return false;
  }
  bool NeedsNativeCameraIsolation() const {
    return _currentBeatmapData != nullptr && !_isResetting && !IsRenderSuspended() &&
           !UsingPcConversion() && HasAuthoredSecondaryCameraHistory();
  }

  bool IsMultiplayerGameplayForEyeRenderer() { return IsInMultiplayerGameplay(); }
  bool HasSharedEyeEffectTargets() const {
    for (auto const* effects : {&_preEffects, &_postEffects}) for (auto const& effect : *effects) {
      if (effect.data.source != kMainCameraId) return true;
      for (auto const& target : effect.data.targets) if (target != kMainCameraId) return true;
    }
    return false;
  }
  bool UsingPcConversion() const;
  std::set<std::string> GrabTextureNames() {
    std::lock_guard lock(_depthScanMutex);
    if ((!UsingPcConversion() && !_nativeResolvedGrabCandidate) || _importGrabBundlePath != _preloadedBundlePath) return {};
    return _importGrabTextureNames;
  }
  bool HasAuthoredGlassCapture() {
    std::lock_guard lock(_depthScanMutex);
    return UsingPcConversion() && _importGrabBundlePath==_preloadedBundlePath && _authoredGlassCapture;
  }
  bool HasNativeResolvedGrabCandidate(){
    std::lock_guard lock(_depthScanMutex);
    // Never force a resolved target or probe grab alias on converted Aether in this test.
    return _nativeResolvedGrabCandidate && _importGrabBundlePath==_preloadedBundlePath &&
        !GrabLifecycle::AuthoredOnly(_authoredGlassCapture, UsingPcConversion());
  }

  bool CanUseNativeStereoEffects() const;
  bool TryApplyStereoBlits(UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest, std::string const& cameraName, int phase);
  void ConfigureMirrorCamera(UnityEngine::Camera* camera);
  void InstallImportCameraCallbacks();
  void NoteReflectionProbes(UnityEngine::GameObject* root);
  void RefreshSlowProbes();
  void ImportCameraPreCull(UnityEngine::Camera* camera);
  void ImportCameraPostRender(UnityEngine::Camera* camera);
  void ApplyVivifyFoveation();
  void RestoreVivifyFoveation();
  void UpdateNoteDrawDistance();
  void FieldOfViewPreCull(UnityEngine::Camera* camera);
  void ApplyFieldOfView(UnityEngine::Camera* camera);
  void WidenFieldOfView(UnityEngine::Camera* camera);
  void RestoreFieldOfView();
  void ApplyForcedBloom();
  void RestoreForcedBloom();
  bool FluxBloomCompatibilityActive() const { return _fluxBloomCompatibility; }
  bool FluxR99Active() const {
    return _r99FullNativeRepair && FluxR99Policy::Enabled(_r99FluxMode) && _currentBeatmapData!=nullptr &&
           !UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999";
  }
  bool FluxR99LibraryActive() { return FluxR99Active() && FluxR99Policy::Library(CurrentSongTime()); }
  bool ShouldBypassFluxBloom(GlobalNamespace::ImageEffectController* controller) const;

  void HideGameMirrors();
  void RestoreGameMirrors();
  std::optional<bool> ImportedMapShadersNeedSceneDepth() { return MapShadersNeedSceneDepth(); }

  bool GetPreEffectsEmpty() const { return _preEffects.empty(); }
  bool GetPostEffectsEmpty() const { return _postEffects.empty(); }

  void AddMidRenderCommandBuffers(UnityEngine::Camera* camera, CameraApplier* owner);
  void RemoveMidRenderCommandBuffers(CameraApplier* owner = nullptr);
  void CacheMainRenderDescriptor(UnityEngine::RenderTexture* src);
  bool HasMidRenderEffects() const {
    for (auto const& bucket : _midEffects) {
      if (!bucket.empty()) return true;
    }
    return false;
  }

  bool LateLoad();
  // Personal library is independent of the map's own asset/track/timeline state.
  bool HasVisualSession() const { return _currentBeatmapData != nullptr || _personalModelSession; }
  bool EnsurePersonalModelSession();
  void PollPersonalModels(bool inMenu);
  bool PollPersonalModelPreviews();
  void ReleasePersonalModels();
  void DecodePersonalMaterialTextures(UnityEngine::Material*,std::vector<std::pair<UnityEngine::Texture*,UnityEngine::Texture*>>&);
  void ReleasePersonalDecodedTextures(std::vector<std::pair<UnityEngine::Texture*,UnityEngine::Texture*>>&);
  bool AllowPersonalCategory(bool notes);
  CustomJSONData::CustomBeatmapData* _personalPolicyChart=nullptr;
  bool _personalChartNotes=false,_personalChartSabers=false;
  std::array<std::string,4> EffectivePersonalModelSelections() const;
  bool HasRsihSaberOverride() const { return _personalRsihReady && _personalRequested==EffectivePersonalModelSelections() && _selectedMapHasVivifyRequirement && Models::RsihTransmissionTarget(_selectedLevelPath); }
  void FinishRsihPreparation();
  void RequestPersonalPreparationRetry(){_personalRetryRequested=true;}
  std::string PersonalModelStatusText() const { return _personalStatus; }
  bool HasPersonalModelAssets() const { return !_personalAssignments.empty(); }
  void RestorePersonalReflectionBlocks(GlobalNamespace::MaterialPropertyBlockController* controller);
  void Update();
  bool IsMultiplayerModLoaded() const;
  bool IsInMultiplayerGameplay();
  bool ShouldDisableVisualsForMultiplayer();
  void OnBehaviourDestroyed(RuntimeBehaviour* behaviour);
  void SetPauseMenuActive(bool active);
  void SetApplicationPaused(bool paused);
  void SetApplicationFocused(bool focused);
  void HandleScenesWillDismiss();
  bool ShouldDeferNaturalCompletionTransition() const;
  void HandleGameplayRestart();
  void RefreshMultipassRendering();
  void RefreshIsolationSettings();

  void RegisterSyncedObject(UnityEngine::GameObject* root,
                            float eventStartSongTime, bool borrowedSaber = false, bool pooledVideo = false, bool suppressParticles = false);
  void UnregisterSyncedObject(UnityEngine::GameObject* root);

  std::vector<AssignedPrefabInfo*> FindAssignedPrefabs(std::string_view objectType,
                                                       GlobalNamespace::NoteData* noteData,
                                                       AssignedPrefabKind kind);
  std::vector<AssignedPrefabInfo*> FindAssignedSaberPrefabs(int type);
  std::vector<AssignedPrefabInfo*> FindAssignedSaberTrailPrefabs(int type);
  std::vector<AssignedPrefabInfo*> FindAssignedDebrisPrefabs(GlobalNamespace::NoteData* noteData);

  bool IsReduceDebrisEnabled();
  void PushActiveDebrisPrefabs(std::vector<AssignedPrefabInfo*> infos, GlobalNamespace::NoteController* note);
  void PopActiveDebrisPrefabs();
  void ApplyNotePrefabFor(GlobalNamespace::NoteController* noteController);
  void PreparePersonalNoteReuse(GlobalNamespace::NoteController* noteController, GlobalNamespace::NoteData* next);
  void RestorePersonalNoteCuesAfterInit(GlobalNamespace::NoteController* noteController);
  void RestoreNoteVisuals(GlobalNamespace::NoteController* noteController);
  void RestoreDebrisVisuals(GlobalNamespace::NoteDebris* debris);
  void RestoreSaberVisuals(GlobalNamespace::SaberModelController* smc);
  // Saber lifecycle hooks must never swallow callbacks belonging to a separate
  // custom-saber mod. Only Vivify-created followed trails/renderers are owned.
  bool OwnsSaberTrail(GlobalNamespace::SaberTrail* trail) const;
  bool OwnsSaberTrailRenderer(GlobalNamespace::SaberTrailRenderer* renderer) const;
  void ReplaceNoteVisuals(GlobalNamespace::NoteController* noteController,
                          std::vector<AssignedPrefabInfo*> const& infos);
  void TrackSaberModel(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber,
                       UnityEngine::Transform* parent);
  void ApplySaberVisualsToActive();
  void ApplySaberVisuals(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber,
                         UnityEngine::Transform* replacementParent, UnityEngine::Transform* visualRoot);
  void ReplaceDebrisVisuals(GlobalNamespace::NoteDebris* debris, UnityEngine::Vector3 notePos, UnityEngine::Quaternion noteRot,
                          UnityEngine::Vector3 noteScale, UnityEngine::Vector3 cutPoint, UnityEngine::Vector3 cutNormal);

  void ApplyBlits(UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest,
                  std::string const& cameraName = "_Main", int phase = 0);
  UnityEngine::Material* BlitMaterialFor(UnityEngine::Material* material,
                                        UnityEngine::RenderTexture* destination);
  void SyncSingleViewBlitMaterials();
  void DisableRealtimeShadowsForLevel();
  bool CopyStereoRenderTexture(UnityEngine::RenderTexture* src,
                               UnityEngine::RenderTexture* dest);

  void BindSecondaryCameraTextures();
  void CaptureSecondaryCameraFrame(std::string const& cameraName, UnityEngine::Camera* camera,
                                   UnityEngine::RenderTexture* src);
  void RestoreSecondaryCullingLayers();

  bool IsCameraApplierCurrent(CameraApplier* applier) const;
  bool BeginCameraRender(CameraApplier* applier);
  void EndCameraRender(CameraApplier* applier);
  bool ShouldSuppressOriginalImageEffect(GlobalNamespace::ImageEffectController* controller) const;
  void OnCameraApplierDestroyed(CameraApplier* applier);

  // Internal lifecycle entry points used by callback adapters and reset actions
  // implemented in other translation units. These are part of Runtime's
  // internal C++ interface, not the public mod API.
  bool BeginSingleViewCamera();
  void EndSingleViewCamera();
  void RestoreMainViewMaterials();
  void ReleaseBundlesForReset();

private:
  enum class ResetMode : std::uint8_t {
    GameplayPreparation,
    LiveScene,
    EarlySceneTransition,
    LateSceneTransition,
  };

  Runtime() = default;

  static void OnCustomEventStatic(GlobalNamespace::BeatmapCallbacksController* callbackController,
                                  CustomJSONData::CustomEventData* customEventData);
  void EnsureBehaviour();
  void TryPrepareSelectedBeatmapFromScene();
  void ResetRuntime(ResetMode mode = ResetMode::LiveScene);
  void FinishPendingReset();
  float CurrentSongTime();
  float CurrentVisualSongTime();
  void DetectSongRestart();
  float CurrentBpm() const;
  float DurationBeatsToSeconds(float durationBeats) const;
  bool IsAlive(UnityEngine::Object* object) const;
  void UpdateSyncedObjects();
  void ApplyPauseState();
  bool IsLeftHanded();
  UnityEngine::Transform* EnsureMirroredPrefabParent();

  void UpdatePrefabAnimationSpeed();



  void HandleLevelSelected(SongCore::API::LevelSelect::LevelWasSelectedEventArgs const& event);
  void DownloadBundle(uint32_t checksum, std::string const& levelPath, std::function<void(bool)> callback);
  void PreloadBundle(std::string const& bundlePath);
  void LoadMainBundle();
  void CacheBundleAssets();
  void IndexBundleAsset(UnityEngine::Object* asset,std::string const& path);
  void PollMainPreload();
  void ScanBundleForSceneDepth(std::string const& bundlePath);
  UnityEngine::Object* GetAssetObject(std::string_view assetName) const;
  template <typename T>
  T* GetAssetAs(std::string_view assetName) const {
    auto* asset = GetAssetObject(assetName);
    if (asset == nullptr) {
      return nullptr;
    }
    return il2cpp_utils::try_cast<T>(asset).value_or(nullptr);
  }

  UnityEngine::RenderTextureFormat SupportedRenderTextureFormat(UnityEngine::RenderTextureFormat requested,
                                                                std::string_view context) const;

  UnityEngine::Shader* FindUsableShader(std::string const& shaderName);
  UnityEngine::Shader* FindFallbackShader();
  void RepairMaterialShader(UnityEngine::Material* material, std::string_view context = {});
  void RepairGameObjectMaterials(UnityEngine::GameObject* gameObject, std::string_view context = {}, bool assetOnly = false);
  void ValidateParticleInstancing(UnityEngine::GameObject* gameObject, std::string_view context);
  void ApplyStereoKeywords(UnityEngine::Material* material) const;
  void ApplyGameObjectStereoKeywords(UnityEngine::GameObject* gameObject);
  void RefreshLoadedMaterialStereoKeywords();
  void RepairLoadedMaterialShaders();
  void SetMaterialKeyword(UnityEngine::Material* material, ::StringW keyword, bool enabled) const;

  void HandleCustomEvent(GlobalNamespace::BeatmapCallbacksController* callbackController,
                         CustomJSONData::CustomEventData* customEventData);
  void DispatchEvent(std::string_view type, CustomJSONData::CustomEventData* customEventData,
                     rapidjson::Value const& json);
  CustomJSONData::CustomBeatmapData* GetCustomBeatmapData(GlobalNamespace::BeatmapCallbacksController* callbackController);
  bool EnsureBeatmapPrepared(GlobalNamespace::BeatmapCallbacksController* callbackController, float triggerTime = 0.0f);
  void PrepareBeatmap(CustomJSONData::CustomBeatmapData* beatmapData,
                      float triggerTime,
                      GlobalNamespace::BeatmapCallbacksController* callbackController);

  void ApplyMissedVivifyEvents(float upToTime);
  bool QueueStartupPostProcessingEvent(std::string_view type,
                                       CustomJSONData::CustomEventData* customEventData);
  void UpdateStartupPostProcessingEvents();
  rapidjson::Value const* GetEventJson(CustomJSONData::CustomEventData* customEventData) const;
  std::optional<PointDefinitionW> MakePointDefinition(rapidjson::Value const& object,
                                                      std::string_view key,
                                                      Tracks::ffi::WrapBaseValueType type);
  std::vector<TrackW> ReadTracks(rapidjson::Value const& object, bool v2);

  std::optional<MaterialPropertyChange> ParseMaterialProperty(rapidjson::Value const& propertyJson);
  std::vector<MaterialPropertyChange> ParseMaterialProperties(rapidjson::Value const& json);
  std::optional<AnimatorPropertyChange> ParseAnimatorProperty(rapidjson::Value const& propertyJson);
  std::vector<AnimatorPropertyChange> ParseAnimatorProperties(rapidjson::Value const& json);
  bool IsAnimated(MaterialPropertyChange const& property) const;
  bool IsAnimated(AnimatorPropertyChange const& property) const;
  void ApplyMaterialProperty(UnityEngine::Material* material, MaterialPropertyChange const& property, float progress);
  void SaveOriginalMaterialProperties(UnityEngine::Material* material,
                                      std::vector<MaterialPropertyChange> const& properties);
  void RestoreMaterialProperties();
  void SaveOriginalGlobalProperty(MaterialPropertyChange const& property);
  void ApplyGlobalProperty(MaterialPropertyChange const& property, float progress);
  void ApplyAnimatorProperty(std::vector<UnityEngine::Animator*> const& animators,
                             AnimatorPropertyChange const& property, float progress);
  void HandleSetMaterialProperty(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json);
  void HandleSetAnimatorProperty(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json);
  void HandleSetGlobalProperty(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json);
  float AnimationProgress(float startTime, float duration, Functions easing, float songTime) const;
  void UpdateMaterialAnimations();
  void RefreshEndTimesHudValues();
  SafePtr<UnityEngine::Object> _endHudEnergy, _endHudScore;
  int _endHudFrame=-1, _endHudSearch=-1;
  float _endHudHealth=1.0f, _endHudRemaining=1.0f, _endHudAccuracy=1.0f, _endHudMultiplier=1.0f;
  void UpdateGlobalAnimations();
  void UpdateAnimatorAnimations();
  void RestoreGlobalProperties();
  void ReapplyCurrentGlobalProperties();
  void QueueMaterialPropertyAnimation(UnityEngine::Material* material,
                                      std::vector<MaterialPropertyChange> const& properties,
                                      float startTime, float duration, Functions easing,
                                      bool useVisualClock, std::uint64_t sequence);
  void RetireCompletedMaterialPropertyAnimations(
      UnityEngine::Material* material,
      std::vector<MaterialPropertyChange> const& properties,
      float eventTime);

  void HandleSetRenderingSettings(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json);
  void SaveRenderSetting(std::string const& name, RenderSettingKind kind);
  void ApplyRenderSettingFloat(std::string const& name, float val);
  void ApplyRenderSettingColor(std::string const& name, UnityEngine::Color val);
  void ApplyRenderSettingBool(std::string const& name, bool val);
  void ApplyRenderSettingInt(std::string const& name, int val);
  void ApplyRenderSettingObject(std::string const& name, std::string const& assetOrId);
  void ParseAndApplyRenderSetting(std::string const& key, rapidjson::Value const& parent,
                                  rapidjson::Value const& val,
                                  std::vector<RenderSettingValue>& out, bool immediate);
  void UpdateRenderSettingAnimations();
  void RestoreRenderSettings(bool transitionSafeOnly = false);
  void ReapplyCurrentRenderSettings();

  PostProcessingOrder ParsePostProcessingOrder(rapidjson::Value const& json);
  void AddOrUpdateBlitEffect(std::vector<ActiveBlitEffect>& effects, ActiveBlitEffect effect);
  void HandleBlit(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json);
  void UpdateBlitEffects();
  void HandleCreateScreenTexture(rapidjson::Value const& json);
  void HandleCreateCamera(rapidjson::Value const& json);
  std::optional<UnityEngine::DepthTextureMode> ParseDepthTextureModeName(std::string_view s);
  std::optional<UnityEngine::DepthTextureMode> ParseDepthTextureModeValue(rapidjson::Value const& value);
  void ParseCameraPropertyData(rapidjson::Value const& json, CameraPropertyData& out);
  void ApplyCameraProperties(UnityEngine::Camera* camera, CameraPropertyData const& props);
  void ApplySecondaryCameraProperties(SecondaryCameraData& data);
  void ApplyCameraGameObjectProperties(UnityEngine::Camera* camera, CameraPropertyData const& props);
  void HandleSetCameraProperty(rapidjson::Value const& json);
  void CaptureMainCameraOriginals(UnityEngine::Camera* mainCam, UnityEngine::GameObject* mainCamGO);
  void RefreshResolvedGrabTarget(UnityEngine::Camera* camera);
  void RestoreResolvedGrabTarget(bool sceneAlive);
  struct ProbeGrabScope { UnityEngine::Camera* camera; std::vector<std::pair<std::string,SafePtr<UnityEngine::Texture>>> bindings; };
  std::vector<ProbeGrabScope> _redProbeGrabScopes;
  void CaptureRedProbeGrabBindings(UnityEngine::Camera* camera);
  void RestoreRedProbeGrabBindings(UnityEngine::Camera* camera);
  void ClearResolvedGrabBinding();
  void RestoreMainCameraOriginals();
  UnityEngine::Rendering::CommandBuffer* BuildMidRenderCommandBuffer(std::vector<ActiveBlitEffect> const& effects);
  std::size_t ComputeMidRenderSignature();
  UnityEngine::Rendering::CommandBuffer* AcquireImageBlitCommandBuffer();
  void ReleaseImageBlitCommandBuffer(bool canTouchNative);
  bool EnsureMidRenderTextures();
  void EnsureDeclaredTextures();
  void ReleaseMidRenderTextures();
  UnityEngine::RenderTexture* EnsureCachedBlitTexture(UnityEngine::RenderTexture*& texture,
                                                      UnityEngine::RenderTexture* src);
  void ReleaseRenderTexture(UnityEngine::RenderTexture*& texture);
  void ReleaseCachedBlitTextures();
  void RefreshCameraComponents(bool allowCameraApplier);
  void ApplyFarCulling(UnityEngine::Camera* mainCam);
  void RestoreFarCulling(UnityEngine::Camera* mainCam);
  void RefreshCameraApplier(UnityEngine::GameObject* mainCamGO, bool allowCameraApplier);
  void DestroyCameraApplier();
  void RefreshMultipassRendering(UnityEngine::GameObject* mainCamGO);
  MultipassKeywordController* EnsureMultipassKeywordController(UnityEngine::GameObject* gameObject);
  CullingCameraController* EnsureCullingController(UnityEngine::GameObject* gameObject);
  void ApplyCullingProperty(UnityEngine::GameObject* cameraGO, std::optional<CullingMaskData> const& culling);
  void ReleaseDeclaredTextureData(DeclaredTextureData& data);
  void ReleaseSecondaryCameraData(SecondaryCameraData& data);
  UnityEngine::RenderTexture* SecondaryCameraColorRT(SecondaryCameraData const& cam);
  bool DestroyDeclaredTextureById(std::string const& id);
  bool DestroySecondaryCameraById(std::string const& id);
  bool CanUseBlitMaterial(UnityEngine::Material* material, int pass) const;

  void CleanCustomObject(UnityEngine::GameObject* go);
  void PreloadInstantiatePrefabs();
  bool PrewarmPrefabInstance(CustomJSONData::CustomEventData* customEventData);
  void UpdatePrefabPrewarm();
  std::string GetPrefabStorageId(CustomJSONData::CustomEventData* customEventData,
                                 InstantiatePrefabData const& data) const;
  void InstantiatePrefab(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json);
  bool DestroyPrefabById(std::string const& id);
  void DestroyObjects(rapidjson::Value const& json);
  void HandleAssignObjectPrefab(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json);

  void RefreshActiveNoteVisuals(std::vector<TrackW> const& affectedTracks);
  std::uint64_t ComputePrefabFingerprint(std::vector<AssignedPrefabInfo*> const& infos) const;
  std::uint64_t ComputeSaberFingerprint(std::vector<AssignedPrefabInfo*> const& modelInfos,
                                        std::vector<AssignedPrefabInfo*> const& trailInfos) const;
  bool ReplacementIntact(VisualReplacement const& replacement) const;
  void ReassertNoteReplacement(GlobalNamespace::NoteController* noteController, VisualReplacement& replacement);
  void SynchronizeBorrowedNoteVisibility();
  void SynchronizeYouNoteDissolve();
  bool AssignmentMatchesTracks(AssignedPrefabInfo const& info, GlobalNamespace::NoteData* noteData);
  bool NoteMatchesTracks(std::vector<TrackW> const& tracks, GlobalNamespace::NoteData* noteData);
  void InvalidateAssignedPrefabLookup();
  void RebuildAssignedPrefabLookup();
  void AddAssignedPrefab(std::string_view objectType, AssignedPrefabKind kind, std::string asset,
                         std::vector<TrackW> tracks, bool additive, std::optional<int> saberType = std::nullopt);
  void AddAssignedTrail(std::string asset, bool additive, int saberType,
                        std::optional<UnityEngine::Vector3> topPos, std::optional<UnityEngine::Vector3> bottomPos,
                        std::optional<float> duration, std::optional<int> samplingFrequency,
                        std::optional<int> granularity);
  bool TracksOverlap(std::vector<TrackW> const& left, std::vector<TrackW> const& right) const;
  void ClearAssignedPrefabs(std::string_view objectType, std::optional<AssignedPrefabKind> kind = std::nullopt,
                            std::optional<int> saberType = std::nullopt, std::vector<TrackW> const* tracks = nullptr);
  void RevealOriginalForAssignedPrefabs(std::string_view objectType, AssignedPrefabKind kind,
                                        std::optional<int> saberType,
                                        std::vector<TrackW> const* tracks = nullptr);
  std::vector<AssignedPrefabInfo*> GetValidPrefabInfos(std::vector<AssignedPrefabInfo*> const& infos);
  bool ShouldHideOriginal(std::vector<AssignedPrefabInfo*> const& infos) const;
  void DisableOriginalRenderers(UnityEngine::GameObject* gameObject, VisualReplacement& replacement);
  void DisableOriginalRenderers(ArrayW<UnityEngine::Renderer*, Array<UnityEngine::Renderer*>*> const& renderers,
                                VisualReplacement& replacement);
  void DisableOriginalRenderers(std::vector<UnityEngine::Renderer*> const& renderers,
                                VisualReplacement& replacement);
  UnityEngine::Transform* GetReplacementParent(GlobalNamespace::NoteController* noteController);
  GlobalNamespace::MaterialPropertyBlockController* GetReplacementMaterialPropertyBlockController(
      GlobalNamespace::NoteController* noteController, UnityEngine::Transform* replacementParent);
  void RestoreReplacementData(VisualReplacement& replacement);
  void CacheReplacementRenderers(UnityEngine::GameObject* spawned, VisualReplacement& replacement);
  void InstantiateReplacementPrefab(AssignedPrefabInfo const& info, UnityEngine::Transform* parent,
                                    VisualReplacement& replacement,
                                    float timelineStart = std::numeric_limits<float>::quiet_NaN());
  UnityEngine::Color GetSaberColor(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber);
  UnityEngine::Color GetNoteColor(GlobalNamespace::NoteController* noteController);
  void ApplyColorToRenderers(std::vector<UnityEngine::Renderer*> const& renderers, UnityEngine::Color color);
  void ApplySaberReplacementColor(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber,
                                  VisualReplacement& replacement, bool force = false);
  void ReassertSaberReplacement(GlobalNamespace::SaberModelController* smc,
                                GlobalNamespace::Saber* saber,
                                VisualReplacement& replacement);
  void UpdateSaberReplacementColors();
  GlobalNamespace::SaberTrailRenderer* FindSaberTrailRendererPrefab(GlobalNamespace::SaberModelController* smc);
  void ApplySaberTrailVisuals(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber,
                              std::vector<AssignedPrefabInfo*> const& infos, VisualReplacement& replacement,
                              UnityEngine::Transform* replacementParent, UnityEngine::Transform* visualRoot);
  void ApplyReplacementRenderersToMaterialBlock(GlobalNamespace::MaterialPropertyBlockController* mpb,
                                                VisualReplacement& replacement, bool hideOriginal);
  void ApplyReplacementRenderersToMaterialBlock(UnityEngine::GameObject* gameObject,
                                                VisualReplacement& replacement, bool hideOriginal);
  void RestoreAllVisualReplacements();
  void PurgeInvalidActiveSabers();
  void SetLayerRecursively(UnityEngine::GameObject* gameObject, int layer);

  void ArmLoadGuard(std::string const& bundlePath);
  void BeginAndroidBundleLoad(std::string const& levelPath, std::string const& androidBundlePath, bool allowLegacyRepair = true);
  bool TryAndroidShaderPrecisionRepair(std::string const& levelPath, std::string const& androidBundlePath);
  bool TryHoldMyHandRepair(std::string const& levelPath, std::string const& androidBundlePath);
  void ConvertHoldMyHandDonor(std::string const& levelPath, std::string const& androidBundlePath, std::string const& pcBundlePath, std::vector<std::string> const& names);
  void GraftHoldMyHandShaders(std::string const& donor, std::vector<std::string> const& names);
  void ClearHoldMyHandGraft();
  void BeginBundleDownload(uint32_t checksum, std::string const& levelPath, std::string const& pcBundleFallback);

  void CancelPendingDownload();
  void CheckDownloadTimeout();
  void ClearBlitCompanion();
  void ConvertPcBundleAsync(std::string const& levelPath, std::string const& sourceBundlePath);
  void DecodeUnsupportedBundleTextures();
  void ClearHdrTextureRecovery(bool clearScanHistory = true);
  bool IsHdrTextureRecoveryActive() const;
  bool BeginHdrTextureRecoveryScan(std::string const& levelPath, std::string const& androidBundlePath, bool allowLegacyRepair);
  void PrepareHdrTextureReplacementTextures();
  void ApplyHdrTextureRecovery(UnityEngine::Material* material);
  void DisarmLoadGuard();
  void DownloadBundleTo(uint32_t checksum, std::string const& destPath, std::function<void(bool)> callback);
  void EnsureGameShaderIndex();
  void FinishBlitCompanion(bool current);
  void FinishCameraCompanionGate();
  void LoadBlitCompanion(std::string const& levelPath, std::string const& companionPath, bool wantsPrefabs);

  UnityEngine::Object* LookUpAsset(std::string_view assetName) const;
  std::optional<bool> MapShadersNeedSceneDepth();
  void NoteTextureCameras(int count);
  void PollBlitCompanion();
  void PollBlitCompanionPrefabs();
  void PollShaderWarmup();
  void PrepareBlitCompanion(std::string const& levelPath, std::string const& pcBundlePath);
  void RegisterSingleViewMaterials(UnityEngine::GameObject* root);
  UnityEngine::Texture* ResolveUsableTexture(UnityEngine::Texture* texture, bool allowHdrRecovery = true);


  void SelectBundleForLevel();
  void StartShaderWarmup(std::string const& bundlePath);
  bool TryDownloadPcBundle(std::string const& levelPath);



  RuntimeBehaviour* _behaviour = nullptr;
  RuntimeLifecycle _lifecycle;
  std::optional<ResetMode> _pendingResetMode;
  bool _naturalCompletionTransitionPending = false;
  std::uint64_t _preparingGeneration = 0;
  CustomJSONData::CustomBeatmapData* _currentBeatmapData = nullptr;
  GlobalNamespace::BeatmapCallbacksController* _beatmapCallbacksController = nullptr;
  GlobalNamespace::AudioTimeSyncController* _audioTimeSyncController = nullptr;
  TracksAD::BeatmapAssociatedData* _beatmapAD = nullptr;
  TracksAD::BeatmapAssociatedData _fallbackBeatmapAD;
  UnityEngine::AssetBundle* _mainBundle = nullptr;
  struct PreparedModel { Models::Choice choice; int slot; std::string path; bool converted; std::string reflectionFallbackPath; std::string reflectionRawPath; };
  std::array<std::string,4> _personalRequested{};
  std::vector<PreparedModel> _personalPrepared;
  std::vector<UnityEngine::AssetBundle*> _personalBundles;
  std::map<std::string,UnityEngine::AssetBundle*> _personalBundlePaths;
  std::map<std::string,UnityEngine::Object*> _personalAssets;
  // Retain managed references across menu/gameplay; refresh native assets after scene retirement.
  std::vector<SafePtr<UnityEngine::Object>> _personalAssetRoots;
  bool _personalReloadAfterScene=false;
  bool _personalPlayBlocked=false;
  std::chrono::steady_clock::time_point _personalPlayDeadline{};
  void PinPersonalAsset(UnityEngine::Object* asset);
  void BeginPersonalPreparationGate();
  void FinishPersonalPreparationGate();
  // Borrowed reflection data belongs to the isolated donor bundle, not to
  // the current map. Scene-local probe anchors never outlive a gameplay reset.
  std::map<std::string,UnityEngine::Texture*> _personalReflectionCubes;
  std::map<std::string,UnityEngine::Texture*> _personalDecodedReflectionCubes;
  std::unordered_set<UnityEngine::Texture*> _personalLinearReflectionCubes;
  UnityEngine::Texture* PreparePersonalReflectionCube(std::string const& sourcePath,UnityEngine::Texture* source);
  void RefreshPersonalReflectionBindings();
  std::map<UnityEngine::Texture*,UnityEngine::GameObject*> _personalReflectionAnchors;
  struct PersonalReflectionBinding { UnityEngine::Texture* cube; UnityEngine::Vector4 hdr; };
  std::unordered_map<UnityEngine::Renderer*,PersonalReflectionBinding> _personalReflectionBindings;
  int _youDissolveFrame = -1;
  std::vector<AssignedPrefabInfo> _personalAssignments;
  bool _personalPreparationPending=false, _personalLoadAttempted=false, _personalModelSession=false;
  bool _personalRetryRequested=false;
  int _personalLoadRetries=0;
  std::chrono::steady_clock::time_point _personalRetryAt{};
  std::vector<std::pair<UnityEngine::Texture*,UnityEngine::Texture*>> _personalDecodedTextures;
  bool _personalRsihReady=false, _rsihPlayBlocked=false;
  std::chrono::steady_clock::time_point _rsihPreparationDeadline{};
  std::string _personalStatus="No personal models selected";
  int _personalNextProbeFrame=0;
  // The selected bundle is fully indexed/loaded during menu preload. Gameplay
  // preparation must reuse that cache instead of synchronously LoadAsset-ing
  // every entry a second time on the first gameplay frame.
  bool _bundleAssetCacheReady = false;
  // Only the translated launch path uses the asynchronous staging job. Native
  // repair fallbacks require immediate success/failure and stay synchronous.
  SafePtr<UnityEngine::AssetBundleCreateRequest> _mainPreloadCreate;
  SafePtr<UnityEngine::AssetBundleRequest> _mainPreloadAssets;
  SafePtrUnity<UnityEngine::AssetBundle> _mainPreloadBundle;
  std::string _mainPreloadWanted, _mainPreloadPath, _mainPreloadLevel;
  std::vector<std::string> _mainPreloadNames;
  size_t _mainPreloadIndex=0;
  uint64_t _mainPreloadEpoch=0,_mainPreloadJobEpoch=0;

  std::string _selectedLevelPath;
  std::string _selectedLevelId;
  bool _playPreparationStarted=false;
  std::function<bool()> _queuedPlayValid;
  std::function<void()> _queuedPlayResume;
  std::chrono::steady_clock::time_point _queuedPlayDeadline{},_queuedPlayFailureDeadline{},_queuedPlayRecoveryDeadline{};
  bool _queuedPlayPreloadRetried=false;
  std::string _preloadedBundlePath;
  // Scene-depth scan is asynchronous; while pending, retain depth as the safe default.
  std::string _sceneDepthScanPath;
  std::optional<bool> _sceneDepthNeeded;
  std::uint64_t _sceneDepthScanGeneration = 0;
  bool _sceneDepthDirty = false;
  bool _selectedMapHasVivifyRequirement = false;
  bool _selectedMapHasNoodleRequirement=false,_stockNoodleMirrorSession=false;
  std::unordered_map<std::string, UnityEngine::Object*> _assets;
  std::unordered_map<std::string, UnityEngine::Object*> _assetsByName;
  std::unordered_set<std::string> _ambiguousAssetAliases;
  mutable std::unordered_set<std::string> _missingAssetKeys;
  std::unordered_set<std::string> _missingInstantiatePrefabAssets;
  std::unordered_map<std::string, UnityEngine::Shader*> _supportedShadersByName;
  std::unordered_map<CustomJSONData::CustomEventData*, InstantiatePrefabData> _instantiatePrefabs;
  std::vector<CustomJSONData::CustomEventData*> _deferredPrefabPrewarms;
  std::unordered_map<std::string, LivePrefab> _livePrefabs;
  // Only runtime-owned materials, not scene object pointers. Late retirement
  // moves them here for disposal at the next safe menu/gameplay callback.
  std::vector<SafePtrUnity<UnityEngine::Material>> _r104RetiredGroundMaterials;
  std::vector<SyncedObject> _syncedObjects;
  std::vector<ActiveMaterialAnimation> _materialAnimations;
  // Desktop Vivify does not cancel an older material coroutine when a newer
  // one-frame/static write touches the same property. Keep that write for its
  // render frame, then let the older animation resume on the following frame.
  std::vector<MaterialPropertyFrameOverride> _materialPropertyFrameOverrides;
  std::uint64_t _materialPropertySequence = 0;
  std::vector<ActiveGlobalAnimation> _globalAnimations;
  std::vector<ActiveAnimatorAnimation> _animatorAnimations;

  std::vector<ActiveMaterialAnimation> _pausedMaterialAnimations;
  std::vector<ActiveGlobalAnimation> _pausedGlobalAnimations;
  std::vector<ActiveAnimatorAnimation> _pausedAnimatorAnimations;
  std::vector<ActiveRenderSettingAnimation> _pausedRenderSettingAnimations;
  std::unordered_map<UnityEngine::Material*, SavedMaterialState> _savedMaterialStates;
  std::unordered_map<int, SavedGlobalValue> _savedGlobalProperties;
  std::unordered_map<std::string, bool> _savedGlobalKeywords;

  std::unordered_map<int, SavedGlobalValue> _currentGlobalProperties;
  std::unordered_map<std::string, bool> _currentGlobalKeywords;
  std::unordered_set<UnityEngine::Material*> _repairedMaterials;
  // Generic fallback shaders are acceptable for visible prefabs, but unsafe for
  // full-screen blits because they can replace an effect with a solid white/grey pass.
  std::unordered_set<UnityEngine::Material*> _genericFallbackMaterials;
  std::unordered_map<std::string, DeclaredTextureData> _declaredTextures;
  std::unordered_map<std::string, SecondaryCameraData> _secondaryCameras;
  std::unordered_map<std::string, CameraPropertyData> _cameraProperties;
  std::vector<ActiveBlitEffect> _preEffects;
  std::vector<ActiveBlitEffect> _postEffects;

  std::array<std::vector<ActiveBlitEffect>, kMidRenderOrderCount> _midEffects;

  std::vector<std::pair<int, SafePtr<UnityEngine::Rendering::CommandBuffer>>> _activeMidCommandBuffers;
  UnityEngine::Camera* _midCommandBufferCamera = nullptr;
  CameraApplier* _midCommandBufferOwner = nullptr;
  RenderCommandCacheGate _midRenderCommandCache;

  UnityEngine::RenderTextureDescriptor _cachedMainDescriptor{};

  int _cachedMainVrUsage = -1;
  bool _hasMainDescriptor = false;

  UnityEngine::RenderTexture* _midMainRT = nullptr;
  UnityEngine::RenderTexture* _midScratchRT = nullptr;

  std::vector<UnityEngine::RenderTexture*> _midSelfBlitTemps;
  SafePtr<UnityEngine::Rendering::CommandBuffer> _imageBlitCommandBuffer;
  std::vector<UnityEngine::RenderTexture*> _imageSelfBlitTemps;
  std::vector<ActiveRenderSettingAnimation> _renderSettingAnimations;
  std::vector<SavedRenderSetting> _savedRenderSettings;
  std::vector<SavedRenderSetting> _currentRenderSettings;
  struct AssignedPrefabLookupBucket {
    std::vector<AssignedPrefabInfo*> withoutTracks;
    std::unordered_map<TrackW, std::vector<AssignedPrefabInfo*>> byTrack;
  };
  std::vector<AssignedPrefabInfo> _assignedPrefabs;
  std::unordered_map<std::string, std::array<AssignedPrefabLookupBucket, 4>> _assignedPrefabLookup;
  bool _assignedPrefabLookupDirty = true;
  std::vector<std::vector<AssignedPrefabInfo*>> _activeDebrisPrefabStack;
  std::vector<std::vector<BorrowedDebrisPart>> _borrowedDebrisStack;
  std::vector<AssignedPrefabInfo*> _lastCutDebrisPrefabs;
  UnityEngine::GameObject* _mirroredPrefabParent = nullptr;
  std::vector<ActiveSaberVisual> _activeSabers;
  // NoteController instances are pooled by Beat Saber. The Init hooks register
  // each controller here so AssignObjectPrefab can refresh the active pool
  // without a scene-wide FindObjectsOfType call for every authored event.
  std::unordered_set<GlobalNamespace::NoteController*> _activeNoteControllers;
  std::unordered_map<GlobalNamespace::NoteController*, VisualReplacement> _noteReplacements;
  std::unordered_map<GlobalNamespace::SaberModelController*, VisualReplacement> _saberReplacements;
  std::unordered_map<GlobalNamespace::NoteDebris*, VisualReplacement> _debrisReplacements;
  SafePtr<UnityEngine::MaterialPropertyBlock> _sharedColorPropertyBlock;
  CameraApplier* _cameraApplier = nullptr;
  UnityEngine::GameObject* _cameraApplierGO = nullptr;
  MultipassKeywordController* _multipassController = nullptr;

  SafePtrUnity<UnityEngine::Camera> _resolvedGrabCamera;
  std::optional<NativeGrabFix::Flags> _resolvedGrabOriginal;
  UnityEngine::GameObject* _lastMainCameraGO = nullptr;
  // Camera.main can temporarily disappear when the gameplay camera/component
  // is disabled and re-enabled. Desktop CameraPropertyController preserves its
  // cached originals across that lifecycle and reapplies manager state on
  // OnEnable; Quest must not mistake the gap for a brand-new camera.
  bool _mainCameraWasUnavailable = false;
  bool _mainCameraPropsDirty = false;
  std::optional<int> _mainCamOriginalDepthMode;
  std::optional<int> _mainCamOriginalClearFlags;
  std::optional<UnityEngine::Color> _mainCamOriginalBackgroundColor;
  std::optional<std::vector<float>> _mainCamOriginalCullDistances;
  bool _mainCamOriginalCullSpherical = false;
  int _appliedFarCulling = 0;
  int _nativeDepthMode = -1;
  int _nativeDepthMainProbeNextFrame = 0, _nativeDepthMainProbeCount = 0;
  UnityEngine::RenderTexture* _mainBlitTexture = nullptr;
  UnityEngine::RenderTexture* _scratchBlitTexture = nullptr;
  // This cache records shader-level validity only. Pass indices are validated
  // for every event because one material can legitimately be used with more
  // than one authored pass.
  mutable std::unordered_map<UnityEngine::Material*, bool> _blitMaterialValidCache;
  // Materials referenced by any authored Blit event. SetMaterialProperty on
  // these must remain callback-clocked; ordinary scene materials can safely use
  // the audible visual clock without disturbing post-processing. Pointer-based
  // classification also handles maps that mix full paths and filename aliases.
  std::unordered_set<UnityEngine::Material*> _blitMaterials;
  std::unordered_set<CustomJSONData::CustomEventData*> _catchUpAppliedCustomEvents;
  // Beat-0 fullscreen allocations are kept intact, but submitted over a few
  // stable Quest frames instead of alongside custom-saber construction.
  std::vector<CustomJSONData::CustomEventData*> _deferredStartupPostProcessingEvents;
  int _deferredSaberVisualsUntilFrame = -1;
  int _saberVisualRetryUntilFrame = -1;
  int _lastSaberIntegrityFrame = -1000;
  int _postProcessingReadyFrame = -1;
  int _nextBeatmapPrepareProbeFrame = 0;
  int _fluxRebuildNotBeforeFrame = -1;
  int _nextSyncedObjectPurgeFrame = 0;
  float _lastSongTime = -1.0f;
  float _lastSongEndTime = -1.0f; // R101F: scalar snapshot, never dereference a retired audio controller for reporting.
  // Callback-clock sample used only by video/seek synchronization.
  float _lastSyncSongTime = -1.0f;
  // Audio-clock sample used by Unity Animator/Animation playback. Keeping these
  // clocks separate prevents the callback controller's ~0.5 s visual lag from
  // becoming a permanent prefab-animation phase offset.
  float _lastVisualSyncSongTime = -1.0f;
  // Do not let practice pre-roll wall-clock time advance synchronized prefabs.
  // Short duplicate callback timestamps are tolerated; a sustained stall freezes
  // Animator/Animation/ParticleSystem playback until the song clock moves again.
  int _syncClockStallFrames = 0;
  bool _syncClockHasAdvanced = false;
  float _lastAppliedSyncSpeed = std::numeric_limits<float>::quiet_NaN();
  int _songTimeCacheFrame = -1;
  int _lastUpdateErrorFrame = -1000;
  int _lastSyncHeartbeatFrame = -1000;
  int _lastQuestPerformanceFrame = -1000;
  std::uint64_t _midCommandBufferCacheHits = 0;
  std::uint64_t _midCommandBufferRebuilds = 0;
  std::uint64_t _imageBlitExecutions = 0;
  std::uint64_t _imageCommandBufferCreates = 0;
  std::uint64_t _noteRefreshEvents = 0;
  std::uint64_t _noteRefreshCandidates = 0;
  float _songTimeCache = 0.0f;
  bool _pauseMenuRequested = false;
  bool _applicationPaused = false;
  bool _applicationFocused = true;
  bool _pauseMenuActive = false;
  bool _pausedRenderSuspended = false;
  bool _isResetting = false;

  bool _inMultiplayerGameplay = false;
  bool _inMultiplayerGameplayCached = false;

  bool _reduceDebris = false;
  bool _reduceDebrisCached = false;
  bool _leftHanded = false;
  bool _leftHandedCached = false;
  // State required by the donor's PC-bundle loader, shader graft, translated-bundle guard and diagnostics.
  std::unordered_map<std::string, UnityEngine::Shader*> _gameShadersByName;
  bool _gameShaderIndexBuilt = false;
  bool _selfDisabledThisLevel = false;
  std::string _graphicsSummary;
  std::string _sourceBundleScanText;
  double _loadMsCacheAssets = 0.0;
  double _loadMsDecodeTextures = 0.0;
  double _loadMsRepairShaders = 0.0;
  double _loadMsTotal = 0.0;
  int _auditShadersSeen = 0;
  int _auditShadersRunnable = 0;
  int _auditShadersNoProgram = 0;
  int _auditShadersDeviceRejected = 0;
  std::vector<std::string> _auditRejectedNames;
  int _texturesDecoded = 0;
  int _texturesSkipped = 0;
  int _texturesUnreadable = 0;
  int _texturesBlank = 0;
  bool _fallbackShaderSearchFailed = false;
  double _worstFrameMs = 0.0;
  std::string _selectedBundlePath;
  std::string _bundleConversionSource;
  struct LaunchConversionProgress {
    std::mutex mutex;
    size_t node=0,nodes=0,done=0,total=0;
  };
  std::shared_ptr<LaunchConversionProgress> _launchConversionProgress;
  std::mutex _depthScanMutex;
  bool _nativeResolvedGrabCandidate=false;
  bool _authoredGlassCapture=false;
  std::set<std::string> _importGrabTextureNames;
  std::string _importGrabBundlePath;
  std::unordered_set<UnityEngine::Camera*> _importProbeCameraScopes;
  std::vector<UnityEngine::ReflectionProbe*> _slowProbes;
  // Rain Simulator only: never restart a time-sliced cube update in flight.
  std::unordered_map<UnityEngine::ReflectionProbe*, int> _rainProbeRenders;
  float _rainProbeWaitStarted = -1.0f;
  bool _foveationApplied = false, _foveationEyeTracked = false, _eyeTrackedBefore = false;
  int _foveationBefore = 0;
  bool _noteDrawDistanceActive = false;
  UnityEngine::Camera* _fovCamera = nullptr;
  int _fovAppliedPercent = 0;
  UnityEngine::Matrix4x4 _fovLeftProjection{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  int _bloomNextAttemptFrame=0;
  bool _bloomForced = false, _bloomTried = false, _bloomPreviousEnabled = false;
  bool _fluxBloomCompatibility = false, _fluxBloomRestorePending = false;
  std::string _r99FluxMode;
  bool _r99FullNativeRepair=false, _r99DepthNormalsSuppressed=false, _r105GroundMask=false;
  FluxR99Policy::XRStamp _r99BloomXR{}, _r99CompositorXR{};
  SafePtr<GlobalNamespace::MainEffectContainerSO> _bloomContainer;
  SafePtr<GlobalNamespace::MainEffectSO> _bloomPreviousEffect;
  SafePtr<GlobalNamespace::MainEffectSO> _fluxBloomAppliedEffect;
  int _fluxBloomVerifyFrame = 0;
  struct PlainMirror { GlobalNamespace::Mirror* mirror; UnityEngine::Renderer* renderer; UnityEngine::Material* material; bool rendererWasHidden; };
  std::vector<PlainMirror> _plainMirrors;
  float _lastMirrorSweep = -1.0f;

  std::unordered_map<std::string, bool> _depthScanResults;
  std::unordered_set<std::string> _depthScansRunning;
  std::string _depthSourcesFor, _depthDonorFor;
  std::vector<std::string> _depthSourceKeys;
  std::optional<bool> _depthDecision;
  std::unordered_map<std::string, UnityEngine::Shader*> _singleViewShaders;
  std::unordered_map<UnityEngine::Material*, UnityEngine::Material*> _singleViewBlitMaterials;
  std::string _blitCompanionLevel;
  std::vector<UnityEngine::Material*> _warmupQueue;
  size_t _warmupIndex = 0;
  std::string _warmupLevel;
  std::string _warmupBundle;
  float _warmupStarted = 0.0f;
  SafePtr<UnityEngine::AssetBundleCreateRequest> _blitCompanionCreate;
  SafePtr<UnityEngine::AssetBundleRequest> _blitCompanionAssets;
  UnityEngine::AssetBundle* _blitCompanionBundle = nullptr;
  std::string _blitCompanionLoadingLevel;
  std::string _blitCompanionLoadingPath;
  std::string _queuedCameraCompanionLevel, _queuedCameraCompanionPath;
  bool _queuedCameraCompanionPrefabs=false;
  std::unordered_set<std::string> _cameraCompanionConversions;
  std::string _cameraCompanionGateLevel;
  std::chrono::steady_clock::time_point _cameraCompanionDeadline;
  bool _blitCompanionWantsPrefabs = false;
  bool _blitCompanionLoadingWantsPrefabs = false;
  SafePtr<UnityEngine::AssetBundleRequest> _blitCompanionPrefabs;
  std::string _companionPcBundlePath;
  std::unordered_map<UnityEngine::Material*, std::pair<UnityEngine::Shader*, UnityEngine::Shader*>> _singleViewSwaps;
  unsigned _singleViewSwapDepth = 0;
  std::string _loadGuardPath;
  UnityEngine::Shader* _fallbackShader = nullptr;
  std::unordered_set<UnityEngine::Material*> _fallbackShadedMaterials;
  std::unordered_map<UnityEngine::Texture*, UnityEngine::Texture*> _decodedTextures;
  // Cross-platform HDR texture donor state. Records are built from serialized
  // bundle data off-thread; Unity Texture2D objects are created/applied only on
  // the main thread once the Android bundle assets are loaded.
  std::vector<BundleConvert::HdrTextureRecovery> _hdrTextureRecoveryData;
  std::unordered_map<std::string, UnityEngine::Texture*> _hdrTextureReplacementByKey;
  std::vector<UnityEngine::Texture*> _hdrTextureReplacementRoots;
  std::string _hdrTextureRecoveryBundle;
  std::string _hdrTextureScanPendingKey, _hdrTextureScanAttemptedKey, _hdrTextureScanPreparedKey;
  int _hdrTextureRecoveryGeneration = 0;





  std::set<std::string> _r121InstanceShaders;
  std::set<std::string> _r128ParticleShaders;


  std::unordered_set<UnityEngine::Material*> _texturesScannedMaterials;
  int _downloadGeneration = 0;
  float _downloadDeadline = -1.0f;
  std::string _pendingDownloadLevelPath;
  std::string _pendingDownloadPcFallback;
  std::string _pendingNativeRepairOriginal;
  std::unordered_map<std::string, UnityEngine::Shader*> _holdMyHandShaders;
  std::string _holdMyHandDonor;

};
}
