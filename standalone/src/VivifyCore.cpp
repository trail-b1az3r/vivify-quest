#include "VivifySeparateEye.hpp"
#include "VivifyRuntimeInternal.hpp"
#include "VivifyComponents.hpp"
#include "VivifyAudioLink.hpp"
#include "GlobalNamespace/MultiplayerController.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include "VivifyFinalEffects.hpp"
#include "VivifyBundleConvert.hpp"
#include "VivifyStockVideo.hpp"
#include "VivifyMapSettings.hpp"
#include <ctime>
#include <chrono>
#include <array>
#include "UnityEngine/ParticleSystem.hpp"
#include "UnityEngine/ParticleSystemRenderer.hpp"
#include "VivifyParticleApi.hpp"
#include "GlobalNamespace/PlayerDataModel.hpp"
#include "GlobalNamespace/PlayerData.hpp"
#include "GlobalNamespace/PlayerSpecificSettings.hpp"
#include "UnityEngine/SceneManagement/Scene.hpp"
#include "UnityEngine/SceneManagement/SceneManager.hpp"

namespace Vivify {

namespace {
bool IsMainMenuSceneActive() {
  auto scene = UnityEngine::SceneManagement::SceneManager::GetActiveScene();
  return scene.get_name() == "MainMenu";
}

UnityEngine::AnimationState* DefaultLegacyAnimationState(
    UnityEngine::Animation* animation) {
  if (!IsManagedAlive(animation)) return nullptr;
  auto clip = animation->get_clip();
  auto* clipPtr = clip.unsafePtr();
  if (!IsManagedAlive(clipPtr)) return nullptr;
  return animation->get_Item(clipPtr->get_name());
}

void SetLegacyAnimationSpeed(UnityEngine::Animation* animation, float speed) {
  auto* state = DefaultLegacyAnimationState(animation);
  if (state != nullptr && UnityEngine::TrackedReference::op_Implicit_bool(state)) {
    state->set_speed(speed);
  }
}

void ReleaseSyncedVideos(SyncedObject& synced, bool touchScene) {
  for (auto& video : synced.videoPlayers) StockVideo::Dispose(video, touchScene);
  synced.videoPlayers.clear();
}

void SetParticleClockSuppressed(SyncedParticleSystem& syncedParticle,
                                bool suppress) {
  auto* particleSystem = syncedParticle.particleSystem;
  if (!IsManagedAlive(particleSystem)) return;

  auto main = particleSystem->get_main();
  if (syncedParticle.borrowedContinuousSaber) {
    if (suppress) main.set_simulationSpeed(0.0f);
    // The stable-rate tick restores authored speed times the playback rate.
    syncedParticle.clockSuppressed=suppress;
    return;
  }
  if (suppress) {
    if (!syncedParticle.clockSuppressed) {
      // Capture at the transition to a stopped song clock. Animator clips are
      // allowed to key this property every frame, so the current value—not the
      // prefab's original serialized value—is the one that must be restored.
      float const authoredSpeed = main.get_simulationSpeed();
      if (std::isfinite(authoredSpeed)) {
        syncedParticle.authoredSimulationSpeed = authoredSpeed;
      }
      syncedParticle.clockSuppressed = true;
    }
    main.set_simulationSpeed(0.0f);
    return;
  }

  if (syncedParticle.clockSuppressed) {
    main.set_simulationSpeed(syncedParticle.authoredSimulationSpeed);
    syncedParticle.clockSuppressed = false;
  }
}
}

Runtime& Runtime::Instance() {
  static Runtime runtime;
  return runtime;
}

bool Runtime::IsAlive(UnityEngine::Object* object) const {
  return IsManagedAlive(object);
}

bool Runtime::LateLoad() {
  // Vivify calls directly into CustomJSONData and Tracks. Scotland2 can report a
  // dependency as present at the ELF level while its mod init/late_load failed.
  // Continuing in that state turns an install/load-order problem into a native
  // crash during startup or the first gameplay callback. Fail closed instead.
  auto cjdModInfo = CustomJSONData::modInfo.to_c();
  auto tracksModInfo = CModInfo{.id = "Tracks"};
  auto const cjdResult = modloader_require_mod(&cjdModInfo, CMatchType::MatchType_IdOnly);
  auto const tracksResult = modloader_require_mod(&tracksModInfo, CMatchType::MatchType_IdOnly);
  if (cjdResult != CLoadResultEnum::MatchType_Loaded ||
      tracksResult != CLoadResultEnum::MatchType_Loaded) {
    (void)0;
    return false;
  }

  (void)0;
  EnsureBehaviour();
  InstallImportCameraCallbacks();
  if (!SongCore::API::Capabilities::IsCapabilityRegistered(kCapability)) {
    SongCore::API::Capabilities::RegisterCapability(kCapability);
  }
  if (GetAudioLinkEnabled() && !SongCore::API::Capabilities::IsCapabilityRegistered("AudioLink")) {
    SongCore::API::Capabilities::RegisterCapability("AudioLink");
  }

  CustomJSONData::CustomEventCallbacks::AddCustomEventCallback(&Runtime::OnCustomEventStatic);
  SongCore::API::LevelSelect::GetLevelWasSelectedEvent() += [](SongCore::API::LevelSelect::LevelWasSelectedEventArgs const& event) {
    try {
      Runtime::Instance().HandleLevelSelected(event);
    } catch (std::exception const& ex) {
      try { (void)0; } catch (...) {}
    } catch (...) {
      try { (void)0; } catch (...) {}
    }
  };
  return true;
}

void Runtime::EnsureBehaviour() {
  if (_behaviour != nullptr) {
    return;
  }
  auto* gameObject = UnityEngine::GameObject::New_ctor(u"VivifyRuntime");
  UnityEngine::Object::DontDestroyOnLoad(gameObject);
  _behaviour = gameObject->AddComponent<RuntimeBehaviour*>();
  RefreshCameraComponents(false);
}

bool Runtime::IsMultiplayerModLoaded() const {
  CModInfo info{"MultiplayerCore", nullptr, 0};
  auto res = modloader_get_mod(&info, MatchType_IdOnly);
  return res.handle != nullptr;
}

// True only while an actual multiplayer game is running.
//
// The rbatteries1-design/Lars27110 base gated the "Disable Vivify Visuals In
// Multiplayer" setting on IsMultiplayerModLoaded(), i.e. on whether the
// MultiplayerCore *mod is installed*, not on whether the player is actually in
// a multiplayer lobby. Since that setting defaults to on and MultiplayerCore is
// installed on most Quest setups, the old check disabled custom sabers (and
// custom debris) in solo play for basically everyone -- notes still worked,
// because ReplaceNoteVisuals never consulted this. That's the "custom sabers
// don't work" bug.
//
// MultiplayerController only exists in the multiplayer gameplay scene, in both
// vanilla and MultiplayerCore-modded lobbies, so its presence is the actual
// signal. The lookup is cached for the lifetime of a beatmap (ResetRuntime
// clears it) so this stays off the per-note/per-frame path.
bool Runtime::IsInMultiplayerGameplay() {
  if (!_inMultiplayerGameplayCached) {
    _inMultiplayerGameplayCached = true;
    auto* controller = UnityEngine::Object::FindObjectOfType<GlobalNamespace::MultiplayerController*>();
    _inMultiplayerGameplay = IsManagedAlive(controller);
    (void)0;
  }
  return _inMultiplayerGameplay;
}

bool Runtime::ShouldDisableVisualsForMultiplayer() {
  return GetDisableVisualsInMultiplayer() && IsInMultiplayerGameplay();
}


void Runtime::OnBehaviourDestroyed(RuntimeBehaviour* behaviour) {
  if (_behaviour == behaviour) _behaviour = nullptr;
}

void Runtime::OnCustomEventStatic(GlobalNamespace::BeatmapCallbacksController* callbackController,
                                  CustomJSONData::CustomEventData* customEventData) {
  // Never unwind C++ exceptions through CustomJSONData/IL2CPP callback frames.
  // Event dispatch itself is isolated, but first-event beatmap preparation also
  // performs bundle/prefab/camera work and previously sat outside that guard.
  try {
    Runtime::Instance().HandleCustomEvent(callbackController, customEventData);
  } catch (std::exception const& ex) {
    try { (void)0; } catch (...) {}
  } catch (...) {
    try { (void)0; } catch (...) {}
  }
}

bool Runtime::EnsurePersonalModelSession(){
  if(_personalModelSession)return !_isResetting;
  if(kLiteBuild||_currentBeatmapData!=nullptr||_selectedMapHasVivifyRequirement||_isResetting||_personalAssignments.empty()||_personalRequested!=EffectivePersonalModelSelections()||IsMainMenuSceneActive())return false;
  auto* audio=UnityEngine::Object::FindObjectOfType<GlobalNamespace::AudioTimeSyncController*>();
  if(!IsAlive(audio)||ShouldDisableVisualsForMultiplayer()||IsInMultiplayerGameplay())return false;
  _audioTimeSyncController=audio;_personalModelSession=true;_pauseMenuActive=_pauseMenuRequested||_applicationPaused||!_applicationFocused;
  SetSongPlaying(true);int frame=static_cast<int>(UnityEngine::Time::get_frameCount());
  _deferredSaberVisualsUntilFrame=frame+8;_saberVisualRetryUntilFrame=frame+300;
  (void)0;return true;
}

void Runtime::Update() {
  try {
    // AudioLink is a global shader service and must tick in the menu as well
    // as during gameplay. It does not participate in Vivify video or animation
    // synchronization.
    // A render callback only retires the generation. Native teardown runs here,
    // after Unity has returned from that callback.
    if(MapSettings::HasPreparation())MapSettings::TickPreparation(IsMainMenuSceneActive());
    if (_pendingResetMode.has_value()) { FinishPendingReset(); return; }
    if (_isResetting) return;
    {AudioLink::Tick();}

    // Donor runtime services are advanced independently. In particular these
    // must continue in the menu so bundle downloads, companion shaders and
    // pre-play shader compilation do not stall while a map is selected.
    auto runBackgroundStep = [this](char const* name, auto&& step) {
      try { step(); }
      catch (std::exception const& ex) { (void)0; }
      catch (...) { (void)0; }
    };
    runBackgroundStep("CheckDownloadTimeout", [this]() { CheckDownloadTimeout(); });
    runBackgroundStep("PollBlitCompanion", [this]() { PollBlitCompanion(); });
    runBackgroundStep("PollBlitCompanionPrefabs", [this]() { PollBlitCompanionPrefabs(); });
    runBackgroundStep("PollMainPreload", [this]() { PollMainPreload(); });
    runBackgroundStep("PollShaderWarmup", [this]() { PollShaderWarmup(); });
    runBackgroundStep("SeparateEye", []() { SeparateEye::Poll(); });

    bool const inMenu=IsMainMenuSceneActive();
    if(inMenu||!_selectedMapHasNoodleRequirement||_selectedMapHasVivifyRequirement)_stockNoodleMirrorSession=false;
    else if(!_stockNoodleMirrorSession)_stockNoodleMirrorSession=IsAlive(UnityEngine::Object::FindObjectOfType<GlobalNamespace::AudioTimeSyncController*>());
    MapSettings::Tick(inMenu);
    TickPersonalModelMenu(inMenu);
    if(inMenu&&_personalModelSession){ResetRuntime(ResetMode::LateSceneTransition);return;}
    if(!inMenu && _queuedPlayResume)CancelQueuedPlay();
    if(inMenu){if(_bloomForced||_bloomTried)RestoreForcedBloom();runBackgroundStep("QueuedPlay",[this](){PollQueuedPlay();});}
    else if(_currentBeatmapData==nullptr){
      if(EnsurePersonalModelSession()){
        runBackgroundStep("PersonalModelAnimations",[this](){UpdatePrefabAnimationSpeed();if(!_pauseMenuActive)UpdateSyncedObjects();});
        int frame=static_cast<int>(UnityEngine::Time::get_frameCount());
        if(!_pauseMenuActive&&_deferredSaberVisualsUntilFrame>=0&&frame>=_deferredSaberVisualsUntilFrame){
          runBackgroundStep("PersonalSabers",[this](){ApplySaberVisualsToActive();});_deferredSaberVisualsUntilFrame=frame<_saberVisualRetryUntilFrame?frame+15:-1;
        }
        if(!_pauseMenuActive)runBackgroundStep("PersonalSaberColors",[this](){UpdateSaberReplacementColors();});
        return;
      }
    }

    // Beatmap callbacks can outlive the gameplay scene by several frames.
    // Leaving authored materials and CameraApplier active during that window
    // attached them to MenuMainCamera and eventually passed a destroyed
    // Material into CommandBuffer.Blit.  The transition reset is deliberately
    // pointer-free, so it is safe even after Unity has begun scene teardown.
    if (_currentBeatmapData != nullptr && inMenu) {
      // Natural song completion can begin dismissing gameplay a few frames
      // before the final authored Vivify events have finished. 0.5.5 kept the
      // live beatmap state through that overlap; immediately resetting here
      // makes the next callback re-prepare/catch-up the entire chart and can
      // blank the final fullscreen pass. Preserve only that genuine end tail.
      if (_naturalCompletionTransitionPending &&
          ShouldDeferNaturalCompletionTransition()) {
        return;
      }
      (void)0;
      ResetRuntime(ResetMode::LateSceneTransition);
      return;
    }

    if (_currentBeatmapData == nullptr) {
      // Bundle video decoding begins in the menu. Keep its readiness gate
      // moving even though no gameplay beatmap is active yet.
      // A seek can intentionally tear down live state. Rebuild from the active
      // gameplay callback, but do not probe every menu frame while Unity is
      // still constructing or destroying that callback.
      TryPrepareSelectedBeatmapFromScene();
      if (_currentBeatmapData == nullptr) return;
    }
    if (!_lifecycle.IsActive()) {
      if(IsVisiblePause()) {
        if(!IsAlive(_cameraApplier)||!_cameraApplier->get_enabled())RefreshCameraComponents(true);
        else if(_resolvedGrabOriginal)RefreshResolvedGrabTarget(UnityEngine::Camera::get_main().unsafePtr());
      }
      return;
    }

    // Scene transitions can invalidate the cached controller before the
    // beatmap callbacks disappear. Reacquire it instead of permanently
    // disabling Vivify's frame updates for the rest of the level.
    if (!IsAlive(_audioTimeSyncController)) {
      _audioTimeSyncController =
          UnityEngine::Object::FindObjectOfType<GlobalNamespace::AudioTimeSyncController*>();
    }
    if (!IsAlive(_audioTimeSyncController)) return;

    // A converted map is considered safely loaded after its first ten seconds.
    // This disarms only the independent bundle-load watchdog (Crash Guard).
    if (!_loadGuardPath.empty() && CurrentSongTime() > 10.0f) DisarmLoadGuard();


    DetectSongRestart();
    // DetectSongRestart can call ResetRuntime(), which clears all beatmap
    // state. Never continue into the update systems after that reset.
    if (_isResetting || _currentBeatmapData == nullptr) return;
    (void)0;

    (void)0;
    // Recover an interrupted texture-camera callback even on native maps
    // with no active main image-effect component.
    SeparateEye::RecoverTextureCameraScopes();

    // A malformed map component should not prevent unrelated systems (most
    // importantly Blit expiry) from running. Keep every subsystem isolated
    // so one exception cannot suppress later effects.
    auto runUpdateStep = [](auto&& step) {

      try { step(); } catch (...) {}
    };

    runUpdateStep([this]() { UpdateStartupPostProcessingEvents(); });
    runUpdateStep([this]() { UpdateMaterialAnimations(); });
    runUpdateStep([this]() { UpdateGlobalAnimations(); });
    runUpdateStep([this]() { UpdateAnimatorAnimations(); });
    runUpdateStep([this]() { UpdateRenderSettingAnimations(); });
    runUpdateStep([this]() { RefreshSlowProbes(); });
    if (GetVivifyFoveationLevel() > 0) runUpdateStep([this]() { ApplyVivifyFoveation(); });
    if (_noteDrawDistanceActive || GetNoteDrawDistance() > 0) runUpdateStep([this]() { UpdateNoteDrawDistance(); });
    runUpdateStep([this]() { ApplyForcedBloom(); });
    runUpdateStep([this]() { HideGameMirrors(); });
    runUpdateStep([this]() { UpdateBlitEffects(); });
    runUpdateStep([this]() { UpdateSyncedObjects(); });
    runUpdateStep([this]() { UpdatePrefabAnimationSpeed(); });
    runUpdateStep([this]() {
      if (_deferredSaberVisualsUntilFrame < 0) return;
      int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
      if (_deferredSaberVisualsUntilFrame < 0 ||
          frame < _deferredSaberVisualsUntilFrame) {
        return;
      }
      if (_currentBeatmapData != nullptr && !_isResetting) {
        (void)0;
        ApplySaberVisualsToActive();
      }
      _deferredSaberVisualsUntilFrame =
          frame < _saberVisualRetryUntilFrame ? frame + 15 : -1;
    });
    runUpdateStep([this]() { UpdateSaberReplacementColors(); });

    // Refresh last so a Blit dispatched by the startup queue is visible for
    // its intended frame, and so expired effects disable the applier again.
    runUpdateStep([this]() { RefreshCameraComponents(true); });
  } catch (std::exception const& ex) {
    (void)0;
  } catch (...) {
    (void)0;
  }
}

void Runtime::TryPrepareSelectedBeatmapFromScene() {
  if (!_selectedMapHasVivifyRequirement || _selectedLevelPath.empty() ||
      _mainBundle == nullptr || !UnityEngine::Object::op_Implicit_bool(_mainBundle) ||
      _beatmapCallbacksController == nullptr) return;

  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  if (frame < _nextBeatmapPrepareProbeFrame) return;
  _nextBeatmapPrepareProbeFrame = frame + 15;

  auto* audioController =
      UnityEngine::Object::FindObjectOfType<GlobalNamespace::AudioTimeSyncController*>();
  if (!IsAlive(audioController)) return;

  auto* customBeatmapData = GetCustomBeatmapData(_beatmapCallbacksController);
  if (customBeatmapData == nullptr) return;
  float const triggerTime = std::max(0.0f, audioController->get_songTime());
  (void)0;
  PrepareBeatmap(customBeatmapData, triggerTime, _beatmapCallbacksController);
}


float Runtime::CurrentSongTime() {

  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  if (frame == _songTimeCacheFrame) return _songTimeCache;
  _songTimeCacheFrame = frame;
  // BeatmapCallbacksController is the authoritative clock used to fire the
  // same callbacks that drive notes and cubes. Prefer it over a globally found
  // AudioTimeSyncController so Vivify cannot bind to a stale controller during
  // practice/catch-up or a gameplay-scene transition.
  if (_beatmapCallbacksController != nullptr) {
    _songTimeCache = _beatmapCallbacksController->get_songTime();
    return _songTimeCache;
  }
  if (!IsAlive(_audioTimeSyncController)) {
    _audioTimeSyncController = UnityEngine::Object::FindObjectOfType<GlobalNamespace::AudioTimeSyncController*>();
  }
  _songTimeCache = IsAlive(_audioTimeSyncController) ? _audioTimeSyncController->get_songTime() : 0.0f;
  return _songTimeCache;
}

float Runtime::CurrentVisualSongTime() {
  // Continuous AnimatorProperty interpolation should follow the audible song
  // clock. Keep material/global/render-setting clocks on the known-good
  // baseline path because those values can directly drive fullscreen Blits.
  if (!IsAlive(_audioTimeSyncController)) {
    _audioTimeSyncController =
        UnityEngine::Object::FindObjectOfType<GlobalNamespace::AudioTimeSyncController*>();
  }
  return IsAlive(_audioTimeSyncController)
             ? _audioTimeSyncController->get_songTime()
             : CurrentSongTime();
}

void Runtime::DetectSongRestart() {
  if (_currentBeatmapData == nullptr || _isResetting) return;
  float songTime = CurrentSongTime();
  if ((!std::isfinite(_lastSongEndTime) || _lastSongEndTime <= 0.0f) && IsAlive(_audioTimeSyncController))
    _lastSongEndTime = _audioTimeSyncController->get_songEndTime();
  // Only reset if there's a significant backward jump (>0.25 second) to avoid
  // false positives at song start (0:00) or small timing adjustments
  if (_lastSongTime >= 0.0f && songTime + 0.25f < _lastSongTime) {
    int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
    bool const restartingFromPause =
        _pauseMenuActive && songTime <= 0.25f && _lastSongTime > 1.0f;
    if (restartingFromPause) {
      // The RestartButtonPressed hook normally retires the session before the
      // scene is dismissed. This remains as a live-scene fallback for practice
      // controllers that seek without invoking the pause-menu method.
      (void)0;
      ResetRuntime(ResetMode::LiveScene);
      _nextBeatmapPrepareProbeFrame = frame + 90;
    } else {
      ResetRuntime();
    }
    return;
  }
  _lastSongTime = songTime;
}

float Runtime::CurrentBpm() const {
  if (TracksStatic::bpmController) {
    return TracksStatic::bpmController->get_currentBpm();
  }
  return 0.0f;
}

float Runtime::DurationBeatsToSeconds(float durationBeats) const {
  float bpm = CurrentBpm();
  if (bpm <= 0.0f) {
    return 0.0f;
  }
  return (60.0f * durationBeats) / bpm;
}

void Runtime::RegisterSyncedObject(UnityEngine::GameObject* root,
                                   float eventStartSongTime, bool borrowedSaber, bool pooledVideo, bool suppressParticles) {
  if (!IsAlive(root)) return;

  for (auto& existing : _syncedObjects) {
    if (existing.root != root) continue;
    existing.startTime = eventStartSongTime;
    existing.needsInitialTimelineSample = true;
    for (auto& video : existing.videoPlayers) {
      if (video.pooled) video.origin = eventStartSongTime;
      StockVideo::Reset(video, UnityEngine::Time::get_unscaledTime());
    }
    _lastAppliedSyncSpeed = std::numeric_limits<float>::quiet_NaN();
    return;
  }

  float const currentSongTime = CurrentSongTime();
  float const visualSongTime = CurrentVisualSongTime();
  // BeatmapCallbacksController can trail the audible song clock by roughly half
  // a second on Quest. Prefab Animator/Animation state is visual, so catch it up
  // to the audio clock at registration while keeping video timing on the
  // callback clock below. Never move a visual backwards if the two clocks cross.
  float const initialElapsed = std::max(
      PrefabInitialElapsed(currentSongTime, eventStartSongTime),
      PrefabInitialElapsed(visualSongTime, eventStartSongTime));
  SyncedObject synced;
  synced.root = root;
  // Videos remain tied to the absolute event time; only Animator.Update uses
  // the elapsed time inside the prefab.
  synced.startTime = eventStartSongTime;

  auto videoPlayers = root->GetComponentsInChildren<UnityEngine::Video::VideoPlayer*>(true);
  for (auto* player : videoPlayers) {
    if (!IsAlive(player)) continue;
    // The PC pooled controller follows its event start; environment entries
    // learn their real activation and allow mapper-controlled Play/Stop.
    synced.videoPlayers.emplace_back();
    (void)0;
    StockVideo::Attach(synced.videoPlayers.back(), player, pooledVideo, eventStartSongTime, LegacyMaps::Key(_selectedLevelPath)=="bs:553c2");
  }

  float initialSyncSpeed = 0.0f;
  if (!_pauseMenuActive && _syncClockHasAdvanced && IsManagedAlive(_audioTimeSyncController)) {
    float const authoredSpeed = _audioTimeSyncController->get_timeScale();
    float const clockDerivedSpeed =
        std::isfinite(_lastAppliedSyncSpeed) && _lastAppliedSyncSpeed > 0.0f
            ? _lastAppliedSyncSpeed
            : authoredSpeed;
    if (std::isfinite(clockDerivedSpeed) && clockDerivedSpeed > 0.0f) {
      initialSyncSpeed = clockDerivedSpeed;
    }
  }

  auto animators = root->GetComponentsInChildren<UnityEngine::Animator*>(true);
  for (int i = 0; i < animators.size(); i++) {
    if (!IsAlive(animators[i])) continue;
    animators[i]->set_updateMode(UnityEngine::AnimatorUpdateMode::Normal);
    // Vivify's authored environment animations are song-timed, not visibility-
    // timed. In normal gameplay a large note/custom-model renderer can make a
    // prefab briefly fail Unity's renderer-visibility culling while Zen mode
    // never does. Never let Animator culling stop the authored timeline.
    animators[i]->set_cullingMode(UnityEngine::AnimatorCullingMode::AlwaysAnimate);
  }

  // Mirror the PC historical pose probe: sample monotonically, observing
  // autoplay activation without preparing or seeking the decoder mid-probe.
  bool historicalVideoProbeRan = !pooledVideo && !synced.videoPlayers.empty();
  if (historicalVideoProbeRan) {
    for (auto* animator : animators) if (IsAlive(animator)) {
      animator->set_speed(1.0f);
      animator->Update(0.0f);
    }
    for (auto& video : synced.videoPlayers) StockVideo::Observe(video,eventStartSongTime);
    int samples = std::clamp(static_cast<int>(std::ceil(initialElapsed * 15.f)),1,512);
    float previous = 0;
    for(int i=1;i<=samples;++i){
      float sample=initialElapsed*static_cast<float>(i)/samples;
      for(auto* animator:animators)if(IsAlive(animator))animator->Update(sample-previous);
      for(auto& video:synced.videoPlayers)StockVideo::Observe(video,eventStartSongTime+sample);
      previous=sample;
    }
  }

  for (int i = 0; i < animators.size(); i++) {
    if (!IsAlive(animators[i])) continue;
    if (initialElapsed > 0.0f && !historicalVideoProbeRan) {
      animators[i]->Update(initialElapsed);
    }
    // Freeze the exact catch-up pose until the authoritative song clock is seen
    // moving. This removes practice-load drift between Zen and normal gameplay.
    animators[i]->set_speed(initialSyncSpeed);
    synced.animators.emplace_back(animators[i]);
  }
  auto legacyAnimations = root->GetComponentsInChildren<UnityEngine::Animation*>(true);
  for (int i = 0; i < legacyAnimations.size(); i++) {
    auto* animation = legacyAnimations[i];
    if (!IsAlive(animation) || !animation->get_playAutomatically()) continue;
    auto* state = DefaultLegacyAnimationState(animation);
    if (state == nullptr || !UnityEngine::TrackedReference::op_Implicit_bool(state)) continue;

    // Unity's legacy Animation clock is independent from AudioTimeSyncController.
    // Dynasty's lyrics and environment prefabs use this component rather than
    // Animator, so sample the authored clip at the actual practice/song time.
    if (initialElapsed > 0.0f) {
      state->set_time(initialElapsed);
      animation->Sample();
    }
    state->set_speed(initialSyncSpeed);
    synced.legacyAnimations.emplace_back(animation);
  }
  if (!suppressParticles) {
  auto particleSystems = root->GetComponentsInChildren<UnityEngine::ParticleSystem*>(true);
  for (int i = 0; i < particleSystems.size(); i++) {
    if (!IsAlive(particleSystems[i])) continue;
    auto main = particleSystems[i]->get_main();
    SyncedParticleSystem syncedParticle{
        .particleSystem = particleSystems[i],
        .authoredSimulationSpeed = main.get_simulationSpeed(),
        .clockSuppressed = false,
    };
    if (borrowedSaber && ParticleApi::IsContinuous(main) &&
        std::isfinite(syncedParticle.authoredSimulationSpeed) && syncedParticle.authoredSimulationSpeed>0.0f) {
      auto* renderer=particleSystems[i]->GetComponent<UnityEngine::ParticleSystemRenderer*>();
      if(IsAlive(renderer)&&renderer->get_enabled()&&ParticleApi::HasEnabledEmission(particleSystems[i])) {
        syncedParticle.borrowedContinuousSaber=true;
        // These are private instantiated lease objects, destroyed on release.
        ParticleApi::TryAlwaysSimulate(main);
        ParticleApi::TryDisableDynamicOcclusion(renderer);
      }
    }
    SetParticleClockSuppressed(syncedParticle, initialSyncSpeed <= 0.0f);
    synced.particleSystems.emplace_back(syncedParticle);
  }
  }

  if (!synced.videoPlayers.empty() || !synced.animators.empty() ||
      !synced.legacyAnimations.empty() || !synced.particleSystems.empty()) {
    (void)0;
    _syncedObjects.emplace_back(std::move(synced));
    // A newly registered animator/particle system must receive the current
    // practice speed even if that speed did not change this frame.
    _lastAppliedSyncSpeed = std::numeric_limits<float>::quiet_NaN();
  }
}

void Runtime::UpdatePrefabAnimationSpeed() {
  if (_syncedObjects.empty()) {
    bool const controllerUnavailable = !IsManagedAlive(_audioTimeSyncController);
    float const songTime = controllerUnavailable ? -1.0f : CurrentVisualSongTime();
    float const timeScale = controllerUnavailable ? 0.0f : _audioTimeSyncController->get_timeScale();
    // Observe the audible clock even before the first synchronized prefab is
    // spawned. The callback controller trails the rendered/audio timeline on
    // Quest and was the source of the persistent ~0.5 s prefab-animation lag.
    (void) ClockGatedSyncRate(_pauseMenuActive || controllerUnavailable,
                              _lastVisualSyncSongTime, songTime, timeScale,
                              _syncClockStallFrames, _syncClockHasAdvanced);
    if (!controllerUnavailable) _lastVisualSyncSongTime = songTime;
    _lastAppliedSyncSpeed = std::numeric_limits<float>::quiet_NaN();
    return;
  }

  bool const controllerUnavailable = !IsManagedAlive(_audioTimeSyncController);
  float const songTime = controllerUnavailable ? -1.0f : CurrentVisualSongTime();
  float const timeScale = controllerUnavailable ? 0.0f : _audioTimeSyncController->get_timeScale();
  float const gatedRate = ClockGatedSyncRate(_pauseMenuActive || controllerUnavailable,
                                              _lastVisualSyncSongTime, songTime, timeScale,
                                              _syncClockStallFrames,
                                              _syncClockHasAdvanced);
  float const speed = SongDeltaSyncRate(
      gatedRate, _lastVisualSyncSongTime, songTime,
      UnityEngine::Time::get_deltaTime(), _lastAppliedSyncSpeed);
  if (!controllerUnavailable) _lastVisualSyncSongTime = songTime;

  // Borrowed continuous saber effects use a stable authored rate and bounded
  // recovery, rather than a single-frame audio delta. Never restart finite effects.
  int const particleFrame=UnityEngine::Time::get_frameCount();
  for(auto& synced:_syncedObjects)for(auto& ps:synced.particleSystems)if(ps.borrowedContinuousSaber&&IsAlive(ps.particleSystem)) {
    auto* p=ps.particleSystem;
    if(!p->get_gameObject()->get_activeInHierarchy())continue;
    float const rate=std::isfinite(gatedRate)?std::max(0.0f,gatedRate):0.0f;
    auto main=p->get_main();float const target=ps.authoredSimulationSpeed*rate;
    if(std::abs(main.get_simulationSpeed()-target)>.0001f)main.set_simulationSpeed(target);
    ps.clockSuppressed=rate<=0.0f;
    if(rate>0.0f)ParticleApi::RecoverIfStopped(p,particleFrame,ps.nextRecoveryFrame);
  }
  if (!MeaningfulRateChange(_lastAppliedSyncSpeed, speed)) return;
  _lastAppliedSyncSpeed = speed;

  auto drive = [speed](std::vector<UnityEngine::Animator*> const& animators,
                       std::vector<UnityEngine::Animation*> const& legacyAnimations,
                       std::vector<SyncedParticleSystem>& particleSystems) {
    for (auto* animator : animators) {
      if (IsManagedAlive(animator)) animator->set_speed(speed);
    }
    for (auto* animation : legacyAnimations) {
      SetLegacyAnimationSpeed(animation, speed);
    }
    for (auto& particleSystem : particleSystems) {
      // Animator-authored ParticleSystem speed curves own the running value.
      // Vivify only suppresses/restores them at song-clock stop transitions.
      if(!particleSystem.borrowedContinuousSaber)SetParticleClockSuppressed(particleSystem, speed <= 0.0f);
    }
  };
  for (auto& synced : _syncedObjects) {
    drive(synced.animators, synced.legacyAnimations, synced.particleSystems);
  }
}


void Runtime::UnregisterSyncedObject(UnityEngine::GameObject* root) {
  for (auto& synced : _syncedObjects) {
    if (synced.root == root) ReleaseSyncedVideos(synced, true);
  }
  _syncedObjects.erase(std::remove_if(_syncedObjects.begin(), _syncedObjects.end(),
                                      [root](SyncedObject const& synced) { return synced.root == root; }),
                       _syncedObjects.end());
}

void Runtime::UpdateSyncedObjects() {
  if (_syncedObjects.empty()) {
    // Keep the protected video/seek clock current even while no video-bearing
    // prefab is live. Animation synchronization now has its own audio-clock
    // sample and must no longer advance this callback-clock state indirectly.
    if (IsManagedAlive(_audioTimeSyncController)) {
      _lastSyncSongTime = CurrentSongTime();
    }
    return;
  }
  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  // Explicit DestroyObject paths unregister immediately. This cadence is only
  // a safety net for prefabs destroyed by their own animation/scripts, so a
  // full managed-object validity pass is unnecessary on every render frame.
  if (frame >= _nextSyncedObjectPurgeFrame) {
    _nextSyncedObjectPurgeFrame = frame + 30;
    for (auto& synced : _syncedObjects) {
      if (!IsManagedAlive(synced.root)) ReleaseSyncedVideos(synced, false);
    }
    _syncedObjects.erase(std::remove_if(_syncedObjects.begin(), _syncedObjects.end(),
                                        [](SyncedObject const& synced) { return !IsManagedAlive(synced.root); }),
                         _syncedObjects.end());
  }
  if (_syncedObjects.empty()) {
    if (IsManagedAlive(_audioTimeSyncController)) {
      _lastSyncSongTime = CurrentSongTime();
    }
    return;
  }

  bool const paused = _pauseMenuActive || !IsManagedAlive(_audioTimeSyncController);
  float const songTime = IsManagedAlive(_audioTimeSyncController) ? CurrentSongTime() : 0.0f;
  float const playbackSpeed = IsManagedAlive(_audioTimeSyncController)
                                  ? _audioTimeSyncController->get_timeScale()
                                  : 0.0f;
  // VideoPlayer exposes a seekable time directly, but Unity's legacy
  // AnimationState does not.  Re-sample captions/environment clips on the
  // first live frame and after a real timeline jump (practice start, seek or
  // restart) so they follow the same absolute song clock as video and notes.
  float const unscaledDelta = std::max(1.0f / 240.0f, UnityEngine::Time::get_unscaledDeltaTime());
  float const expectedForwardAdvance = std::max(0.0f, playbackSpeed) * unscaledDelta;
  float const forwardJumpTolerance =
      std::max(0.5f, expectedForwardAdvance * 4.0f + 0.25f);
  bool const timelineJumped =
      _lastSyncSongTime >= 0.0f &&
      (songTime + 0.25f < _lastSyncSongTime ||
       songTime > _lastSyncSongTime + forwardJumpTolerance);

  auto const state = IsManagedAlive(_audioTimeSyncController)
      ? _audioTimeSyncController->get_state().value__ : -1;
  bool const running = !paused && playbackSpeed > 0.f &&
      state == GlobalNamespace::AudioTimeSyncController_State::Playing.value__;
  bool const stopped = state == GlobalNamespace::AudioTimeSyncController_State::Stopped.value__;
  float const videoSongTime = IsManagedAlive(_audioTimeSyncController) ? CurrentVisualSongTime() : songTime;
  float const now = UnityEngine::Time::get_unscaledTime();
  for (auto& synced : _syncedObjects) {
    float const animationTime = std::max(0.0f, songTime - synced.startTime);
    if (synced.needsInitialTimelineSample || timelineJumped) {
      for (auto* animation : synced.legacyAnimations) {
        auto* state = DefaultLegacyAnimationState(animation);
        if (state == nullptr || !UnityEngine::TrackedReference::op_Implicit_bool(state)) continue;
        state->set_time(animationTime);
        animation->Sample();
      }
      synced.needsInitialTimelineSample = false;
      if (timelineJumped) {
        (void)0;
      }
    }
    if (videoSongTime + .001f >= synced.startTime) {
      for (auto& video : synced.videoPlayers) {
        StockVideo::Tick(video, videoSongTime, running, std::max(0.f, playbackSpeed), stopped, now);
        (void)0;
      }
    }
  }
  _lastSyncSongTime = songTime;
}

bool Runtime::IsReduceDebrisEnabled() {
  if(auto requested=MapSettings::ReduceDebris())return *requested;

  if (!_reduceDebrisCached) {
    _reduceDebrisCached = true;
    _reduceDebris = false;
    auto* playerDataModel = UnityEngine::Object::FindObjectOfType<GlobalNamespace::PlayerDataModel*>();
    if (IsManagedAlive(playerDataModel)) {
      auto* playerData = playerDataModel->get_playerData();
      if (playerData != nullptr) {
        auto* settings = playerData->get_playerSpecificSettings();
        if (settings != nullptr) {
          _reduceDebris = settings->get_reduceDebris();
        }
      }
    }
    (void)0;
  }
  return _reduceDebris;
}

bool Runtime::IsLeftHanded() {
  if(auto requested=MapSettings::LeftHanded())return *requested;
  if (_leftHandedCached) return _leftHanded;

  _leftHandedCached = true;
  _leftHanded = false;
  auto* playerDataModel = UnityEngine::Object::FindObjectOfType<GlobalNamespace::PlayerDataModel*>();
  if (IsAlive(playerDataModel)) {
    auto* playerData = playerDataModel->get_playerData();
    if (playerData != nullptr) {
      auto* settings = playerData->get_playerSpecificSettings();
      if (settings != nullptr) _leftHanded = settings->get_leftHanded();
    }
  }
  (void)0;
  return _leftHanded;
}

UnityEngine::Transform* Runtime::EnsureMirroredPrefabParent() {
  if (!IsLeftHanded()) return nullptr;
  if (!IsAlive(_mirroredPrefabParent)) {
    _mirroredPrefabParent = UnityEngine::GameObject::New_ctor(u"VivifyLeftHandPrefabParent");
    if (!IsAlive(_mirroredPrefabParent)) return nullptr;
    _mirroredPrefabParent->get_transform()->set_localScale(UnityEngine::Vector3(-1.0f, 1.0f, 1.0f));
  }
  return _mirroredPrefabParent->get_transform().unsafePtr();
}

void Runtime::SetPauseMenuActive(bool active) {
  _pauseMenuRequested = active;
  ApplyPauseState();
}

void Runtime::SetApplicationPaused(bool paused) {
  _applicationPaused = paused;
  ApplyPauseState();
}

void Runtime::SetApplicationFocused(bool focused) {
  _applicationFocused = focused;
  ApplyPauseState();
}

// Render state and timeline state have different lifetimes. An in-game pause
// still presents frames, whereas XR backgrounding must retire camera work.
void Runtime::SetPausedRenderSuspended(bool suspended) {
  if (_pausedRenderSuspended == suspended) return;
  _pausedRenderSuspended = suspended;
  if (suspended) {
    if (IsAlive(_cameraApplier)) _cameraApplier->set_enabled(false);
    RestoreSecondaryCullingLayers();
    RemoveMidRenderCommandBuffers();
    for (auto& [name, cam] : _secondaryCameras) {
      cam.enabledBeforePause = IsAlive(cam.camera) && cam.camera->get_enabled();
      if (IsAlive(cam.camera)) cam.camera->set_enabled(false);
    }
    RestoreGlobalProperties();
  } else {
    for (auto& [name, cam] : _secondaryCameras) {
      if (IsAlive(cam.camera)) cam.camera->set_enabled(cam.enabledBeforePause);
      cam.enabledBeforePause = false;
    }
    ReapplyCurrentGlobalProperties();
    if (!_isResetting && IsVisiblePause()) RefreshCameraComponents(true);
  }
}

void Runtime::ApplyPauseState() {
  bool const active = _pauseMenuRequested || _applicationPaused || !_applicationFocused;
  if (_currentBeatmapData == nullptr) {
    bool const changed = _pauseMenuActive != (_personalModelSession && active);
    _pauseMenuActive = _personalModelSession && active;
    _pausedRenderSuspended = false;
    if(_personalModelSession && changed){
      if(active){for(auto& synced:_syncedObjects)for(auto& video:synced.videoPlayers)StockVideo::Pause(video);}
      UpdatePrefabAnimationSpeed();
    }
    return;
  }
  if (_pauseMenuActive == active) {
    if (active) SetPausedRenderSuspended(!IsVisiblePause());
    return;
  }
  _pauseMenuActive = active;
  (void)0;
  if (active) {
    // Suspend Unity-driven prefab time immediately. Runtime::Update stops as
    // soon as the lifecycle is suspended, so deferring this to
    // UpdatePrefabAnimationSpeed lets Animator and ParticleSystem components
    // keep advancing behind the pause or Quest system menu.
    for (auto& synced : _syncedObjects) {
      for (auto* animator : synced.animators) {
        if (IsManagedAlive(animator)) animator->set_speed(0.0f);
      }
      for (auto* animation : synced.legacyAnimations) {
        SetLegacyAnimationSpeed(animation, 0.0f);
      }
      for (auto& particleSystem : synced.particleSystems) {
        SetParticleClockSuppressed(particleSystem, true);
      }
      for (auto& video : synced.videoPlayers) {
        StockVideo::Pause(video);
      }
    }
    _lastAppliedSyncSpeed = 0.0f;

    _lifecycle.Suspend();

    SetPausedRenderSuspended(!IsVisiblePause());

    // Keep authored render and QualitySettings values alive through the pause
    // menu. Restoring antiAliasing here and reapplying it immediately after an
    // Android XR resume can recreate the eye render targets while OpenXR is
    // reattaching its swapchain. The captured XR-resume freeze stopped on exactly
    // that resume path. Desktop Vivify also keeps these values until runtime
    // disposal, so teardown/restart remains the only place that restores them.
    (void)0;

    _pausedMaterialAnimations = std::move(_materialAnimations);
    _pausedGlobalAnimations = std::move(_globalAnimations);
    _pausedAnimatorAnimations = std::move(_animatorAnimations);
    _pausedRenderSettingAnimations = std::move(_renderSettingAnimations);
    _materialAnimations.clear();
    _materialPropertyFrameOverrides.clear();
    _globalAnimations.clear();
    _animatorAnimations.clear();
    _renderSettingAnimations.clear();
  } else {
    SetPausedRenderSuspended(false);
    (void)0;
    _materialAnimations = std::move(_pausedMaterialAnimations);
    _globalAnimations = std::move(_pausedGlobalAnimations);
    _animatorAnimations = std::move(_pausedAnimatorAnimations);
    _renderSettingAnimations = std::move(_pausedRenderSettingAnimations);
    _pausedMaterialAnimations.clear();
    _pausedGlobalAnimations.clear();
    _pausedAnimatorAnimations.clear();
    _pausedRenderSettingAnimations.clear();
    (void)0;

    float resumeSpeed = 0.0f;
    if (IsManagedAlive(_audioTimeSyncController)) {
      float const authoredSpeed = _audioTimeSyncController->get_timeScale();
      if (std::isfinite(authoredSpeed) && authoredSpeed > 0.0f) resumeSpeed = authoredSpeed;
    }
    for (auto& synced : _syncedObjects) {
      for (auto* animator : synced.animators) {
        if (IsManagedAlive(animator)) animator->set_speed(resumeSpeed);
      }
      for (auto* animation : synced.legacyAnimations) {
        SetLegacyAnimationSpeed(animation, resumeSpeed);
      }
      for (auto& particleSystem : synced.particleSystems) {
        SetParticleClockSuppressed(particleSystem, resumeSpeed <= 0.0f);
      }
      for (auto& video : synced.videoPlayers) {
        video.initialSeek = true;
        video.nextPoll = 0;
      }
    }

    _lifecycle.Resume();
    // Force a fresh callback-clock sample and reapply the practice speed on
    // the first resumed frame. Otherwise a long Android sleep can leave
    // Animator/ParticleSystem components at the pause speed of zero.
    _songTimeCacheFrame = -1;
    _lastSyncSongTime = -1.0f;
    _lastVisualSyncSongTime = -1.0f;
    _syncClockStallFrames = 0;
    _syncClockHasAdvanced = false;
    _lastAppliedSyncSpeed = std::numeric_limits<float>::quiet_NaN();
    (void)0;
    if (!_isResetting) RefreshCameraComponents(true);
    (void)0;
  }
}

bool Runtime::ShouldDeferNaturalCompletionTransition() const {
  if (_currentBeatmapData == nullptr || !IsManagedAlive(_audioTimeSyncController) ||
      _postEffects.empty()) {
    return false;
  }

  float const songTime = _audioTimeSyncController->get_songTime();
  float const songEndTime = _audioTimeSyncController->get_songEndTime();
  if (!std::isfinite(songTime) || !std::isfinite(songEndTime) || songEndTime <= 0.0f) {
    return false;
  }

  // Scene dismissal for a completed song can start slightly before the audio
  // clock reaches its terminal sample. Keep this window deliberately small so
  // pause-menu exits, restarts and arbitrary scene transitions retain the
  // established crash-safe immediate teardown.
  float const remaining = songEndTime - songTime;
  return remaining <= 0.35f && remaining >= -0.10f;
}

void Runtime::HandleScenesWillDismiss() {
  CancelQueuedPlay();
  _stockNoodleMirrorSession=false;
  MapSettings::CancelPrompt();
  MapSettings::PreparationSceneWillDismiss();
  if (_isResetting) {
    // If a render-scope restart was deferred and a scene transition now
    // starts, upgrade it to pointer-free retirement instead of touching audio.
    if (_pendingResetMode.has_value()) ResetRuntime(ResetMode::LateSceneTransition);
    return;
  }
  if (!_personalModelSession && !_bloomForced && !_bloomTried && _currentBeatmapData == nullptr && _lifecycle.Phase() == RuntimePhase::Dormant &&
      _activeSabers.empty() && _cameraApplier == nullptr &&
      _secondaryCameras.empty() && _livePrefabs.empty()) {
    return;
  }

  if (ShouldDeferNaturalCompletionTransition()) {
    // This is the early dismissal callback: stop still-live authored players
    // before Unity destroys their render targets. Leave final visuals intact.
    for (auto& synced : _syncedObjects) {
      ReleaseSyncedVideos(synced, true);
    }
    _naturalCompletionTransitionPending = true;
    (void)0;
    return;
  }

  (void)0;
  ResetRuntime(ResetMode::EarlySceneTransition);
}

void Runtime::HandleGameplayRestart() {
  if (!HasVisualSession() || _isResetting) return;
  (void)0;
  ResetRuntime(ResetMode::LiveScene);
}

bool Runtime::IsCameraApplierCurrent(CameraApplier* applier) const {
  if (IsRenderSuspended() || !IsAlive(applier) || applier != _cameraApplier ||
      !_lifecycle.CanRender(applier->sessionGeneration, IsVisiblePause())) {
    return false;
  }
  auto gameObject = applier->get_gameObject();
  return IsAlive(gameObject.unsafePtr()) && gameObject.unsafePtr() == _cameraApplierGO;
}

bool Runtime::BeginCameraRender(CameraApplier* applier) {
  return IsCameraApplierCurrent(applier) &&
         _lifecycle.TryEnterRender(applier->sessionGeneration, IsVisiblePause());
}

void Runtime::EndCameraRender(CameraApplier* applier) {
  (void)applier;
  _lifecycle.LeaveRender();

  // Do not destroy/release render resources from EndCameraRender. The previous
  // replay-memory experiment did that during the natural-completion handoff and
  // did not fix Aether. Resource ownership returns to the established reset
  // path; this scope only closes the lifecycle render-depth pairing.

}

// Keep the game effect from doing its own expensive image pass, including
// the frame in which the compatibility setup activates before the applier
// refreshes. Restrict it to the current main camera and the saved container.
bool Runtime::ShouldBypassFluxBloom(GlobalNamespace::ImageEffectController* controller) const {
  if (!_fluxBloomCompatibility || !_bloomContainer || !IsAlive(controller)) return false;
  auto* camera=UnityEngine::Camera::get_main().unsafePtr();
  if (!IsAlive(camera) || camera->get_gameObject().unsafePtr()!=controller->get_gameObject().unsafePtr()) return false;
  auto* main= camera->GetComponent<GlobalNamespace::MainEffectController*>();
  return IsAlive(main) && main->_mainEffectContainer.unsafePtr()==_bloomContainer.ptr();
}

bool Runtime::ShouldSuppressOriginalImageEffect(
    GlobalNamespace::ImageEffectController* controller) const {
  if (!IsAlive(controller) || !IsCameraApplierCurrent(_cameraApplier) ||
      !_cameraApplier->get_enabled() || !_cameraApplier->hasMainEffect) {
    return false;
  }
  auto controllerGO = controller->get_gameObject();
  return IsAlive(controllerGO.unsafePtr()) && controllerGO.unsafePtr() == _cameraApplierGO;
}

void Runtime::OnCameraApplierDestroyed(CameraApplier* applier) {
  RemoveMidRenderCommandBuffers(applier);
  if (_cameraApplier != applier) return;
  _cameraApplier = nullptr;
  _cameraApplierGO = nullptr;
}

void Runtime::RefreshMultipassRendering() {
  auto mainCam = UnityEngine::Camera::get_main();
  auto mainCamGO = IsAlive(mainCam.unsafePtr()) ? mainCam->get_gameObject().unsafePtr() : nullptr;
  RefreshMultipassRendering(mainCamGO);
  RefreshLoadedMaterialStereoKeywords();
}

void Runtime::RefreshIsolationSettings() {
  if (GetDisableAllBlits()) {
    (void)0;
    _preEffects.clear();
    _postEffects.clear();
    for (auto& bucket : _midEffects) bucket.clear();
    DestroyCameraApplier();
    ReleaseMidRenderTextures();
    ReleaseCachedBlitTextures();
  } else if (GetDisableBeat0FilmgrainBlit()) {
    UpdateBlitEffects();
  }

  if (GetDisableCreateCameraDepth()) {
    (void)0;
    for (auto& [name, camera] : _secondaryCameras) {
      ReleaseSecondaryCameraData(camera);
    }
    _secondaryCameras.clear();
    for (auto it = _cameraProperties.begin(); it != _cameraProperties.end();) {
      if (it->first != kMainCameraId) {
        it = _cameraProperties.erase(it);
      } else {
        it++;
      }
    }
  } else {
    // Re-apply stored secondary-camera properties after an isolation setting
    // changes. The culling controller owns temporary layer restoration.
    for (auto& [name, camera] : _secondaryCameras) {
      if (!IsAlive(camera.camera)) continue;
      ApplySecondaryCameraProperties(camera);
      ApplyCameraGameObjectProperties(camera.camera, camera.properties);
    }
  }

  RefreshCameraComponents(_currentBeatmapData != nullptr && !_isResetting && !IsRenderSuspended());
}

void Runtime::ResetRuntime(ResetMode mode) {
  // Unity effect/renderer setters may invoke callbacks synchronously. Do not
  // run teardown recursively; a pending render-scope retirement may still
  // be upgraded below before its outer callback finishes.
  if (_isResetting && !_pendingResetMode.has_value()) return;
  auto const resetRank = [](ResetMode candidate) {
    switch (candidate) {
      case ResetMode::GameplayPreparation: return 0;
      case ResetMode::LiveScene: return 1;
      case ResetMode::EarlySceneTransition: return 2;
      case ResetMode::LateSceneTransition: return 3;
    }
    return 3;
  };
  [[maybe_unused]] auto const retiredGeneration = _lifecycle.BeginRetirement();
  if (_pendingResetMode.has_value() || _lifecycle.RenderDepth() != 0) {
    // A scene transition may advance while an image-effect callback is still
    // unwinding. By the time the deferred reset executes, old scene wrappers
    // can already be native-dead. Escalate transition cleanup to the pointer-
    // free late mode rather than replaying scene-touching teardown later.
    // LiveScene is the only reset that is guaranteed to keep using the same
    // gameplay scene after the render callback returns. GameplayPreparation
    // can be a new replay/practice session whose old scene is already leaving,
    // so defer it as pointer-free late retirement just like scene transitions.
    ResetMode const deferredMode =
        mode == ResetMode::LiveScene ? ResetMode::LiveScene
                                     : ResetMode::LateSceneTransition;
    if (!_pendingResetMode.has_value() ||
        resetRank(deferredMode) > resetRank(_pendingResetMode.value())) {
      _pendingResetMode = deferredMode;
    }
    _isResetting = true;
    (void)0;
    return;
  }

  if (_currentBeatmapData != nullptr && !UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999")
    _fluxRebuildNotBeforeFrame = static_cast<int>(UnityEngine::Time::get_frameCount()) + 2;
  (void)0;

  (void)0;
  (void)0;
  _isResetting = true; // Set before any callback-producing cleanup, not after bloom restoration.
  try { SeparateEye::Reset(); } catch (...) { (void)0; }
  RestoreVivifyFoveation();
  if (mode != ResetMode::LateSceneTransition) RestoreFieldOfView();
  else { _fovCamera = nullptr; _fovAppliedPercent = 0; }
  _noteDrawDistanceActive = false;
  _slowProbes.clear();
  _rainProbeRenders.clear();
  _rainProbeWaitStarted = -1.0f;
  (void)0;
  RestoreForcedBloom();
  (void)0;
  if (mode != ResetMode::LateSceneTransition) RestoreGameMirrors();
  else { _plainMirrors.clear(); _lastMirrorSweep = -1.0f; }
  (void)0;
  if (mode != ResetMode::LateSceneTransition) RestoreMainViewMaterials();
  else _importProbeCameraScopes.clear();
  (void)0;
  (void)0;
  if (mode != ResetMode::GameplayPreparation) {
    _inMultiplayerGameplay = false;
    _inMultiplayerGameplayCached = false;
  }
  bool const canTouchSceneObjects = mode != ResetMode::LateSceneTransition;
  if (canTouchSceneObjects) for (auto const& [cube,anchor] : _personalReflectionAnchors)
    if (IsAlive(anchor)) UnityEngine::Object::Destroy(anchor);
  _personalReflectionAnchors.clear();
  _personalReflectionBindings.clear();
  _youDissolveFrame = -1;
  bool const preserveGameplayScene =
      mode == ResetMode::GameplayPreparation || mode == ResetMode::LiveScene;
  bool const preservePreloadedAssets = mode == ResetMode::GameplayPreparation;

  // Persistent decoder proxies live under VivifyRuntime, while their authored
  // renderer/RenderTexture targets live in the gameplay scene. Stop and retire
  // the owned decoders before any scene target is destroyed or released. The
  // old ordering tore scene outputs down first and only then stopped MediaCodec,
  // which could race practice-speed/restart teardown on Quest.
  for (auto& synced : _syncedObjects) ReleaseSyncedVideos(synced, canTouchSceneObjects);
  _syncedObjects.clear();
  (void)0;

  if (canTouchSceneObjects) {
    for(auto& material:_r104RetiredGroundMaterials)if(material && IsAlive(material.ptr()))UnityEngine::Object::Destroy(material.ptr());
    _r104RetiredGroundMaterials.clear();
    // This path is used while the gameplay scene is still alive (for example a
    // practice-mode backward seek), so authored state can be restored normally.
    DestroyCameraApplier();
    RemoveMidRenderCommandBuffers();
    ReleaseImageBlitCommandBuffer(true);
    (void)0;
    RestoreMaterialProperties();
    RestoreGlobalProperties();
    (void)0;
    RestoreAllVisualReplacements();
    (void)0;
    RestoreMainCameraOriginals();
    (void)0;

    bool const retireFlux = !UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999";
    std::unordered_set<UnityEngine::GameObject*> destroyed;
    for (auto& [id, prefab] : _livePrefabs) {
      // Unity Destroy is deferred; prevent old Flux renderers/cameras from
      // submitting against the new timeline while native destruction is pending.
      if (retireFlux && IsAlive(prefab.gameObject)) prefab.gameObject->SetActive(false);
      for(auto& material:prefab.ownedMaterials)if(material && IsAlive(material.ptr()))UnityEngine::Object::Destroy(material.ptr());
      if (prefab.gameObject == nullptr) continue;
      for (auto const& track : prefab.tracks) track.UnregisterGameObject(prefab.gameObject);
      if (destroyed.emplace(prefab.gameObject).second && IsAlive(prefab.gameObject)) {
        UnityEngine::Object::Destroy(prefab.gameObject);
      }
    }
    for (auto& [eventData, instantiate] : _instantiatePrefabs) {
      if (instantiate.instance != nullptr && destroyed.emplace(instantiate.instance).second &&
          IsAlive(instantiate.instance)) {
        if (retireFlux) instantiate.instance->SetActive(false);
        UnityEngine::Object::Destroy(instantiate.instance);
      }
      instantiate.instance = nullptr;
    }
    if (IsAlive(_mirroredPrefabParent)) {
      UnityEngine::Object::Destroy(_mirroredPrefabParent);
    }

    (void)0;
    for (auto& [name, dt] : _declaredTextures) ReleaseDeclaredTextureData(dt);
    for (auto& [name, cam] : _secondaryCameras) ReleaseSecondaryCameraData(cam);
    RemoveMidRenderCommandBuffers();
    ReleaseMidRenderTextures();
    ReleaseCachedBlitTextures();
    RestoreRenderSettings();

    if (IsAlive(_multipassController)) {
      _multipassController->set_enabled(false);
      UnityEngine::Object::Destroy(_multipassController);
    }
  } else {
    // Scene transitions are deliberately pointer-free. Crash tombstones showed
    // stale wrappers reaching RenderTexture::Release, Object::Destroy,
    // Renderer.enabled, and Behaviour.enabled after leaving a song. Only static
    // shader bindings are cleared here; Unity owns destruction of the old scene.
    for (auto const& [name, data] : _declaredTextures) {
      UnityEngine::Shader::SetGlobalTexture(data.propertyId, static_cast<UnityEngine::Texture*>(nullptr));
    }
    for (auto const& [name, data] : _secondaryCameras) {
      if (data.texturePropertyId.has_value()) {
        UnityEngine::Shader::SetGlobalTexture(data.texturePropertyId.value(), static_cast<UnityEngine::Texture*>(nullptr));
      }
      if (data.depthTexturePropertyId.has_value()) {
        UnityEngine::Shader::SetGlobalTexture(data.depthTexturePropertyId.value(), static_cast<UnityEngine::Texture*>(nullptr));
      }
    }
    // Static shader globals are safe to restore during a late transition as
    // long as we do not dereference texture objects from the old scene. Scalars
    // and vectors are plain values; old texture bindings are explicitly nulled.
    for (auto const& [propertyId, value] : _savedGlobalProperties) {
      if (std::holds_alternative<UnityEngine::Texture*>(value)) {
        UnityEngine::Shader::SetGlobalTexture(propertyId, static_cast<UnityEngine::Texture*>(nullptr));
      } else if (std::holds_alternative<UnityEngine::Color>(value)) {
        UnityEngine::Shader::SetGlobalColor(propertyId, std::get<UnityEngine::Color>(value));
      } else if (std::holds_alternative<float>(value)) {
        UnityEngine::Shader::SetGlobalFloat(propertyId, std::get<float>(value));
      } else if (std::holds_alternative<UnityEngine::Vector4>(value)) {
        UnityEngine::Shader::SetGlobalVector(propertyId, std::get<UnityEngine::Vector4>(value));
      }
    }
    for (auto const& [keyword, enabled] : _savedGlobalKeywords) {
      if (enabled) UnityEngine::Shader::EnableKeyword(StringW(keyword));
      else UnityEngine::Shader::DisableKeyword(StringW(keyword));
    }

    RestoreRenderSettings(true);
    _savedMaterialStates.clear();

    // Do not Dispose/Destroy transition-owned native objects. Clear every raw
    // pointer so the persistent VivifyRuntime behaviour cannot touch them on a
    // later menu frame or when another song is selected.
    _cameraApplier = nullptr;
    _cameraApplierGO = nullptr;
    _multipassController = nullptr;
    RestoreResolvedGrabTarget(false);
    _lastMainCameraGO = nullptr;
    _mainCameraWasUnavailable = false;
    _midCommandBufferCamera = nullptr;
    _midCommandBufferOwner = nullptr;
    _activeMidCommandBuffers.clear();
    _midSelfBlitTemps.clear();
    _midRenderCommandCache.Invalidate();
    _midMainRT = nullptr;
    _midScratchRT = nullptr;
    _mainBlitTexture = nullptr;
    _scratchBlitTexture = nullptr;
    ReleaseImageBlitCommandBuffer(false);
    SetMultipassShaderState(false);
    _beatmapCallbacksController = nullptr;
  }

  (void)0;
  if(!canTouchSceneObjects) {
    // Do not dereference retired scene wrappers during the late reset.
    for(auto& [id,prefab]:_livePrefabs)for(auto& material:prefab.ownedMaterials)
      _r104RetiredGroundMaterials.push_back(std::move(material));
  }
  _livePrefabs.clear();
  _instantiatePrefabs.clear();
  _deferredPrefabPrewarms.clear();
  _blitMaterialValidCache.clear();
  _blitMaterials.clear();
  _materialAnimations.clear();
  _materialPropertyFrameOverrides.clear();
  _materialPropertySequence = 0;
  _globalAnimations.clear();
  _animatorAnimations.clear();
  _renderSettingAnimations.clear();
  _pausedMaterialAnimations.clear();
  _pausedGlobalAnimations.clear();
  _pausedAnimatorAnimations.clear();
  _pausedRenderSettingAnimations.clear();
  _savedMaterialStates.clear();
  _savedGlobalProperties.clear();
  _savedGlobalKeywords.clear();
  _currentGlobalProperties.clear();
  _currentGlobalKeywords.clear();
  _repairedMaterials.clear();
  _genericFallbackMaterials.clear();
  if (!preservePreloadedAssets) {
    // Bundle asset objects are preload-owned, not gameplay-scene objects. Keep
    // them through the menu->gameplay preparation handoff so LoadMainBundle
    // does not synchronously load the whole bundle twice. Live/restart/scene
    // retirement still invalidates the cache exactly as before.
    _assets.clear();
    _assetsByName.clear();
    _ambiguousAssetAliases.clear();
    _supportedShadersByName.clear();
    _bundleAssetCacheReady = false;
  }
  _missingAssetKeys.clear();
  _missingInstantiatePrefabAssets.clear();
  _catchUpAppliedCustomEvents.clear();
  _deferredStartupPostProcessingEvents.clear();
  _deferredSaberVisualsUntilFrame = -1;
  _saberVisualRetryUntilFrame = -1;
  _lastSaberIntegrityFrame = -1000;
  _postProcessingReadyFrame = -1;
  _nextBeatmapPrepareProbeFrame = 0;
  _nextSyncedObjectPurgeFrame = 0;
  _declaredTextures.clear();
  _secondaryCameras.clear();
  _preEffects.clear();
  _postEffects.clear();
  for (auto& bucket : _midEffects) bucket.clear();
  _midRenderCommandCache.Invalidate();
  _hasMainDescriptor = false;
  _cachedMainVrUsage = -1;
  _r99BloomXR={}; _r99CompositorXR={}; _r99DepthNormalsSuppressed=false;
  _savedRenderSettings.clear();
  _currentRenderSettings.clear();
  _assignedPrefabs.clear();
  if(!preserveGameplayScene && HasVisualSession() && (!_personalAssignments.empty()||!_personalPrepared.empty()))_personalReloadAfterScene=true;
  _personalModelSession=false;_personalPolicyChart=nullptr;_personalChartNotes=false;_personalChartSabers=false;
  InvalidateAssignedPrefabLookup();
  _activeDebrisPrefabStack.clear();
  _borrowedDebrisStack.clear();
  _lastCutDebrisPrefabs.clear();
  if (!preserveGameplayScene) {
    _activeSabers.clear();
    _activeNoteControllers.clear();
  } else {
    // PrepareBeatmap and practice/restart resets run while the same gameplay
    // scene (and SaberModelController objects) are still alive. Erasing this
    // list made AssignObjectPrefab at beat 0 a no-op until pausing/restarting
    // happened to reconstruct the saber hierarchy.
    PurgeInvalidActiveSabers();
    for (auto it = _activeNoteControllers.begin(); it != _activeNoteControllers.end();) {
      if (!IsAlive(*it)) {
        it = _activeNoteControllers.erase(it);
      } else {
        ++it;
      }
    }
  }
  _noteReplacements.clear();
  _saberReplacements.clear();
  _debrisReplacements.clear();
  _cameraProperties.clear();
  _nativeDepthMode = -1;
  _nativeDepthMainProbeNextFrame = 0; _nativeDepthMainProbeCount = 0;
  _mainCameraPropsDirty = false;
  _sceneDepthNeeded.reset(); _sceneDepthDirty=false;
  _mainCamOriginalDepthMode.reset();
  _mainCamOriginalClearFlags.reset();
  _mainCamOriginalBackgroundColor.reset();
  _mirroredPrefabParent = nullptr;

  if (preserveGameplayScene && _mainBundle != nullptr && !UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
    _mainBundle = nullptr;
    _preloadedBundlePath.clear();
  }
  if (!preserveGameplayScene) _beatmapCallbacksController = nullptr;
  _currentBeatmapData = nullptr;
  _beatmapAD = nullptr;
  _audioTimeSyncController = nullptr;
  _lastSongTime = -1.0f;
  _lastSongEndTime = -1.0f;
  _lastSyncSongTime = -1.0f;
  _lastVisualSyncSongTime = -1.0f;
  _syncClockStallFrames = 0;
  _syncClockHasAdvanced = false;
  _lastAppliedSyncSpeed = std::numeric_limits<float>::quiet_NaN();
  _lastQuestPerformanceFrame = -1000;
  _endHudEnergy=nullptr;_endHudScore=nullptr;_endHudFrame=-1;_endHudSearch=-1;
  _endHudHealth=_endHudRemaining=_endHudAccuracy=_endHudMultiplier=1.0f;
  _midCommandBufferCacheHits = 0;
  _midCommandBufferRebuilds = 0;
  _imageBlitExecutions = 0;
  _imageCommandBufferCreates = 0;
  _noteRefreshEvents = 0;
  _noteRefreshCandidates = 0;
  _songTimeCacheFrame = -1;
  _songTimeCache = 0.0f;
  _pauseMenuRequested = false;
  _applicationPaused = false;
  _applicationFocused = true;
  _pauseMenuActive = false;
  _pausedRenderSuspended = false;
  _reduceDebrisCached = false;
  _reduceDebris = false;
  _leftHandedCached = false;
  _leftHanded = false;
  _preparingGeneration = 0;
  _naturalCompletionTransitionPending = false;
  _pendingResetMode.reset();
  [[maybe_unused]] bool const retired = _lifecycle.CompleteRetirement();
  // Background bundle conversion must not resume while scene resources are
  // being retired. Keep the existing gameplay-preparation semantics.
  if (mode != ResetMode::GameplayPreparation) SetSongPlaying(false);
  (void)0;
  _isResetting = false;
}

void Runtime::FinishPendingReset() {
  if (_lifecycle.RenderDepth() != 0 || !_pendingResetMode.has_value()) return;
  auto const mode = IsMainMenuSceneActive() ? ResetMode::LateSceneTransition : _pendingResetMode.value();
  _pendingResetMode.reset();
  _isResetting = false;
  ResetRuntime(mode);
}

}
