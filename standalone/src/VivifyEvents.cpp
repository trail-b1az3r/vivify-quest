#include "VivifyRuntimeInternal.hpp"
#include "VivifyComponents.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include <ctime>

namespace Vivify {

rapidjson::Value const* Runtime::GetEventJson(CustomJSONData::CustomEventData* customEventData) const {
  if (customEventData->customData == nullptr || !customEventData->customData->value.has_value()) {
    return nullptr;
  }
  return &customEventData->customData->value.value().get();
}

std::optional<PointDefinitionW> Runtime::MakePointDefinition(rapidjson::Value const& object,
                                                             std::string_view key,
                                                             Tracks::ffi::WrapBaseValueType type) {
  auto* value = ReadValuePtr(object, key);
  if (value == nullptr) {
    return std::nullopt;
  }
  if (!value->IsArray() && !value->IsString()) {
    return std::nullopt;
  }
  if (_beatmapAD != nullptr) {
    return _beatmapAD->getPointDefinition(object, key, type);
  }
  if (!value->IsArray()) {
    return std::nullopt;
  }
  return PointDefinitionW(*value, type, _fallbackBeatmapAD.GetBaseProviderContext());
}

std::vector<TrackW> Runtime::ReadTracks(rapidjson::Value const& object, bool v2) {
  if (_beatmapAD == nullptr) {
    return {};
  }
  auto trackKey = v2 ? TracksAD::Constants::V2_TRACK : TracksAD::Constants::TRACK;
  auto tracks = NEJSON::ReadOptionalTracks(object, trackKey, *_beatmapAD);
  if (!tracks.has_value()) {
    return {};
  }
  return {tracks->begin(), tracks->end()};
}

CustomJSONData::CustomBeatmapData* Runtime::GetCustomBeatmapData(GlobalNamespace::BeatmapCallbacksController* callbackController) {
  if (callbackController == nullptr) return nullptr;
  try {
    if (callbackController->_beatmapData == nullptr) return nullptr;
    auto* result = il2cpp_utils::try_cast<CustomJSONData::CustomBeatmapData>(
                       callbackController->_beatmapData)
                       .value_or(nullptr);
    return result;
  } catch (std::exception const& ex) {
  } catch (...) {
  }
  return nullptr;
}

bool Runtime::EnsureBeatmapPrepared(GlobalNamespace::BeatmapCallbacksController* callbackController, float triggerTime) {
  if (_isResetting) return false; // R101F: callbacks cannot prepare during retirement.
  auto* customBeatmapData = GetCustomBeatmapData(callbackController);
  if (customBeatmapData == nullptr) return false;
  // BeatmapData and CustomEventData objects can be reused by Beat Saber when the
  // same chart is started again (normal replay, a different practice timeline,
  // or another run of the same difficulty). The callback controller is the
  // gameplay-session identity. Treat the beatmap as already prepared only
  // while both the data and controller still belong to the active generation.
  if (_currentBeatmapData == customBeatmapData &&
      _lifecycle.IsActive() && !_isResetting &&
      _beatmapCallbacksController == callbackController) {
    return true;
  }

  // Beat Saber can swap only the managed CustomBeatmapData wrapper late in a
  // song while retaining the SAME callback controller. That is the one case
  // where rebinding without a destructive catch-up replay is correct.
  //
  // Do not infer equivalence from shared CustomEventData pointers across
  // different callback controllers. Aether reuses those chart objects across
  // runs; the old heuristic therefore attached a new gameplay session to the
  // retired previous generation and the second run could crash natively.
  bool sameLiveBeatmap =
      _lifecycle.IsActive() && !_isResetting &&
      _beatmapCallbacksController == callbackController;

  if (sameLiveBeatmap) {
    auto* oldCustomData = _currentBeatmapData != nullptr ? _currentBeatmapData->customData : nullptr;
    _currentBeatmapData = customBeatmapData;
    _beatmapCallbacksController = callbackController;
    if (customBeatmapData->customData != nullptr && customBeatmapData->customData != oldCustomData) {
      try {
        TracksAD::readBeatmapDataAD(customBeatmapData);
        _beatmapAD = &TracksAD::getBeatmapAD(customBeatmapData->customData);
      } catch (...) {
        // A wrapper-only rebind must never become a destructive gameplay reset.
      }
    }
    (void)0;
    return true;
  }

  PrepareBeatmap(customBeatmapData, triggerTime, callbackController);
  return _currentBeatmapData == customBeatmapData &&
         _lifecycle.IsActive() && !_isResetting &&
         _beatmapCallbacksController == callbackController;
}

void Runtime::PrepareBeatmap(
    CustomJSONData::CustomBeatmapData* beatmapData, float triggerTime,
    GlobalNamespace::BeatmapCallbacksController* callbackController) {
  if (beatmapData == nullptr || _isResetting) return;
  auto deferFlux = [&]() {
    if (UsingPcConversion() || LegacyMaps::Key(_selectedLevelPath)!="bs:43999" ||
        static_cast<int>(UnityEngine::Time::get_frameCount()) >= _fluxRebuildNotBeforeFrame) return false;
    if (callbackController != nullptr) {
      _beatmapCallbacksController = callbackController;
      _nextBeatmapPrepareProbeFrame = _fluxRebuildNotBeforeFrame;
    }
    return true;
  };
  if (deferFlux()) return;
  // Keep menu-started embedded video decoders alive across a normal menu ->
  // gameplay handoff. If a DIFFERENT BeatmapCallbacksController arrives while
  // old beatmap state is still present, that is a new gameplay session whose
  // previous scene may already be dead. Retire that stale session pointer-free
  // instead of running GameplayPreparation cleanup against old scene objects.
  bool const stalePreviousSession =
      _currentBeatmapData != nullptr && _beatmapCallbacksController != nullptr &&
      _beatmapCallbacksController != callbackController;
  ResetRuntime(stalePreviousSession ? ResetMode::LateSceneTransition
                                    : ResetMode::GameplayPreparation);

  // A reset can be deferred if the previous camera is still unwinding its
  // image-effect callback. Never start the next gameplay generation on top of
  // that retiring session. Once Update finishes the pending reset,
  // Update()/the next callback will prepare this beatmap again from a clean
  // Dormant lifecycle.
  if (_isResetting || _pendingResetMode.has_value() ||
      _lifecycle.RenderDepth() != 0 ||
      _lifecycle.Phase() != RuntimePhase::Dormant) {
    return;
  }

  if (deferFlux()) return;
  _preparingGeneration = _lifecycle.BeginPreparation();
  SetSongPlaying(true);
  _currentBeatmapData = beatmapData;
  _beatmapCallbacksController = callbackController;
  // Queue beat-0 screen/blit work only until the first real XR render
  // descriptor is available. Do not add map-specific frame delays.
  _postProcessingReadyFrame = IsQuestXrRuntime()
                                  ? static_cast<int>(UnityEngine::Time::get_frameCount())
                                  : -1;
  _beatmapAD = nullptr;
  _audioTimeSyncController = UnityEngine::Object::FindObjectOfType<GlobalNamespace::AudioTimeSyncController*>();
  if (beatmapData->customData != nullptr) {
    try {
      TracksAD::readBeatmapDataAD(beatmapData);
      _beatmapAD = &TracksAD::getBeatmapAD(beatmapData->customData);
    } catch (std::exception const& ex) {
      (void)0;
    }
  }
  (void)0;

  try {
    LoadMainBundle();
    if(HasNativeResolvedGrabCandidate()) {
      (void)0;
      RefreshResolvedGrabTarget(UnityEngine::Camera::get_main().unsafePtr());
    }
    DisableRealtimeShadowsForLevel();


    // Resolve Blit materials after the bundle cache is ready. Scene material
    // animations may run on the audible clock, but post-processing materials
    // must stay on the callback clock so their animation endpoints and Blit
    // lifetimes cannot drift apart. Resolve to pointers so full-path/filename
    // aliases are classified as the same material.
    _blitMaterials.clear();
    for (auto* eventData : beatmapData->customEventDatas) {
      if (eventData == nullptr || eventData->type != kBlitEvent) continue;
      auto* eventJson = GetEventJson(eventData);
      if (eventJson == nullptr) continue;
      if (auto eventAsset = ReadStringView(*eventJson, "asset"); eventAsset.has_value()) {
        if (auto* blitMaterial = GetAssetAs<UnityEngine::Material>(*eventAsset);
            IsAlive(blitMaterial)) {
          _blitMaterials.emplace(blitMaterial);
        }
      }
    }

    PreloadInstantiatePrefabs();
    ApplyMissedVivifyEvents(triggerTime);
    _lastSongTime = CurrentSongTime();
  } catch (std::exception const& ex) {
    (void)ex;
    _preparingGeneration = 0;
    ResetRuntime(ResetMode::LateSceneTransition);
    return;
  } catch (...) {
    (void)0;
    _preparingGeneration = 0;
    ResetRuntime(ResetMode::LateSceneTransition);
    return;
  }
  if (!_lifecycle.Activate(_preparingGeneration)) {
    (void)0;
    ResetRuntime(ResetMode::LateSceneTransition);
    return;
  }
  _preparingGeneration = 0;
  if(AllowPersonalCategory(true))RefreshActiveNoteVisuals({});
  if(AllowPersonalCategory(false)&&!_personalAssignments.empty()){
    int frame=static_cast<int>(UnityEngine::Time::get_frameCount());
    _deferredSaberVisualsUntilFrame=frame+8;_saberVisualRetryUntilFrame=frame+300;
  }
  RefreshCameraComponents(true);
  (void)0;
}

void Runtime::DispatchEvent(std::string_view type, CustomJSONData::CustomEventData* customEventData,
                            rapidjson::Value const& json) {

  float const eventTime = customEventData != nullptr ? customEventData->time : -1.0f;
  try {
    if (type == kInstantiatePrefabEvent) {
      InstantiatePrefab(customEventData, json);
    } else if (type == kDestroyObjectEvent) {
      DestroyObjects(json);
    } else if (type == kSetMaterialPropertyEvent) {
      HandleSetMaterialProperty(customEventData, json);
    } else if (type == kSetAnimatorPropertyEvent) {
      SeparateEye::InvalidateNativeProof();
      HandleSetAnimatorProperty(customEventData, json);
    } else if (type == kSetGlobalPropertyEvent) {
      HandleSetGlobalProperty(customEventData, json);
    } else if (type == kBlitEvent) {
      HandleBlit(customEventData, json);
    } else if (type == kCreateCameraEvent) {
      HandleCreateCamera(json);
    } else if (type == kCreateScreenTextureEvent) {
      HandleCreateScreenTexture(json);
    } else if (type == kSetCameraPropertyEvent) {
      HandleSetCameraProperty(json);
    } else if (type == kSetRenderingSettingsEvent) {
      HandleSetRenderingSettings(customEventData, json);
    } else if (type == kAssignObjectPrefabEvent) {
      HandleAssignObjectPrefab(customEventData, json);
    }
  } catch (std::exception const& ex) {
    (void)0;
  } catch (...) {
    (void)0;
  }
}

bool Runtime::QueueStartupPostProcessingEvent(
    std::string_view type,
    CustomJSONData::CustomEventData* customEventData) {
  if (!IsQuestXrRuntime() || customEventData == nullptr ||
      (type != kCreateScreenTextureEvent && type != kBlitEvent)) {
    return false;
  }
  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  if (_postProcessingReadyFrame < frame) return false;

  _deferredStartupPostProcessingEvents.emplace_back(customEventData);
  (void)0;
  return true;
}

void Runtime::UpdateStartupPostProcessingEvents() {
  if (_deferredStartupPostProcessingEvents.empty()) return;

  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  if (frame < _postProcessingReadyFrame) return;

  // Quest renders the gameplay camera into a stereo texture array. Do not
  // allocate a beat-0 screen texture from Camera.pixelWidth/pixelHeight before
  // OnRenderImage has exposed the real XR descriptor (dimensions, array depth,
  // graphics format and VR usage). RefreshCameraApplier keeps the callback
  // enabled while this startup queue is pending.
  if (!_hasMainDescriptor) {
    return;
  }

  // Preserve chart order (screen texture before its blit), while avoiding a
  // long visible gap at song start.  Beat-0 chains are normally only a few
  // declarations/passes; cap the work per frame so a malformed map cannot
  // turn this into an unbounded allocation burst.
  constexpr int kMaxStartupEventsPerFrame = 8;
  int dispatched = 0;
  while (!_deferredStartupPostProcessingEvents.empty() &&
         dispatched < kMaxStartupEventsPerFrame) {
    auto* customEventData = _deferredStartupPostProcessingEvents.front();
    _deferredStartupPostProcessingEvents.erase(_deferredStartupPostProcessingEvents.begin());
    if (customEventData == nullptr) continue;
    auto* json = GetEventJson(customEventData);
    if (json == nullptr) continue;
    DispatchEvent(customEventData->type, customEventData, *json);
    ++dispatched;
  }

  _postProcessingReadyFrame =
      _deferredStartupPostProcessingEvents.empty() ? -1 : frame + 1;
  (void)0;
}

void Runtime::HandleCustomEvent(GlobalNamespace::BeatmapCallbacksController* callbackController,
                                CustomJSONData::CustomEventData* customEventData) {
  if (callbackController == nullptr || customEventData == nullptr) return;

  if (!_selectedMapHasVivifyRequirement) return;

  // This is intentionally checked before map preparation. It prevents the
  // asset loader, prefabs, cameras and command buffers from executing on Quest
  // while preserving ordinary Beat Saber gameplay for the chart.
  if (GetQuestCompatibilityMode()) {
    return;
  }

  // Synapse can deliberately start a LAN event without a downloaded Android
  // bundle after its bounded fallback timeout. Do not partially execute camera
  // and texture events in that state: desktop-authored events without their
  // matching assets are a common source of black/frozen Quest frames.
  if (_mainBundle == nullptr || !UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
    return;
  }

  float prepareThrough = customEventData->time;
  float const currentSongTime = CurrentSongTime();
  if (std::isfinite(currentSongTime)) {
    prepareThrough = std::max(prepareThrough, currentSongTime);
  }
  if (!EnsureBeatmapPrepared(callbackController, prepareThrough)) return;
  std::string_view type = customEventData->type;
  if (!IsVivifyEvent(type)) return;

  if (_catchUpAppliedCustomEvents.erase(customEventData) > 0) return;
  if (QueueStartupPostProcessingEvent(type, customEventData)) return;
  auto* json = GetEventJson(customEventData);
  if (json == nullptr) return;
  (void)0;
  DispatchEvent(type, customEventData, *json);
}

void Runtime::ApplyMissedVivifyEvents(float upToTime) {
  if (_currentBeatmapData == nullptr) return;
  _catchUpAppliedCustomEvents.clear();
  // Reconstruct only the InstantiatePrefab events that are still alive at the
  // requested practice/seek time. Replaying every historical instantiate and
  // destroy in one frame creates a large transient allocation burst on Quest.
  std::unordered_map<std::string, CustomJSONData::CustomEventData*> livePrefabEvents;
  std::unordered_set<CustomJSONData::CustomEventData*> anonymousPrefabEvents;
  bool const fluxSeek = !UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999";
  std::unordered_map<std::string, CustomJSONData::CustomEventData*> liveTextureEvents;
  for (auto* customEventData : _currentBeatmapData->customEventDatas) {
    if (customEventData == nullptr || customEventData->time > upToTime) continue;
    std::string_view type = customEventData->type;
    auto* json = GetEventJson(customEventData);
    if (json == nullptr) continue;

    if (type == kInstantiatePrefabEvent) {
      if (auto id = ReadStringView(*json, "id"); id.has_value()) {
        livePrefabEvents[std::string(*id)] = customEventData;
      } else {
        anonymousPrefabEvents.emplace(customEventData);
      }
    } else if (fluxSeek && type == kCreateScreenTextureEvent) {
      if (auto id = ReadStringView(*json, "id"))
        liveTextureEvents.try_emplace(std::string(*id), customEventData);
    } else if (type == kDestroyObjectEvent) {
      for (auto const& id : ReadStringListOrSingle(*json, "id")) {
        livePrefabEvents.erase(id);
        liveTextureEvents.erase(id);
      }
    }
  }

  auto shouldReplayPrefab = [&](CustomJSONData::CustomEventData* eventData,
                                rapidjson::Value const& json) {
    if (auto id = ReadStringView(json, "id"); id.has_value()) {
      auto found = livePrefabEvents.find(std::string(*id));
      return found != livePrefabEvents.end() && found->second == eventData;
    }
    return anonymousPrefabEvents.contains(eventData);
  };

  int applied = 0;
  int skippedHistoricalPrefabs = 0;
  int skippedHistoricalSingleFrameBlits = 0;
  for (auto* customEventData : _currentBeatmapData->customEventDatas) {
    if (customEventData == nullptr) continue;
    if (customEventData->time > upToTime) continue;
    std::string_view type = customEventData->type;
    if (!IsVivifyEvent(type)) continue;

    // Mark every historical event as consumed so BeatmapCallbacks cannot
    // deliver it a second time after the catch-up pass.
    _catchUpAppliedCustomEvents.emplace(customEventData);

    auto* json = GetEventJson(customEventData);
    if (json == nullptr) continue;

    if (type == kInstantiatePrefabEvent &&
        !shouldReplayPrefab(customEventData, *json)) {
      skippedHistoricalPrefabs++;
      continue;
    }

    // A destroyed screen texture has no persistent camera property state.
    // Do not allocate it just to destroy it during the same Flux catch-up.
    if (fluxSeek && type == kCreateScreenTextureEvent) {
      if (auto id = ReadStringView(*json, "id")) {
        auto found = liveTextureEvents.find(std::string(*id));
        if (found == liveTextureEvents.end() || found->second != customEventData) continue;
      }
    }

    // A zero-duration Blit is defined by desktop Vivify as a one-render-frame
    // effect.  Replaying every old one during a practice seek stacks unrelated
    // fullscreen materials in the same Quest frame and can submit already
    // obsolete GPU work.  Stateful events still replay below; only an
    // instantaneous Blit whose authored frame has passed is discarded.
    if (type == kBlitEvent &&
        customEventData->time + 0.01f < upToTime &&
        ReadFloat(*json, "duration").value_or(0.0f) == 0.0f) {
      skippedHistoricalSingleFrameBlits++;
      continue;
    }

    // At a normal beat-0 start, use the short XR-descriptor-aware startup
    // queue.  At a later seek time, dispatch historical post-processing state
    // now so expired effects are discarded immediately instead of rebuilding
    // a visible fullscreen gap.
    bool const atStartBoundary =
        std::fabs(customEventData->time - upToTime) < 0.01f;
    if (atStartBoundary &&
        QueueStartupPostProcessingEvent(type, customEventData)) {
      applied++;
      continue;
    }

    (void)0;
    DispatchEvent(type, customEventData, *json);
    applied++;
  }
  (void)0;
}

}
