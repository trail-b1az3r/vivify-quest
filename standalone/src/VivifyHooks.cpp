#include "VivifySilentHook.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifySeparateEyePolicy.hpp"
#include "VivifyCameraBindings.hpp"
#include "VivifyMirrorProbe.hpp"
#include "GlobalNamespace/MirrorRendererSO.hpp"
#include <cstring>
#include "VivifyRuntimeInternal.hpp"
#include "VivifyComponents.hpp"
#include "VivifyMapSettings.hpp"
#include "GlobalNamespace/BeatmapCharacteristicSO.hpp"
#include "GlobalNamespace/UserInfo.hpp"
#include "GlobalNamespace/GameScenesManager.hpp"
#include "GlobalNamespace/SinglePlayerLevelSelectionFlowCoordinator.hpp"
#include "GlobalNamespace/BeatmapKey.hpp"
#include "GlobalNamespace/PlayerSpecificSettings.hpp"
#include "GlobalNamespace/GameplayModifiers.hpp"
#include "GlobalNamespace/SettingsApplicatorSO.hpp"
#include "GlobalNamespace/StandardLevelScenesTransitionSetupDataSO.hpp"
#include "GlobalNamespace/RecordingToolManager.hpp"
#include "GlobalNamespace/OverrideEnvironmentSettings.hpp"
#include "GlobalNamespace/ColorScheme.hpp"
#include "System/Nullable_1.hpp"
#include "GlobalNamespace/SceneType.hpp"
#include "BeatSaber/Settings/Settings.hpp"
#include "HMUI/ViewController.hpp"
#include "System/Action.hpp"
#include <memory>

using namespace Vivify;
using namespace std::string_view_literals;

namespace {
template<class F> void ImportVivifyPart(std::string_view, F&& f) { try { f(); } catch (...) {} }
thread_local SeparateEye::MirrorRenderStack mirrorRenders;
// Reflections the game's mirror drew (RenderMirror calls that went through).
thread_local int mirrorDraws = 0;
struct MirrorRenderScope {
  MirrorRenderScope(GlobalNamespace::MirrorRendererSO* source, GlobalNamespace::MirrorRendererSO* target) {
    mirrorRenders.Push(reinterpret_cast<uintptr_t>(source), reinterpret_cast<uintptr_t>(target));
  }
  ~MirrorRenderScope() { mirrorRenders.Pop(); }
};


bool VivifyOwnsSaberTrailLifecycle(GlobalNamespace::SaberTrail* trail) {
  auto& runtime = Runtime::Instance();
  return runtime.HasVisualSession() && !runtime.IsResetting() &&
         runtime.OwnsSaberTrail(trail);
}

bool VivifyOwnsSaberTrailRendererLifecycle(GlobalNamespace::SaberTrailRenderer* renderer) {
  auto& runtime = Runtime::Instance();
  return runtime.HasVisualSession() && !runtime.IsResetting() &&
         runtime.OwnsSaberTrailRenderer(renderer);
}

bool ShouldSkipBrokenVivifyVRCenterAdjust(GlobalNamespace::VRCenterAdjust* self,
                                          std::string_view method) {
  auto& runtime = Runtime::Instance();
  // VRCenterAdjust is also a normal Beat Saber component. Only isolate broken
  // copies instantiated from a Vivify bundle during an active Vivify map.
  if (runtime.GetCurrentBeatmapData() == nullptr || runtime.IsResetting()) {
    return false;
  }
  if (GetDisableVRCenterAdjust()) {
    (void)0;
    return true;
  }
  if (!IsManagedAlive(self)) return true;

  bool const missingSettingsManager = self->____settingsManager == nullptr;
  bool const missingSettingsApplicator =
      !IsManagedAlive(self->____settingsApplicator.unsafePtr());
  if (!missingSettingsManager && !missingSettingsApplicator) return false;

  // Update is called every frame, so keep the diagnostic bounded while still
  // recording enough evidence to identify an invalid exported component.
  static int warningCount = 0;
  if (warningCount < 4 && (method != "Update"sv || warningCount == 0)) {
    ++warningCount;
    (void)0;
  }
  return true;
}

MAKE_HOOK_MATCH(VRCenterAdjust_Start,
                &GlobalNamespace::VRCenterAdjust::Start,
                void,
                GlobalNamespace::VRCenterAdjust* self) {
  if (ShouldSkipBrokenVivifyVRCenterAdjust(self, "Start"sv)) return;
  VRCenterAdjust_Start(self);
}

MAKE_HOOK_MATCH(VRCenterAdjust_OnEnable,
                &GlobalNamespace::VRCenterAdjust::OnEnable,
                void,
                GlobalNamespace::VRCenterAdjust* self) {
  if (ShouldSkipBrokenVivifyVRCenterAdjust(self, "OnEnable"sv)) return;
  VRCenterAdjust_OnEnable(self);
}

MAKE_HOOK_MATCH(VRCenterAdjust_OnDisable,
                &GlobalNamespace::VRCenterAdjust::OnDisable,
                void,
                GlobalNamespace::VRCenterAdjust* self) {
  if (ShouldSkipBrokenVivifyVRCenterAdjust(self, "OnDisable"sv)) return;
  VRCenterAdjust_OnDisable(self);
}

MAKE_HOOK_MATCH(VRCenterAdjust_Update,
                &GlobalNamespace::VRCenterAdjust::Update,
                void,
                GlobalNamespace::VRCenterAdjust* self) {
  if (ShouldSkipBrokenVivifyVRCenterAdjust(self, "Update"sv)) return;
  VRCenterAdjust_Update(self);
}

MAKE_HOOK_MATCH(VRCenterAdjust_ResetRoom,
                &GlobalNamespace::VRCenterAdjust::ResetRoom,
                void,
                GlobalNamespace::VRCenterAdjust* self) {
  if (ShouldSkipBrokenVivifyVRCenterAdjust(self, "ResetRoom"sv)) return;
  VRCenterAdjust_ResetRoom(self);
}

MAKE_HOOK_MATCH(VRCenterAdjust_SetRoomTransformOffset,
                &GlobalNamespace::VRCenterAdjust::SetRoomTransformOffset,
                void,
                GlobalNamespace::VRCenterAdjust* self) {
  if (ShouldSkipBrokenVivifyVRCenterAdjust(self, "SetRoomTransformOffset"sv)) return;
  VRCenterAdjust_SetRoomTransformOffset(self);
}

MAKE_HOOK_MATCH(SaberModelController_Init, &GlobalNamespace::SaberModelController::Init, void, GlobalNamespace::SaberModelController* self, UnityEngine::Transform* parent, GlobalNamespace::Saber* saber, UnityEngine::Color trailTintColor) {
  SaberModelController_Init(self, parent, saber, trailTintColor);
  Runtime::Instance().TrackSaberModel(self, saber, parent);
}

MAKE_HOOK_MATCH(MaterialPropertyBlockController_ApplyChanges, &GlobalNamespace::MaterialPropertyBlockController::ApplyChanges, void, GlobalNamespace::MaterialPropertyBlockController* self) {
  MaterialPropertyBlockController_ApplyChanges(self);
  try { Runtime::Instance().RestorePersonalReflectionBlocks(self); } catch (...) {}
}

MAKE_HOOK_MATCH(GameNoteController_Init, &GlobalNamespace::GameNoteController::Init, void, GlobalNamespace::GameNoteController* self, GlobalNamespace::NoteData* noteData, ByRef<GlobalNamespace::NoteSpawnData> noteSpawnData, GlobalNamespace::NoteVisualModifierType noteVisualModifierType, float cutAngleTolerance, float uniformScale) {
  Runtime::Instance().PreparePersonalNoteReuse(self, noteData);
  GameNoteController_Init(self, noteData, noteSpawnData, noteVisualModifierType, cutAngleTolerance, uniformScale);
  Runtime::Instance().ApplyNotePrefabFor(self);
  Runtime::Instance().RestorePersonalNoteCuesAfterInit(self);
}

MAKE_HOOK_MATCH(BombNoteController_Init, &GlobalNamespace::BombNoteController::Init, void, GlobalNamespace::BombNoteController* self, GlobalNamespace::NoteData* noteData, ByRef<GlobalNamespace::NoteSpawnData> noteSpawnData) {
  Runtime::Instance().PreparePersonalNoteReuse(self, noteData);
  BombNoteController_Init(self, noteData, noteSpawnData);
  Runtime::Instance().ApplyNotePrefabFor(self);
  Runtime::Instance().RestorePersonalNoteCuesAfterInit(self);
}

MAKE_HOOK_MATCH(BurstSliderGameNoteController_Init, &GlobalNamespace::BurstSliderGameNoteController::Init, void, GlobalNamespace::BurstSliderGameNoteController* self, GlobalNamespace::NoteData* noteData, ByRef<GlobalNamespace::NoteSpawnData> noteSpawnData, GlobalNamespace::NoteVisualModifierType noteVisualModifierType, float uniformScale) {
  Runtime::Instance().PreparePersonalNoteReuse(self, noteData);
  BurstSliderGameNoteController_Init(self, noteData, noteSpawnData, noteVisualModifierType, uniformScale);
  Runtime::Instance().ApplyNotePrefabFor(self);
  Runtime::Instance().RestorePersonalNoteCuesAfterInit(self);
}

MAKE_HOOK_MATCH(NoteCutCoreEffectsSpawner_SpawnNoteCutEffect, &GlobalNamespace::NoteCutCoreEffectsSpawner::SpawnNoteCutEffect, void, GlobalNamespace::NoteCutCoreEffectsSpawner* self, ByRef<GlobalNamespace::NoteCutInfo> noteCutInfo, GlobalNamespace::NoteController* noteController, int32_t sparkleParticlesCount, int32_t explosionParticlesCount) {

  bool const customDebris = Runtime::Instance().HasVisualSession() &&
                            !Runtime::Instance().IsResetting() && !Runtime::Instance().IsReduceDebrisEnabled();
  if (customDebris) {
    Runtime::Instance().PushActiveDebrisPrefabs(Runtime::Instance().FindAssignedDebrisPrefabs(noteCutInfo->noteData), noteController);
  }
  NoteCutCoreEffectsSpawner_SpawnNoteCutEffect(self, noteCutInfo, noteController, sparkleParticlesCount, explosionParticlesCount);
  if (customDebris) {
    Runtime::Instance().PopActiveDebrisPrefabs();
  }
}

MAKE_HOOK_MATCH(NoteDebris_Init, &GlobalNamespace::NoteDebris::Init, void, GlobalNamespace::NoteDebris* self, GlobalNamespace::ColorType colorType, UnityEngine::Vector3 notePos, UnityEngine::Quaternion noteRot, UnityEngine::Vector3 noteMoveVec, UnityEngine::Vector3 noteScale, UnityEngine::Vector3 positionOffset, UnityEngine::Quaternion rotationOffset, UnityEngine::Vector3 cutPoint, UnityEngine::Vector3 cutNormal, UnityEngine::Vector3 force, UnityEngine::Vector3 torque, float lifeTime, UnityEngine::Vector3 cutoutOffset, bool forceOnlySimplePhysics) {
  NoteDebris_Init(self, colorType, notePos, noteRot, noteMoveVec, noteScale, positionOffset, rotationOffset, cutPoint, cutNormal, force, torque, lifeTime, cutoutOffset, forceOnlySimplePhysics);
  Runtime::Instance().RestoreDebrisVisuals(self);
  if (!Runtime::Instance().HasVisualSession() || Runtime::Instance().IsResetting()) return;
  Runtime::Instance().ReplaceDebrisVisuals(self, notePos, noteRot, noteScale, cutPoint, cutNormal);
}

// Port of desktop Vivify's SaberTrailRendererEnabler patch.  Beat Saber's
// stock enable/disable callbacks can deactivate the renderer independently of
// the followed custom trail. Never scope this to the whole Vivify beatmap: a
// custom-saber mod owns other SaberTrail instances in the same scene. Swallow
// callbacks only for Vivify's own followed trail objects/renderers.
MAKE_HOOK_MATCH(SaberTrailRenderer_OnEnable,
                &GlobalNamespace::SaberTrailRenderer::OnEnable,
                void,
                GlobalNamespace::SaberTrailRenderer* self) {
  if (!VivifyOwnsSaberTrailRendererLifecycle(self)) {
    SaberTrailRenderer_OnEnable(self);
  }
}

MAKE_HOOK_MATCH(SaberTrailRenderer_OnDisable,
                &GlobalNamespace::SaberTrailRenderer::OnDisable,
                void,
                GlobalNamespace::SaberTrailRenderer* self) {
  if (!VivifyOwnsSaberTrailRendererLifecycle(self)) {
    SaberTrailRenderer_OnDisable(self);
  }
}

MAKE_HOOK_MATCH(SaberTrail_OnDisable,
                &GlobalNamespace::SaberTrail::OnDisable,
                void,
                GlobalNamespace::SaberTrail* self) {
  if (!VivifyOwnsSaberTrailLifecycle(self)) {
    SaberTrail_OnDisable(self);
    return;
  }
  (void)0;
  auto* renderer = self->____trailRenderer.unsafePtr();
  if (IsManagedAlive(renderer)) {
    auto rendererObject = renderer->get_gameObject();
    if (IsManagedAlive(rendererObject.unsafePtr())) {
      rendererObject->SetActive(false);
    }
  }
}

MAKE_HOOK_MATCH(SaberTrail_OnEnable,
                &GlobalNamespace::SaberTrail::OnEnable,
                void,
                GlobalNamespace::SaberTrail* self) {
  if (!VivifyOwnsSaberTrailLifecycle(self)) {
    SaberTrail_OnEnable(self);
    return;
  }
  (void)0;
  auto* renderer = self->____trailRenderer.unsafePtr();
  if (self->____inited && IsManagedAlive(renderer) &&
      self->____trailElementCollection != nullptr) {
    self->ResetTrailData();
    renderer->UpdateMesh(self->____trailElementCollection, self->____color);
  }
  if (IsManagedAlive(renderer)) {
    auto rendererObject = renderer->get_gameObject();
    if (IsManagedAlive(rendererObject.unsafePtr())) {
      rendererObject->SetActive(true);
    }
  }
}

MAKE_HOOK_MATCH(MirrorRendererSO_RenderMirrorTexture, &GlobalNamespace::MirrorRendererSO::RenderMirrorTexture,
                UnityW<UnityEngine::Texture>, GlobalNamespace::MirrorRendererSO* self,
                UnityEngine::Vector3 position, UnityEngine::Vector3 normal) {
  if (!Runtime::Instance().UsingPcConversion()) return MirrorRendererSO_RenderMirrorTexture(self, position, normal);
  auto* target = self;
  CameraBindings bindings;
  ImportVivifyPart("MirrorRendererSO.RenderMirrorTexture", [&] {
    auto active = mirrorRenders.Resolve(reinterpret_cast<uintptr_t>(self));
    auto* candidate = active ? reinterpret_cast<GlobalNamespace::MirrorRendererSO*>(active) : SeparateEye::MirrorForCurrentCamera(self);
    if (candidate != self) bindings.Capture(UnityEngine::Camera::get_current().unsafePtr());
    target = candidate;
  });
  MirrorRenderScope const scope(self, target);
  int const drawsBefore = mirrorDraws;
  auto result = MirrorRendererSO_RenderMirrorTexture(target, position, normal);
  if (!bindings.Restore()) SeparateEye::RejectCameraBindings();
  // Freshly drawn (not the frame's cached copy) and measured as read upside
  // down by the mirror's shader: turn it over (0.15.54).
  ImportVivifyPart("MirrorRendererSO.RenderMirrorTexture", [&] {
    if (mirrorDraws == drawsBefore || Runtime::Instance().GetCurrentBeatmapData() == nullptr) return;
    auto* camera = UnityEngine::Camera::get_current().unsafePtr();
    bool const stereo = IsManagedAlive(camera) && camera->get_stereoEnabled();
    auto const* stereoRemedy = MirrorProbe::Stereo();
    auto const* monoRemedy = MirrorProbe::Mono();
    bool const flip = stereo ? (stereoRemedy && stereoRemedy->flipV) : (monoRemedy && monoRemedy->flipV);
    if (flip) MirrorProbe::FlipVertically(result.unsafePtr());
  });
  return result;
}
// The game's mirror draws its reflection once per eye, into the left and
// right halves of its stereo texture, from a head pose it works out itself
// (0.15.40). In Lifelike (its runway and water) and luminescent (the lake) the
// reflection is the game's floor mirror, and on the Quest it turned and slid
// with the head: the pose the mirror drew from was not the one the headset
// drew that eye with. Each half is now drawn from the eye's own view and
// projection, the ones the frame itself uses. Where the game's pose was
// already right this changes nothing; the first stereo draw of each level
// logs how far apart the two were.
namespace {
void const* mirrorPoseLevel = nullptr;
void const* mirrorLayoutLevel = nullptr;
}
MAKE_HOOK_MATCH(MirrorRendererSO_RenderMirror, &GlobalNamespace::MirrorRendererSO::RenderMirror,
                void, GlobalNamespace::MirrorRendererSO* self, UnityEngine::Vector3 camPosition,
                UnityEngine::Quaternion camRotation, UnityEngine::Matrix4x4 camProjectionMatrix,
                UnityEngine::Rect screenRect, UnityEngine::Vector3 planePosition, UnityEngine::Vector3 planeNormal) {
  bool skip = false;
  ImportVivifyPart("MirrorRendererSO.RenderMirror", [&] {
    auto& runtime = Runtime::Instance();
    bool const stockNoodle=runtime.StockNoodleMirrorSession();
    if (!stockNoodle && (!runtime.UsingPcConversion() || runtime.GetCurrentBeatmapData() == nullptr)) return;
    auto* camera = UnityEngine::Camera::get_current().unsafePtr();
    if (!IsManagedAlive(camera)) return;
    if (!camera->get_stereoEnabled()) {
      if(stockNoodle)return; // stock NE never uses Vivify's mono/layout probes
      // A one-eye camera (the Separate-Eye Renderer's eye cameras, map
      // cameras). The Quest game's mirror shader reads only one half of the
      // reflection texture even in its one-eye form (mirror test, 0.15.55
      // log), so a reflection drawn across the whole texture showed doubled
      // in width and out of place. It is drawn into that half (0.16.0).
      auto const* mono = MirrorProbe::Mono();
      if (!mono || mono->half < 0) return;
      float const width = screenRect.get_width() * 0.5f;
      screenRect = UnityEngine::Rect(screenRect.get_x() + mono->half * width, screenRect.get_y(), width,
                                     screenRect.get_height());
      return;
    }
    float const x = screenRect.get_x(), width = screenRect.get_width();
    bool half = false;
    int eye = 0;
    if (width > 0.0f && width <= 1.0f) {
      half = width < 0.75f;
      eye = x >= 0.25f ? 1 : 0;
    } else if (width > 1.0f && self->____stereoTextureWidth > 0) {
      half = width < self->____stereoTextureWidth * 0.75f;
      eye = x >= self->____stereoTextureWidth * 0.25f ? 1 : 0;
    }
    if (!half) return;
    struct Pose {
      UnityEngine::Vector3 position;
      UnityEngine::Quaternion rotation;
      UnityEngine::Matrix4x4 projection;
    };
    auto poseOf = [&](int which) {
      auto const stereoEye = UnityEngine::Camera_StereoscopicEye(which);
      auto inverse = UnityEngine::Matrix4x4::Inverse(camera->GetStereoViewMatrix(stereoEye));
      auto const position4 = inverse.GetColumn(3);
      auto const back = inverse.GetColumn(2);
      auto const up = inverse.GetColumn(1);
      return Pose{UnityEngine::Vector3(position4.x, position4.y, position4.z),
                  UnityEngine::Quaternion::LookRotation(UnityEngine::Vector3(-back.x, -back.y, -back.z),
                                                        UnityEngine::Vector3(up.x, up.y, up.z)),
                  camera->GetStereoProjectionMatrix(stereoEye)};
    };
    // How the mirror's shader reads the reflection on this headset, measured
    // once by drawing it over a test texture (0.15.54, VivifyMirrorProbe).
    // The game's layout (each eye its own half) is kept where it is right.
    auto const* remedy = stockNoodle ? nullptr : MirrorProbe::Stereo();
    auto const mode = remedy ? remedy->mode : MirrorLayout::StereoMode::AsGame;
    Pose pose = poseOf(mode == MirrorLayout::StereoMode::Swapped ? 1 - eye : eye);
    if (mode == MirrorLayout::StereoMode::FullWidth) {
      // Both eyes read the whole texture: one reflection from between the
      // eyes fills it, drawn with the left eye's call; the right eye's goes.
      if (eye == 1) {
        skip = true;
        return;
      }
      Pose const other = poseOf(1);
      pose.position = UnityEngine::Vector3((pose.position.x + other.position.x) * 0.5f,
                                           (pose.position.y + other.position.y) * 0.5f,
                                           (pose.position.z + other.position.z) * 0.5f);
      static_assert(sizeof(UnityEngine::Matrix4x4) == sizeof(float) * 16);
      float a[16], b[16];
      std::memcpy(a, &pose.projection, sizeof(a));
      std::memcpy(b, &other.projection, sizeof(b));
      for (int i = 0; i < 16; i++) a[i] = (a[i] + b[i]) * 0.5f;
      std::memcpy(&pose.projection, a, sizeof(a));
      screenRect = UnityEngine::Rect(0.0f, screenRect.get_y(), width * 2.0f, screenRect.get_height());
    } else if (mode == MirrorLayout::StereoMode::OverUnder) {
      float const height = screenRect.get_height() * 0.5f;
      screenRect = UnityEngine::Rect(0.0f, screenRect.get_y() + remedy->row[eye] * height, width * 2.0f, height);
    }
    auto const& position = pose.position;
    auto const& rotation = pose.rotation;
    void const* level = runtime.GetCurrentBeatmapData();
    if (remedy && level != mirrorLayoutLevel && eye == 0) {
      mirrorLayoutLevel = level;
      (void)0;
    }
    if (level != mirrorPoseLevel && eye == 1) {
      mirrorPoseLevel = level;
      float const dx = camPosition.x - position.x, dy = camPosition.y - position.y, dz = camPosition.z - position.z;
      (void)0;
    }
    camPosition = position;
    camRotation = rotation;
    camProjectionMatrix = pose.projection;
  });
  if (skip) return;
  mirrorDraws++;
  if (Runtime::Instance().UsingPcConversion()) MirrorProbe::NoteMirrorDrawn();
  MirrorRendererSO_RenderMirror(self, camPosition, camRotation, camProjectionMatrix, screenRect, planePosition,
                                planeNormal);
}
MAKE_HOOK_MATCH(MirrorRendererSO_PrepareForNextFrame, &GlobalNamespace::MirrorRendererSO::PrepareForNextFrame,
                void, GlobalNamespace::MirrorRendererSO* self) {
  MirrorRendererSO_PrepareForNextFrame(self);
  ImportVivifyPart("MirrorRendererSO.PrepareForNextFrame", [&] {
    for (auto* copy : SeparateEye::MirrorCopies(self)) MirrorRendererSO_PrepareForNextFrame(copy);
  });
}
MAKE_HOOK_MATCH(MirrorRendererSO_OnDisable, &GlobalNamespace::MirrorRendererSO::OnDisable,
                void, GlobalNamespace::MirrorRendererSO* self) {
  ImportVivifyPart("MirrorRendererSO.OnDisable", [&] { SeparateEye::ForgetMirrorCopies(self); });
  MirrorRendererSO_OnDisable(self);
}
MAKE_HOOK_MATCH(MirrorRendererSO_CreateOrUpdateMirrorCamera, &GlobalNamespace::MirrorRendererSO::CreateOrUpdateMirrorCamera,
                void, GlobalNamespace::MirrorRendererSO* self, UnityEngine::Camera* camera, UnityEngine::RenderTexture* texture) {
  MirrorRendererSO_CreateOrUpdateMirrorCamera(self, camera, texture);
  ImportVivifyPart("MirrorRendererSO.CreateOrUpdateMirrorCamera", [&] {
    if (SeparateEye::IsPrivateMirror(self)) Runtime::Instance().ConfigureMirrorCamera(self->____mirrorCamera.unsafePtr());
  });
}

MAKE_HOOK_MATCH(PauseController_Pause, &GlobalNamespace::PauseController::Pause, void, GlobalNamespace::PauseController* self) {
  Runtime::Instance().SetPauseMenuActive(true);
  PauseController_Pause(self);
}

MAKE_HOOK_MATCH(PauseMenuManager_ShowMenu, &GlobalNamespace::PauseMenuManager::ShowMenu, void, GlobalNamespace::PauseMenuManager* self) {
  Runtime::Instance().SetPauseMenuActive(true);
  PauseMenuManager_ShowMenu(self);
}

MAKE_HOOK_MATCH(PauseMenuManager_MenuButtonPressed, &GlobalNamespace::PauseMenuManager::MenuButtonPressed, void, GlobalNamespace::PauseMenuManager* self) {
  Runtime::Instance().SetPauseMenuActive(true);
  PauseMenuManager_MenuButtonPressed(self);
}

MAKE_HOOK_MATCH(PauseMenuManager_RestartButtonPressed, &GlobalNamespace::PauseMenuManager::RestartButtonPressed, void, GlobalNamespace::PauseMenuManager* self) {
  Runtime::Instance().HandleGameplayRestart();
  PauseMenuManager_RestartButtonPressed(self);
}

MAKE_HOOK_MATCH(ImageEffectController_OnRenderImage,
                &GlobalNamespace::ImageEffectController::OnRenderImage,
                void,
                GlobalNamespace::ImageEffectController* self,
                UnityEngine::RenderTexture* src,
                UnityEngine::RenderTexture* dest) {
  auto& runtime=Runtime::Instance();
  if (runtime.ShouldBypassFluxBloom(self)) {
    // Do not call the original game callback in the cheap compatibility mode.
    (void)0;
    if (src!=dest && !runtime.CopyStereoRenderTexture(src, dest)) UnityEngine::Graphics::Blit(src, dest);
    return;
  }
  if (runtime.ShouldSuppressOriginalImageEffect(self)) {
    // CameraApplier already rendered MainEffectSO at the Vivify boundary.
    // Preserve the cheap bypass, but do not use a plain Blit for a compatible
    // stereo array: it can leave an eye slice stale on Quest Multiview.
    (void)0;
    if (!runtime.CopyStereoRenderTexture(src, dest)) {
      (void)0;
      UnityEngine::Graphics::Blit(src, dest);
    }
    return;
  }
  ImageEffectController_OnRenderImage(self, src, dest);
}

MAKE_HOOK_MATCH(
    GameScenesManager_ScenesTransitionCoroutine,
    &GlobalNamespace::GameScenesManager::ScenesTransitionCoroutine,
    System::Collections::IEnumerator*,
    GlobalNamespace::GameScenesManager* self,
    GlobalNamespace::ScenesTransitionSetupDataSO* newScenesTransitionSetupData,
    System::Collections::Generic::List_1<StringW>* scenesToPresent,
    GlobalNamespace::GameScenesManager_ScenePresentType presentType,
    System::Collections::Generic::List_1<StringW>* scenesToDismiss,
    GlobalNamespace::GameScenesManager_SceneDismissType dismissType,
    float_t minDuration,
    bool canTriggerGarbageCollector,
    System::Action* afterMinDurationCallback,
    System::Action_1<Zenject::DiContainer*>* extraBindingsCallback,
    System::Action_1<Zenject::DiContainer*>* finishCallback) {
  if (scenesToDismiss != nullptr && scenesToDismiss->get_Count() > 0) {
    Runtime::Instance().HandleScenesWillDismiss();
  }
  return GameScenesManager_ScenesTransitionCoroutine(
      self, newScenesTransitionSetupData, scenesToPresent, presentType,
      scenesToDismiss, dismissType, minDuration, canTriggerGarbageCollector,
      afterMinDurationCallback, extraBindingsCallback, finishCallback);
}

MAKE_HOOK_MATCH(PauseController_HandlePauseMenuManagerDidPressMenuButton, &GlobalNamespace::PauseController::HandlePauseMenuManagerDidPressMenuButton, void, GlobalNamespace::PauseController* self) {
  Runtime::Instance().SetPauseMenuActive(true);
  PauseController_HandlePauseMenuManagerDidPressMenuButton(self);
}

MAKE_HOOK_MATCH(PauseController_HandlePauseMenuManagerDidFinishResumeAnimation, &GlobalNamespace::PauseController::HandlePauseMenuManagerDidFinishResumeAnimation, void, GlobalNamespace::PauseController* self) {
  PauseController_HandlePauseMenuManagerDidFinishResumeAnimation(self);
  Runtime::Instance().SetPauseMenuActive(false);
}

MAKE_HOOK_MATCH(GamePause_Resume, &GlobalNamespace::GamePause::Resume, void, GlobalNamespace::GamePause* self) {
  GamePause_Resume(self);
  Runtime::Instance().SetPauseMenuActive(false);
}

}

MAKE_HOOK_MATCH(VivifySettings_ApplyGraphicSettings,&GlobalNamespace::SettingsApplicatorSO::ApplyGraphicSettings,void,
    GlobalNamespace::SettingsApplicatorSO* self,ByRef<BeatSaber::Settings::Settings> settings,GlobalNamespace::SceneType sceneType){
  auto effective=*settings;
  if((sceneType.value__==2||sceneType.value__==1)&&MapSettings::OverrideQuality(effective,sceneType.value__==2)){
    VivifySettings_ApplyGraphicSettings(self,byref(effective),sceneType);
    MapSettings::MarkGraphicsApplied(self,sceneType.value__==2);return;
  }
  VivifySettings_ApplyGraphicSettings(self,settings,sceneType);
}
namespace {
using namespace GlobalNamespace;
using R146Recording=System::Nullable_1<RecordingToolManager_SetupData>;
using R146Init=void(StandardLevelScenesTransitionSetupDataSO::*)(StringW,ByRef<BeatmapKey>,BeatmapLevel*,OverrideEnvironmentSettings*,
    ColorScheme*,bool,ColorScheme*,GameplayModifiers*,PlayerSpecificSettings*,PracticeSettings*,EnvironmentsListModel*,AudioClipAsyncLoader*,
    BeatmapDataLoader*,SettingsManager*,StringW,BeatmapLevelsModel*,BeatmapLevelsEntitlementModel*,bool,bool,R146Recording);
using R146InitLoaded=void(StandardLevelScenesTransitionSetupDataSO::*)(StringW,IBeatmapLevelData*,ByRef<BeatmapKey>,BeatmapLevel*,OverrideEnvironmentSettings*,
    ColorScheme*,bool,ColorScheme*,GameplayModifiers*,PlayerSpecificSettings*,PracticeSettings*,EnvironmentsListModel*,AudioClipAsyncLoader*,
    SettingsManager*,BeatmapDataLoader*,BeatmapLevelsEntitlementModel*,StringW,bool,bool,R146Recording);
MAKE_HOOK_MATCH(VivifySettings_Init,static_cast<R146Init>(&StandardLevelScenesTransitionSetupDataSO::Init),void,StandardLevelScenesTransitionSetupDataSO* self,StringW mode,ByRef<BeatmapKey> key,
    BeatmapLevel* level,OverrideEnvironmentSettings* env,ColorScheme* colors,bool lightshow,ColorScheme* authored,GameplayModifiers* mods,
    PlayerSpecificSettings* player,PracticeSettings* practice,EnvironmentsListModel* environments,AudioClipAsyncLoader* audio,BeatmapDataLoader* loader,
    SettingsManager* manager,StringW back,BeatmapLevelsModel* levels,BeatmapLevelsEntitlementModel* entitlements,bool testSounds,bool paused,R146Recording recording){
  MapSettings::OverrideLaunchParameters(*key,player,mods,env,colors);
  VivifySettings_Init(self,mode,key,level,env,colors,lightshow,authored,mods,player,practice,environments,audio,loader,manager,back,levels,entitlements,testSounds,paused,recording);
}
MAKE_HOOK_MATCH(VivifySettings_InitLoaded,static_cast<R146InitLoaded>(&StandardLevelScenesTransitionSetupDataSO::Init),void,StandardLevelScenesTransitionSetupDataSO* self,StringW mode,IBeatmapLevelData* data,ByRef<BeatmapKey> key,
    BeatmapLevel* level,OverrideEnvironmentSettings* env,ColorScheme* colors,bool lightshow,ColorScheme* authored,GameplayModifiers* mods,
    PlayerSpecificSettings* player,PracticeSettings* practice,EnvironmentsListModel* environments,AudioClipAsyncLoader* audio,SettingsManager* manager,
    BeatmapDataLoader* loader,BeatmapLevelsEntitlementModel* entitlements,StringW back,bool testSounds,bool paused,R146Recording recording){
  MapSettings::OverrideLaunchParameters(*key,player,mods,env,colors);
  VivifySettings_InitLoaded(self,mode,data,key,level,env,colors,lightshow,authored,mods,player,practice,environments,audio,manager,loader,entitlements,back,testSounds,paused,recording);
}
}
MAKE_HOOK_MATCH(VivifySettings_GetPlayer,&GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator::get_playerSettings,
    GlobalNamespace::PlayerSpecificSettings*,GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator* self){
  if(auto* value=MapSettings::LaunchPlayer())return value;
  return VivifySettings_GetPlayer(self);
}
MAKE_HOOK_MATCH(VivifySettings_GetModifiers,&GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator::get_gameplayModifiers,
    GlobalNamespace::GameplayModifiers*,GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator* self){
  if(auto* value=MapSettings::LaunchModifiers())return value;
  return VivifySettings_GetModifiers(self);
}
MAKE_HOOK_MATCH(VivifySettings_Back,&GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator::BackButtonWasPressed,void,
    GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator* self,HMUI::ViewController* top){
  if(MapSettings::HandleBack(self,top))return;
  VivifySettings_Back(self,top);
}
MAKE_HOOK_MATCH(SinglePlayerLevelSelectionFlowCoordinator_StartLevel,
    &GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator::StartLevel, void,
    GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator* self, System::Action* beforeSceneSwitchCallback, bool practice) {
  auto& runtime=Runtime::Instance();
  if(self && !runtime.SelectedLevelPath().empty()) {
    if(runtime.HasQueuedPlay() || MapSettings::HasPrompt())return;
    auto key=self->get_selectedBeatmapKey();
    struct Pending {
      SafePtrUnity<GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator> flow;
      SafePtr<System::Action> before;
      std::string level,characteristic;
      std::shared_ptr<MapSettings::Plan> settings;
      int difficulty=0;
      bool practice=false;
      bool practiceView=false;
    };
    auto pending=std::make_shared<Pending>();
    pending->flow=self;
    if(beforeSceneSwitchCallback)pending->before=beforeSceneSwitchCallback;
    pending->level=std::string(key.levelId);
    pending->difficulty=key.difficulty.value__;
    if(key.beatmapCharacteristic)pending->characteristic=std::string(key.beatmapCharacteristic->get_serializedName());
    pending->practice=practice; pending->practiceView=self->get_isInPracticeView();
    auto valid=[pending]() {
      if(!pending->flow || !pending->flow->get_isActivated() || pending->flow->get_isInTransition())return false;
      if(pending->practiceView && !pending->flow->get_isInPracticeView())return false;
      auto current=pending->flow->get_selectedBeatmapKey();
      return std::string(current.levelId)==pending->level && current.difficulty.value__==pending->difficulty &&
        current.beatmapCharacteristic && std::string(current.beatmapCharacteristic->get_serializedName())==pending->characteristic;
    };
    auto resume=[pending]() {
      MapSettings::Launch(pending->settings,[pending](){
        SinglePlayerLevelSelectionFlowCoordinator_StartLevel(pending->flow.ptr(),pending->before ? pending->before.ptr():nullptr,pending->practice);
      });
    };
    auto plan=MapSettings::Read(self,runtime.SelectedLevelPath(),pending->characteristic,pending->difficulty,runtime.SelectedMapHasVivify());
    if(MapSettings::Show(self,plan,[pending,plan,valid,resume](bool accepted){
      if(!valid())return false;
      pending->settings=accepted?plan:nullptr; // both choices use exactly the same preparation queue
      return Runtime::Instance().QueueSelectedPlay(pending->level,valid,resume);
    }))return;
    if(runtime.SelectedMapHasVivify() && runtime.QueueSelectedPlay(pending->level,valid,resume))return;
  }
  SinglePlayerLevelSelectionFlowCoordinator_StartLevel(self,beforeSceneSwitchCallback,practice);
}

namespace Vivify {

void LateLoad() {
  if (!Runtime::Instance().LateLoad()) {
    (void)0;
    return;
  }
  INSTALL_HOOK(kVivifySilentHook, VivifySettings_ApplyGraphicSettings);
  INSTALL_HOOK(kVivifySilentHook, VivifySettings_Init);
  INSTALL_HOOK(kVivifySilentHook, VivifySettings_InitLoaded);
  INSTALL_HOOK(kVivifySilentHook, VivifySettings_GetPlayer);
  INSTALL_HOOK(kVivifySilentHook, VivifySettings_GetModifiers);
  INSTALL_HOOK(kVivifySilentHook, VivifySettings_Back);
  INSTALL_HOOK(kVivifySilentHook, SinglePlayerLevelSelectionFlowCoordinator_StartLevel);
  INSTALL_HOOK(kVivifySilentHook, SaberModelController_Init);
  INSTALL_HOOK(kVivifySilentHook, GameNoteController_Init);
  INSTALL_HOOK(kVivifySilentHook, MaterialPropertyBlockController_ApplyChanges);
  INSTALL_HOOK(kVivifySilentHook, BombNoteController_Init);
  INSTALL_HOOK(kVivifySilentHook, BurstSliderGameNoteController_Init);
  INSTALL_HOOK(kVivifySilentHook, NoteCutCoreEffectsSpawner_SpawnNoteCutEffect);
  INSTALL_HOOK(kVivifySilentHook, NoteDebris_Init);
  INSTALL_HOOK(kVivifySilentHook, SaberTrailRenderer_OnEnable);
  INSTALL_HOOK(kVivifySilentHook, SaberTrailRenderer_OnDisable);
  INSTALL_HOOK(kVivifySilentHook, SaberTrail_OnDisable);
  INSTALL_HOOK(kVivifySilentHook, SaberTrail_OnEnable);
  INSTALL_HOOK(kVivifySilentHook, VRCenterAdjust_Start);
  INSTALL_HOOK(kVivifySilentHook, VRCenterAdjust_OnEnable);
  INSTALL_HOOK(kVivifySilentHook, VRCenterAdjust_OnDisable);
  INSTALL_HOOK(kVivifySilentHook, VRCenterAdjust_Update);
  INSTALL_HOOK(kVivifySilentHook, VRCenterAdjust_ResetRoom);
  INSTALL_HOOK(kVivifySilentHook, VRCenterAdjust_SetRoomTransformOffset);
  INSTALL_HOOK(kVivifySilentHook, MirrorRendererSO_RenderMirrorTexture);
  INSTALL_HOOK(kVivifySilentHook, MirrorRendererSO_PrepareForNextFrame);
  INSTALL_HOOK(kVivifySilentHook, MirrorRendererSO_RenderMirror);
  INSTALL_HOOK(kVivifySilentHook, MirrorRendererSO_OnDisable);
  INSTALL_HOOK(kVivifySilentHook, MirrorRendererSO_CreateOrUpdateMirrorCamera);
  INSTALL_HOOK(kVivifySilentHook, PauseController_Pause);
  INSTALL_HOOK(kVivifySilentHook, PauseMenuManager_ShowMenu);
  INSTALL_HOOK(kVivifySilentHook, PauseMenuManager_MenuButtonPressed);
  INSTALL_HOOK(kVivifySilentHook, PauseMenuManager_RestartButtonPressed);
  INSTALL_HOOK(kVivifySilentHook, ImageEffectController_OnRenderImage);
  INSTALL_HOOK(kVivifySilentHook, GameScenesManager_ScenesTransitionCoroutine);
  INSTALL_HOOK(kVivifySilentHook, PauseController_HandlePauseMenuManagerDidPressMenuButton);
  INSTALL_HOOK(kVivifySilentHook, PauseController_HandlePauseMenuManagerDidFinishResumeAnimation);
  INSTALL_HOOK(kVivifySilentHook, GamePause_Resume);
}

void RefreshMultipassRendering() {
  Runtime::Instance().RefreshMultipassRendering();
}

void RefreshIsolationSettings() {
  Runtime::Instance().RefreshIsolationSettings();
}

}
