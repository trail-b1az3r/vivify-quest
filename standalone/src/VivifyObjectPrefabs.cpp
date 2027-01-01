#include "Unity/XR/Oculus/Utils.hpp"
#include "custom-types/shared/delegate.hpp"
#include "UnityEngine/Rendering/ReflectionProbeRefreshMode.hpp"
#include "VivifyFluxR100Policy.hpp"
#include "VivifyParticleApi.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifyGrabLifecycle.hpp"
#include "VivifyInstancingR121.hpp"
#include <fstream>
#include <map>
#include <set>
#include "VivifyLoweredGeometry.hpp"
#include "GlobalNamespace/PyramidBloomMainEffectSO.hpp"
#include "GlobalNamespace/MainEffectController.hpp"
#include "GlobalNamespace/BoolSO.hpp"
#include "GlobalNamespace/Mirror.hpp"
#include "System/Delegate.hpp"
#include "VivifyRuntimeInternal.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include "VivifyFluxBloomPolicy.hpp"
#include "VivifyMapSettings.hpp"
#include "VivifyMapSettingsPolicy.hpp"
#include "VivifyFinalEffects.hpp"
#include "VivifyPersonalNoteVariants.hpp"
#include "VivifyBorrowedModelPolicy.hpp"
#include "VivifyYouNotePolicy.hpp"
#include "UnityEngine/Bounds.hpp"
#include "UnityEngine/Mesh.hpp"
#include "UnityEngine/MeshFilter.hpp"
#include "UnityEngine/MeshTopology.hpp"
#include "UnityEngine/Vector2.hpp"
#if __has_include("UnityEngine/Rendering/VertexAttribute.hpp")
#include "UnityEngine/Rendering/VertexAttribute.hpp"
#define VIVIFY_HAS_VERTEX_ATTRIBUTE_BINDING 1
#endif
#include <limits>
#include "VivifyComponents.hpp"
#include "UnityEngine/Rendering/ReflectionProbeTimeSlicingMode.hpp"
#include "UnityEngine/ReflectionProbe.hpp"
#include "UnityEngine/Rendering/ReflectionProbeUsage.hpp"
#include "UnityEngine/Rendering/ReflectionProbeMode.hpp"
#include "beatsaber-hook/shared/utils/il2cpp-utils-methods.hpp"
#include "UnityEngine/StereoTargetEyeMask.hpp"
#include "UnityEngine/AnimatorCullingMode.hpp"
#include "UnityEngine/ParticleSystemRenderer.hpp"
#include "UnityEngine/MeshRenderer.hpp"
#include "UnityEngine/SkinnedMeshRenderer.hpp"
#include "UnityEngine/ParticleSystemStopBehavior.hpp"
#include "GlobalNamespace/ColorNoteVisuals.hpp"
#include <bit>

namespace Vivify {

namespace {
constexpr std::uint64_t kFingerprintOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFingerprintPrime = 1099511628211ULL;

void FingerprintBytes(std::uint64_t& hash, void const* data, std::size_t size) {
  auto const* bytes = static_cast<unsigned char const*>(data);
  for (std::size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= kFingerprintPrime;
  }
}

int CullOffscreenAnimators(UnityEngine::GameObject* root) {
  if (!GetOffscreenCulling() || !IsManagedAlive(root)) return 0;
  int culled = 0;
  auto animators = root->GetComponentsInChildren<UnityEngine::Animator*>(true);
  for (int i = 0; i < animators.size(); i++) {
    auto* animator = animators[i];
    if (!IsManagedAlive(animator)) continue;
    if (animator->get_cullingMode() != UnityEngine::AnimatorCullingMode::AlwaysAnimate) continue;
    auto renderers = animator->GetComponentsInChildren<UnityEngine::Renderer*>(true);
    if (renderers.size() == 0) continue;
    animator->set_cullingMode(UnityEngine::AnimatorCullingMode::CullUpdateTransforms);
    culled++;
  }
  return culled;
}

// Cameras a map's prefab brings to render into a texture (0.15.1): Through
// The Screen's in-world screens, mirrors, shadow and light-mesh cameras. In
// the editor and on PC they are set to "Both" eyes, and there a camera with a
// target texture renders that texture. On the Quest's XR rendering a camera
// with a stereo target eye is an eye camera: it drew into the headset view
// instead, at its texture's size, and the map became "a tiny square" in the
// corner while its screens stayed empty. Such a camera now targets no eye, so
// it renders into its texture once per frame, as it does on PC.
int MakeTextureCamerasSingleView(UnityEngine::GameObject* root) {
  if (!IsManagedAlive(root)) return 0;
  int changed = 0;
  auto cameras = root->GetComponentsInChildren<UnityEngine::Camera*>(true);
  for (int i = 0; i < cameras.size(); i++) {
    auto* camera = cameras[i];
    if (!IsManagedAlive(camera)) continue;
    auto* target = camera->get_targetTexture().unsafePtr();
    if (!IsManagedAlive(target)) continue;
    // Single-view twins of the map's shaders while it renders (0.15.3).
    auto cameraGameObject = camera->get_gameObject();
    if (IsManagedAlive(cameraGameObject.unsafePtr())) {
      auto* guard = cameraGameObject->GetComponent<Vivify::SingleViewCameraShaders*>();
      if (!IsManagedAlive(guard)) guard = cameraGameObject->AddComponent<Vivify::SingleViewCameraShaders*>();
      if (IsManagedAlive(guard)) guard->protectAuthoredBindings = true;
    }
    changed++;
    if (camera->get_stereoTargetEye() == UnityEngine::StereoTargetEyeMask::None) continue;
    camera->set_stereoTargetEye(UnityEngine::StereoTargetEyeMask::None);
  }
  return changed;
}


}

template <class T>
void FingerprintValue(std::uint64_t& hash, T const& value) {
  FingerprintBytes(hash, &value, sizeof(value));
}

void FingerprintString(std::uint64_t& hash, std::string const& value) {
  std::uint64_t const length = value.size();
  FingerprintValue(hash, length);
  FingerprintBytes(hash, value.data(), value.size());
}

void FingerprintOptionalFloat(std::uint64_t& hash, std::optional<float> const& value) {
  bool const present = value.has_value();
  FingerprintValue(hash, present);
  if (present) {
    auto const bits = std::bit_cast<std::uint32_t>(*value);
    FingerprintValue(hash, bits);
  }
}

void FingerprintOptionalInt(std::uint64_t& hash, std::optional<int> const& value) {
  bool const present = value.has_value();
  FingerprintValue(hash, present);
  if (present) FingerprintValue(hash, *value);
}

void FingerprintOptionalVector(std::uint64_t& hash,
                               std::optional<UnityEngine::Vector3> const& value) {
  bool const present = value.has_value();
  FingerprintValue(hash, present);
  if (!present) return;
  auto const x = std::bit_cast<std::uint32_t>(value->x);
  auto const y = std::bit_cast<std::uint32_t>(value->y);
  auto const z = std::bit_cast<std::uint32_t>(value->z);
  FingerprintValue(hash, x);
  FingerprintValue(hash, y);
  FingerprintValue(hash, z);
}

UnityEngine::Transform* SaberReplacementParent(GlobalNamespace::Saber* saber,
                                               GlobalNamespace::SaberModelController* smc,
                                               UnityEngine::Transform* fallback) {
  if (IsManagedAlive(saber)) {
    auto* saberTransform = saber->get_transform().unsafePtr();
    if (IsManagedAlive(saberTransform)) return saberTransform;
  }
  if (IsManagedAlive(smc)) {
    auto* smcTransform = smc->get_transform().unsafePtr();
    if (IsManagedAlive(smcTransform)) return smcTransform;
  }
  return IsManagedAlive(fallback) ? fallback : nullptr;
}

UnityEngine::Transform* SaberVisualRoot(GlobalNamespace::SaberModelController* smc,
                                       UnityEngine::Transform* fallback,
                                       UnityEngine::Transform* replacementParent) {
  // Desktop Vivify captures the original/custom-saber renderers from
  // SaberModelController.transform.parent. That root can contain a custom
  // saber model/trail as a sibling of Beat Saber's stock model, so using only
  // saber->transform here misses exactly the objects we need to hide/restore.
  if (IsManagedAlive(smc)) {
    auto* smcTransform = smc->get_transform().unsafePtr();
    if (IsManagedAlive(smcTransform)) {
      auto* parent = smcTransform->get_parent().unsafePtr();
      if (IsManagedAlive(parent)) return parent;
    }
  }
  if (IsManagedAlive(fallback)) return fallback;
  return IsManagedAlive(replacementParent) ? replacementParent : nullptr;
}

bool RefreshSaberRoots(ActiveSaberVisual& target) {
  if (!IsManagedAlive(target.controller) || !IsManagedAlive(target.saber)) return false;
  auto* replacementParent = SaberReplacementParent(
      target.saber, target.controller, target.replacementParent);
  auto* visualRoot = SaberVisualRoot(
      target.controller, target.visualRoot, replacementParent);
  if (!IsManagedAlive(replacementParent) || !IsManagedAlive(visualRoot)) return false;
  target.replacementParent = replacementParent;
  target.visualRoot = visualRoot;
  return true;
}

// Keep the following Runtime member definitions inside namespace Vivify.

bool Runtime::AllowPersonalCategory(bool notes){
  if(_personalModelSession)return true;
  if(!_currentBeatmapData||_personalAssignments.empty()||_personalRequested!=EffectivePersonalModelSelections()||IsInMultiplayerGameplay()||ShouldDisableVisualsForMultiplayer())return false;
  // A deliberately saved destination profile can replace that map's own category.
  // Empty/unavailable categories retain the authored assignments, never erase them.
  if(HasPersonalModelOverride(_selectedLevelPath)){
    return std::any_of(_personalAssignments.begin(),_personalAssignments.end(),[notes](auto const& a){return notes?a.objectType=="colorNotes"&&(a.kind==AssignedPrefabKind::Object||a.kind==AssignedPrefabKind::AnyDirectionObject):a.objectType=="saber"&&a.kind==AssignedPrefabKind::Object;});
  }
  if(_personalPolicyChart!=_currentBeatmapData){
    _personalPolicyChart=_currentBeatmapData;_personalChartNotes=false;_personalChartSabers=false;
    for(auto* event:_currentBeatmapData->customEventDatas){
      if(!event||event->type!=kAssignObjectPrefabEvent)continue;
      auto* json=GetEventJson(event);if(!json||!json->IsObject()){_personalChartNotes=_personalChartSabers=true;break;}
      auto meaningful=[&](char const* key){auto it=json->FindMember(key);if(it==json->MemberEnd()||it->value.IsNull())return false;
        return it->value.IsObject()?it->value.MemberCount()!=0:it->value.IsArray()?it->value.Size()!=0:true;};
      if(meaningful("saber"))_personalChartSabers=true;
      for(auto key:{"colorNotes","bombNotes","burstSliders","burstSliderElements"})if(meaningful(key))_personalChartNotes=true;
      if(_personalChartNotes&&_personalChartSabers)break;
    }
  }
  return notes?!_personalChartNotes:!_personalChartSabers;
}

static bool HasYouLiteralTrack(GlobalNamespace::NoteData* note, std::string_view wanted) {
  auto* custom=note?il2cpp_utils::try_cast<CustomJSONData::CustomNoteData>(note).value_or(nullptr):nullptr;
  if(!custom||!custom->customData||!custom->customData->value.has_value())return false;
  auto const& raw=custom->customData->value.value().get();
  if(!raw.IsObject())return false;
  auto const* tracks=ReadValuePtr(raw,"track");if(!tracks)tracks=ReadValuePtr(raw,"_track");
  if(!tracks)return false;
  if(tracks->IsString())return wanted==tracks->GetString();
  if(tracks->IsArray())for(auto const& track:tracks->GetArray())if(track.IsString()&&wanted==track.GetString())return true;
  return false;
}
std::vector<AssignedPrefabInfo*> Runtime::FindAssignedPrefabs(std::string_view objectType,
                                                              GlobalNamespace::NoteData* noteData,
                                                              AssignedPrefabKind kind) {
  bool chartFake=false;
  if(auto* custom=noteData?il2cpp_utils::try_cast<CustomJSONData::CustomNoteData>(noteData).value_or(nullptr):nullptr;
      custom&&custom->customData&&custom->customData->value.has_value()) {
    auto const& raw=custom->customData->value.value().get();
    if(raw.IsObject())for(auto key:{"fake","_fake"})if(auto const* value=ReadValuePtr(raw,key);value&&value->IsBool()&&value->GetBool())chartFake=true;
  }
  if(!chartFake&&AllowPersonalCategory(true)){
    std::vector<AssignedPrefabInfo*> result;int side=-1;
    if(noteData&&objectType!="bombNotes"){auto c=noteData->get_colorType().value__;if(c==GlobalNamespace::ColorType::ColorA.value__)side=0;else if(c==GlobalNamespace::ColorType::ColorB.value__)side=1;}
    auto collect=[&](std::string_view object,AssignedPrefabKind wanted){
      for(auto& a:_personalAssignments)if(a.objectType==object&&a.kind==wanted&&(!a.personalNoteSide||*a.personalNoteSide==side))result.push_back(&a);
    };
    auto personalObject=objectType;
    auto personalKind=kind;
    if(noteData&&objectType=="colorNotes"){
      auto gameplay=noteData->get_gameplayType().value__,scoring=noteData->get_scoringType().value__;
      if(PersonalNoteVariants::IsChainHead(gameplay,scoring)){personalObject="burstSliders";if(kind!=AssignedPrefabKind::Debris)personalKind=AssignedPrefabKind::Object;}
      else if(PersonalNoteVariants::IsChainLink(gameplay,scoring)){personalObject="burstSliderElements";if(kind!=AssignedPrefabKind::Debris)personalKind=AssignedPrefabKind::Object;}
    }
    collect(personalObject,personalKind);
    if(result.empty() && side>=0 && personalKind!=AssignedPrefabKind::Trail) {
      for(auto const& query:PersonalNoteVariants::Fallbacks(personalObject,personalKind==AssignedPrefabKind::AnyDirectionObject)) {
        if(query.object.empty())break;
        auto wanted=kind==AssignedPrefabKind::Debris?kind:(query.dot?AssignedPrefabKind::AnyDirectionObject:AssignedPrefabKind::Object);
        collect(query.object,wanted);
        if(!result.empty())break;
      }
    }
    if(!result.empty()||!HasPersonalModelOverride(_selectedLevelPath))return result;
  }
  // A chart-authored chain head can use the normal note controller too.
  // Use the already-tested scoring-type classifier for You's outro only.
  if(UsingPcConversion()&&LegacyMaps::Key(_selectedLevelPath)=="bs:43a1f"&&noteData&&objectType=="colorNotes"&&kind!=AssignedPrefabKind::Debris){
    auto gameplay=noteData->get_gameplayType().value__,scoring=noteData->get_scoringType().value__;
    if(PersonalNoteVariants::IsChainHead(gameplay,scoring)&&(HasYouLiteralTrack(noteData,"outroNote")||YouNotes::AtBeat(noteData->get_beat(),"burstSliders",false))){objectType="burstSliders";kind=AssignedPrefabKind::Object;}
    else if(PersonalNoteVariants::IsChainLink(gameplay,scoring)&&(HasYouLiteralTrack(noteData,"outroNote")||YouNotes::AtBeat(noteData->get_beat(),"burstSliderElements",false))){objectType="burstSliderElements";kind=AssignedPrefabKind::Object;}
  }
  if (_assignedPrefabLookupDirty) RebuildAssignedPrefabLookup();

  std::vector<AssignedPrefabInfo*> result;
  auto objectIt = _assignedPrefabLookup.find(std::string(objectType));
  // Both supplied You difficulties author one immutable beat-zero assignment
  // per base track. For portal/outro, prefer the literal chart track when
  // TrackW lookup loses the matching assignment. Keep additive cameras intact.
  bool const youBase=UsingPcConversion()&&LegacyMaps::Key(_selectedLevelPath)=="bs:43a1f"&&
      (objectType=="colorNotes"||objectType=="burstSliders"||objectType=="burstSliderElements")&&
      (kind==AssignedPrefabKind::Object||kind==AssignedPrefabKind::AnyDirectionObject);
  if (objectIt == _assignedPrefabLookup.end() && !youBase) return result;
  auto const kindIndex = static_cast<std::size_t>(kind);
  if (kindIndex >= 4) return result;
  static const AssignedPrefabLookupBucket emptyBucket;
  auto const& bucket = objectIt==_assignedPrefabLookup.end()?emptyBucket:objectIt->second[kindIndex];
  result.insert(result.end(), bucket.withoutTracks.begin(), bucket.withoutTracks.end());

  if (noteData != nullptr) {
    auto* customNoteData = il2cpp_utils::try_cast<CustomJSONData::CustomNoteData>(noteData).value_or(nullptr);
    if (customNoteData != nullptr && customNoteData->customData != nullptr) {
      auto appendMatches = [&](auto const& noteTracks) {
        for (auto const& noteTrack : noteTracks) {
          if (auto found = bucket.byTrack.find(noteTrack); found != bucket.byTrack.end()) {
            result.insert(result.end(), found->second.begin(), found->second.end());
          }
        }
      };

      auto& ad = TracksAD::getAD(customNoteData->customData);
      appendMatches(ad.tracks);
      if (ad.tracks.empty() && customNoteData->customData->value.has_value()) {
        bool const v2 = _currentBeatmapData != nullptr && _currentBeatmapData->v2orEarlier;
        auto parsedTracks = ReadTracks(customNoteData->customData->value.value().get(), v2);
        appendMatches(parsedTracks);
      }
    }
  }

  if(youBase && noteData) {
    // Raw track data can be absent on generated chain elements. Resolve the
    // authored track against the same TrackW identity used by the assignment.
    auto hasTrack=[&](char const* literal){
      if(HasYouLiteralTrack(noteData,literal))return true;
      rapidjson::Document json;json.SetObject();auto& alloc=json.GetAllocator();
      rapidjson::Value value;value.SetString(literal,alloc);json.AddMember("track",value,alloc);
      auto tracks=ReadTracks(json,false);return !tracks.empty()&&NoteMatchesTracks(tracks,noteData);
    };
    // Literal chart identity wins over runtime track lookup; only consult
    // generated track identities if no authored base track was retained.
    bool drop=HasYouLiteralTrack(noteData,"dropNote"),outro=HasYouLiteralTrack(noteData,"outroNote");
    bool other=HasYouLiteralTrack(noteData,"introNote")||HasYouLiteralTrack(noteData,"ambientNote");
    if(!drop&&!outro&&!other){
      drop=hasTrack("dropNote");outro=hasTrack("outroNote");other=hasTrack("introNote")||hasTrack("ambientNote");
      // Some generated burst-slider elements lose customData entirely. For
      // these two known charts, fall back to their exact authored note beats.
      if(!drop&&!outro&&!other){drop=YouNotes::AtBeat(noteData->get_beat(),objectType,true);outro=YouNotes::AtBeat(noteData->get_beat(),objectType,false);}
    }
    auto expected=YouNotes::Asset(drop,outro,other,objectType);
    if(!expected.empty()) {
      auto active=std::find_if(_assignedPrefabs.begin(),_assignedPrefabs.end(),[&](auto const& a){return a.objectType==objectType&&a.kind==AssignedPrefabKind::Object&&!a.additive&&NormalizeAssetKey(a.asset)==expected;});
      static auto fallback=[] {
        std::array<AssignedPrefabInfo,4> entries;
        std::array<std::string_view,4> assets{YouNotes::Portal,YouNotes::Glass,YouNotes::Chain,YouNotes::Link};
        std::array<std::string_view,4> objects{"colorNotes","colorNotes","burstSliders","burstSliderElements"};
        for(size_t i=0;i<entries.size();++i){entries[i].asset=assets[i];entries[i].objectType=objects[i];entries[i].kind=AssignedPrefabKind::Object;}
        return entries;
      }();
      AssignedPrefabInfo* selected=active!=_assignedPrefabs.end()?&*active:nullptr;
      if(!selected&&IsManagedAlive(GetAssetAs<UnityEngine::GameObject>(expected))) {
        auto f=std::find_if(fallback.begin(),fallback.end(),[&](auto const& e){return e.asset==expected;});
        if(f!=fallback.end())selected=&*f;
      }
      if(selected) {
        result.erase(std::remove_if(result.begin(),result.end(),[](auto* a){return a&&!a->additive;}),result.end());
        result.push_back(selected);
      }
    }
  }
  // An assignment can name more than one track and a note can belong to more
  // than one of them. Collapse duplicate candidates and restore the original
  // assignment order. A recovered immutable base assignment can use separate storage.
  std::sort(result.begin(), result.end(), std::less<AssignedPrefabInfo*>{});
  result.erase(std::unique(result.begin(), result.end()), result.end());
  return result;
}

void Runtime::InvalidateAssignedPrefabLookup() {
  _assignedPrefabLookupDirty = true;
  _assignedPrefabLookup.clear();
}

void Runtime::RebuildAssignedPrefabLookup() {
  _assignedPrefabLookup.clear();
  for (auto& info : _assignedPrefabs) {
    auto const kindIndex = static_cast<std::size_t>(info.kind);
    auto& bucket = _assignedPrefabLookup[info.objectType][kindIndex];
    if (info.tracks.empty()) {
      bucket.withoutTracks.emplace_back(&info);
      continue;
    }
    for (auto const& track : info.tracks) {
      bucket.byTrack[track].emplace_back(&info);
    }
  }
  _assignedPrefabLookupDirty = false;
  (void)0;
}

std::vector<AssignedPrefabInfo*> Runtime::FindAssignedSaberPrefabs(int type) {
  std::vector<AssignedPrefabInfo*> result;
  bool usePersonal=AllowPersonalCategory(false)||HasRsihSaberOverride();
  if(usePersonal&&HasPersonalModelOverride(_selectedLevelPath))usePersonal=std::any_of(_personalAssignments.begin(),_personalAssignments.end(),[type](auto const& a){return a.objectType=="saber"&&a.kind==AssignedPrefabKind::Object&&a.saberType==type;});
  for (auto& info : (usePersonal ? _personalAssignments : _assignedPrefabs)) {
    if (info.objectType == "saber" && info.kind == AssignedPrefabKind::Object &&
        info.saberType.has_value() && info.saberType.value() == type) {
      result.emplace_back(&info);
    }
  }
  return result;
}

std::vector<AssignedPrefabInfo*> Runtime::FindAssignedSaberTrailPrefabs(int type) {
  std::vector<AssignedPrefabInfo*> result;
  bool usePersonal=AllowPersonalCategory(false)||HasRsihSaberOverride();
  if(usePersonal&&HasPersonalModelOverride(_selectedLevelPath))usePersonal=std::any_of(_personalAssignments.begin(),_personalAssignments.end(),[type](auto const& a){return a.objectType=="saber"&&a.kind==AssignedPrefabKind::Object&&a.saberType==type;});
  for (auto& info : (usePersonal ? _personalAssignments : _assignedPrefabs)) {
    if (info.objectType == "saber" && info.kind == AssignedPrefabKind::Trail &&
        info.saberType.has_value() && info.saberType.value() == type) {
      result.emplace_back(&info);
    }
  }
  return result;
}

std::vector<AssignedPrefabInfo*> Runtime::FindAssignedDebrisPrefabs(GlobalNamespace::NoteData* noteData) {
  if (noteData == nullptr) return {};
  auto gameplayType = noteData->get_gameplayType();
  if (gameplayType == GlobalNamespace::NoteData_GameplayType::Normal) {
    return FindAssignedPrefabs("colorNotes", noteData, AssignedPrefabKind::Debris);
  }
  if (gameplayType == GlobalNamespace::NoteData_GameplayType::BurstSliderHead) {
    return FindAssignedPrefabs("burstSliders", noteData, AssignedPrefabKind::Debris);
  }
  if (gameplayType == GlobalNamespace::NoteData_GameplayType::BurstSliderElement) {
    return FindAssignedPrefabs("burstSliderElements", noteData, AssignedPrefabKind::Debris);
  }
  return {};
}

bool Runtime::AssignmentMatchesTracks(AssignedPrefabInfo const& info, GlobalNamespace::NoteData* noteData) {
  if (info.tracks.empty()) return true;
  return NoteMatchesTracks(info.tracks, noteData);
}

bool Runtime::NoteMatchesTracks(std::vector<TrackW> const& tracks, GlobalNamespace::NoteData* noteData) {
  if (tracks.empty()) return true;
  if (noteData == nullptr) return false;
  auto* customNoteData = il2cpp_utils::try_cast<CustomJSONData::CustomNoteData>(noteData).value_or(nullptr);
  if (customNoteData == nullptr || customNoteData->customData == nullptr) return false;
  auto& ad = TracksAD::getAD(customNoteData->customData);

  auto matches = [&](auto const& noteTracks) {
    for (auto const& noteTrack : noteTracks) {
      for (auto const& assigned : tracks) {
        if (assigned == noteTrack) return true;
      }
    }
    return false;
  };
  if (matches(ad.tracks)) return true;

  if (ad.tracks.empty() && customNoteData->customData->value.has_value()) {
    bool const v2 = _currentBeatmapData != nullptr && _currentBeatmapData->v2orEarlier;
    auto parsedTracks = ReadTracks(customNoteData->customData->value.value().get(), v2);
    if (matches(parsedTracks)) return true;
  }
  return false;
}

void Runtime::AddAssignedPrefab(std::string_view objectType, AssignedPrefabKind kind, std::string asset,
                                std::vector<TrackW> tracks, bool additive, std::optional<int> saberType) {
  if (asset.empty()) return;

  bool added = false;
  auto addForTracks = [&](std::vector<TrackW> assignmentTracks) {
    auto duplicate = std::find_if(
        _assignedPrefabs.begin(), _assignedPrefabs.end(),
        [&](AssignedPrefabInfo const& existing) {
          return existing.objectType == objectType && existing.kind == kind &&
                 existing.asset == asset && existing.saberType == saberType &&
                 existing.tracks == assignmentTracks;
        });
    if (duplicate != _assignedPrefabs.end()) return;

    AssignedPrefabInfo info;
    info.asset = asset;
    info.tracks = std::move(assignmentTracks);
    info.objectType = std::string(objectType);
    info.saberType = saberType;
    info.kind = kind;
    info.additive = additive;
    (void)0;
    _assignedPrefabs.push_back(std::move(info));
    added = true;
  };

  // Desktop stores an independent prefab set per track. Splitting a multi-track
  // assignment is required so a later Single update for one track does not
  // accidentally remove the assignment from every other track.
  if (tracks.empty()) {
    addForTracks({});
  } else {
    for (auto const& track : tracks) addForTracks({track});
  }
  if (added) InvalidateAssignedPrefabLookup();
}

void Runtime::AddAssignedTrail(std::string asset, bool additive, int saberType,
                               std::optional<UnityEngine::Vector3> topPos,
                               std::optional<UnityEngine::Vector3> bottomPos,
                               std::optional<float> duration, std::optional<int> samplingFrequency,
                               std::optional<int> granularity) {
  if (asset.empty()) return;
  auto sameVector = [](std::optional<UnityEngine::Vector3> const& left,
                       std::optional<UnityEngine::Vector3> const& right) {
    if (left.has_value() != right.has_value()) return false;
    if (!left.has_value()) return true;
    return left->x == right->x && left->y == right->y && left->z == right->z;
  };
  auto duplicate = std::find_if(
      _assignedPrefabs.begin(), _assignedPrefabs.end(),
      [&](AssignedPrefabInfo const& existing) {
        return existing.objectType == "saber" &&
               existing.kind == AssignedPrefabKind::Trail &&
               existing.asset == asset && existing.saberType == saberType &&
               sameVector(existing.trailTopPos, topPos) &&
               sameVector(existing.trailBottomPos, bottomPos) &&
               existing.trailDuration == duration &&
               existing.trailSamplingFrequency == samplingFrequency &&
               existing.trailGranularity == granularity;
      });
  if (duplicate != _assignedPrefabs.end()) return;

  AssignedPrefabInfo info;
  info.asset = std::move(asset);
  info.objectType = "saber";
  info.saberType = saberType;
  info.kind = AssignedPrefabKind::Trail;
  info.additive = additive;
  info.trailTopPos = topPos;
  info.trailBottomPos = bottomPos;
  info.trailDuration = duration;
  info.trailSamplingFrequency = samplingFrequency;
  info.trailGranularity = granularity;
  (void)0;
  _assignedPrefabs.push_back(std::move(info));
  InvalidateAssignedPrefabLookup();
}

bool Runtime::TracksOverlap(std::vector<TrackW> const& left, std::vector<TrackW> const& right) const {
  if (left.empty() || right.empty()) return false;
  for (auto const& leftTrack : left) {
    for (auto const& rightTrack : right) {
      if (leftTrack == rightTrack) return true;
    }
  }
  return false;
}

void Runtime::ClearAssignedPrefabs(std::string_view objectType, std::optional<AssignedPrefabKind> kind,
                                   std::optional<int> saberType, std::vector<TrackW> const* tracks) {
  auto const previousSize = _assignedPrefabs.size();
  _assignedPrefabs.erase(std::remove_if(_assignedPrefabs.begin(), _assignedPrefabs.end(),
      [this, objectType, kind, saberType, tracks](AssignedPrefabInfo const& info) {
        if (info.objectType != objectType) return false;
        if (kind.has_value() && info.kind != kind.value()) return false;
        if (saberType.has_value() && (!info.saberType.has_value() || info.saberType.value() != saberType.value())) return false;
        if (tracks != nullptr && !tracks->empty() && !info.tracks.empty() && !TracksOverlap(info.tracks, *tracks)) {
          return false;
        }
        return true;
      }),
      _assignedPrefabs.end());
  if (_assignedPrefabs.size() != previousSize) InvalidateAssignedPrefabLookup();
}

void Runtime::RevealOriginalForAssignedPrefabs(
    std::string_view objectType, AssignedPrefabKind kind,
    std::optional<int> saberType, std::vector<TrackW> const* tracks) {
  for (auto& info : _assignedPrefabs) {
    if (info.objectType != objectType || info.kind != kind) continue;
    if (saberType.has_value() &&
        (!info.saberType.has_value() || info.saberType.value() != saberType.value())) {
      continue;
    }
    if (tracks != nullptr && !tracks->empty() && !info.tracks.empty() &&
        !TracksOverlap(info.tracks, *tracks)) {
      continue;
    }
    info.additive = true;
  }
}

std::vector<AssignedPrefabInfo*> Runtime::GetValidPrefabInfos(std::vector<AssignedPrefabInfo*> const& infos) {
  std::vector<AssignedPrefabInfo*> result;
  result.reserve(infos.size());
  for (auto* info : infos) {
    if (info == nullptr) continue;
    bool valid = false;
    if (info->kind == AssignedPrefabKind::Trail) {
      auto* material = GetAssetAs<UnityEngine::Material>(info->asset);
      valid = IsManagedAlive(material);
    } else {
      auto* prefab = GetAssetAs<UnityEngine::GameObject>(info->asset);
      valid = IsManagedAlive(prefab);
    }
    if (valid) {
      result.emplace_back(info);
    }
  }
  return result;
}

bool Runtime::ShouldHideOriginal(std::vector<AssignedPrefabInfo*> const& infos) const {
  return std::any_of(infos.begin(), infos.end(), [](AssignedPrefabInfo const* info) {
    return info != nullptr && !info->additive;
  });
}

// Only called for the two known Flux outro note prefabs (never scenery).
static void SuppressFluxOutroParticles(UnityEngine::GameObject* root, bool stop) {
  if(!IsManagedAlive(root))return;
  for(auto* particle:root->GetComponentsInChildren<UnityEngine::ParticleSystem*>(true))if(IsManagedAlive(particle)) {
    ParticleApi::DisableEmissionAndAutoplay(particle);
    if(stop)particle->Stop(false,UnityEngine::ParticleSystemStopBehavior::StopEmittingAndClear);
  }
  for(auto* renderer:root->GetComponentsInChildren<UnityEngine::ParticleSystemRenderer*>(true))if(IsManagedAlive(renderer))renderer->set_enabled(false);
}

void Runtime::HandleAssignObjectPrefab(CustomJSONData::CustomEventData*, rapidjson::Value const& json) {
  bool const v2 = _currentBeatmapData != nullptr && _currentBeatmapData->v2orEarlier;
  bool const additive = [&json]() {
    auto loadMode = ReadStringView(json, "loadMode");
    return loadMode.has_value() && NormalizeAssetKey(*loadMode) == "additive";
  }();

  auto applyAsset = [this, additive](rapidjson::Value const& objVal,
                                     std::string_view objType,
                                     AssignedPrefabKind kind,
                                     std::string_view key,
                                     std::vector<TrackW> tracks,
                                     std::optional<int> saberType = std::nullopt) {
    auto asset = ReadAssetValue(objVal, key);
    if (asset.state == AssetValueState::Missing) return;
    if (asset.state == AssetValueState::Null) {
      if (additive) {
        RevealOriginalForAssignedPrefabs(objType, kind, saberType, &tracks);
      } else {
        ClearAssignedPrefabs(objType, kind, saberType, &tracks);
      }
      return;
    }
    if (!additive) {
      ClearAssignedPrefabs(objType, kind, saberType, &tracks);
    }
    if(!UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999" && FluxR100Policy::PreparedBundle(_preloadedBundlePath)) {
      auto const normalized=NormalizeAssetKey(asset.value);
      if(kind==AssignedPrefabKind::Debris && FluxR100Policy::Debris(normalized)) {
        (void)0;
        return;
      }
      if(kind!=AssignedPrefabKind::Debris && FluxR100Policy::Note(normalized) && FluxR100Policy::CompactBundle(_preloadedBundlePath)) {
        bool compactReady=FluxR100Policy::CompactBundle(_preloadedBundlePath);
        if(compactReady) {
          // Validate the actual loaded prefab once per assignment, not per
          // note or frame. A driver rejection/stand-in must not be applied to
          // a packet mesh (its original source triangles are not drawable).
          auto* prefab=GetAssetAs<UnityEngine::GameObject>(normalized);
          bool body=false,outline=false,valid=IsAlive(prefab);
          if(valid) for(auto* renderer:prefab->GetComponentsInChildren<UnityEngine::Renderer*>(true)) {
            if(!IsAlive(renderer))continue;
            for(auto mat:renderer->get_sharedMaterials()) {
              if(!IsAlive(mat.unsafePtr())){valid=false;continue;}
              auto* shader=mat->get_shader().unsafePtr();
              if(!IsAlive(shader)||!shader->get_isSupported()){valid=false;continue;}
              auto const name=ToStdString(shader->get_name());
              body|=name=="Vilar/GeometryDissolve";outline|=name=="Vilar/GeometryDissolveOutline";
              valid&=FluxR100Policy::CompactShader(name);
            }
          }
          compactReady=valid&&body&&(outline||normalized=="assets/morenotefucky/geodissolvenotenoarrow.prefab")&&LoweredGeometry::PrepareNative(prefab);
        }
        if(!compactReady) {
          (void)0;
          return;
        }
        (void)0;
      }
      // Prepare the template once per assignment, not for each spawned note.
      if(kind!=AssignedPrefabKind::Debris && FluxR100Policy::Note(normalized))
        SuppressFluxOutroParticles(GetAssetAs<UnityEngine::GameObject>(normalized),false);
    }
    AddAssignedPrefab(objType, kind, std::move(asset.value), std::move(tracks), additive, saberType);
  };
  auto applyTrail = [this, additive](rapidjson::Value const& objVal, int saberType) {
    auto asset = ReadAssetValue(objVal, "trailAsset");
    if (asset.state == AssetValueState::Missing) return;
    if (asset.state == AssetValueState::Null) {
      if (additive) {
        RevealOriginalForAssignedPrefabs("saber", AssignedPrefabKind::Trail, saberType);
      } else {
        ClearAssignedPrefabs("saber", AssignedPrefabKind::Trail, saberType);
      }
      return;
    }
    if (!additive) {
      ClearAssignedPrefabs("saber", AssignedPrefabKind::Trail, saberType);
    }
    AddAssignedTrail(std::move(asset.value),
                     additive,
                     saberType,
                     ReadVector3(objVal, "trailTopPos"),
                     ReadVector3(objVal, "trailBottomPos"),
                     ReadFloat(objVal, "trailDuration"),
                     ReadInt(objVal, "trailSamplingFrequency"),
                     ReadInt(objVal, "trailGranularity"));
  };

  bool notesChanged = false;
  std::vector<TrackW> affectedNoteTracks;
  auto rememberAffectedTracks = [&affectedNoteTracks](std::vector<TrackW> const& tracks) {
    for (auto const& track : tracks) {
      if (std::find(affectedNoteTracks.begin(), affectedNoteTracks.end(), track) == affectedNoteTracks.end()) {
        affectedNoteTracks.emplace_back(track);
      }
    }
  };
  auto processTrackedObject = [&](std::string_view objType) {
    auto* objVal = ReadValuePtr(json, objType);
    if (objVal == nullptr || !objVal->IsObject()) return;
    auto tracks = ReadTracks(*objVal, v2);
    if (tracks.empty()) {
      (void)0;
      return;
    }
    notesChanged = true;
    rememberAffectedTracks(tracks);
    applyAsset(*objVal, objType, AssignedPrefabKind::Object, "asset", tracks);
    applyAsset(*objVal, objType, AssignedPrefabKind::Debris, "debrisAsset", tracks);
  };

  if (auto* colorNotes = ReadValuePtr(json, "colorNotes"); colorNotes != nullptr && colorNotes->IsObject()) {
    auto tracks = ReadTracks(*colorNotes, v2);
    if (tracks.empty()) {
      (void)0;
    } else {
      notesChanged = true;
      rememberAffectedTracks(tracks);
      applyAsset(*colorNotes, "colorNotes", AssignedPrefabKind::Object, "asset", tracks);
      applyAsset(*colorNotes, "colorNotes", AssignedPrefabKind::AnyDirectionObject, "anyDirectionAsset", tracks);
      applyAsset(*colorNotes, "colorNotes", AssignedPrefabKind::Debris, "debrisAsset", tracks);
    }
  }
  processTrackedObject("bombNotes");
  processTrackedObject("burstSliders");
  processTrackedObject("burstSliderElements");

  bool saberChanged = false;
  if (auto* saber = ReadValuePtr(json, "saber"); saber != nullptr && saber->IsObject()) {
    auto type = ReadStringView(*saber, "type");
    std::vector<int> saberTypes;
    std::string normalizedType = type.has_value() ? NormalizeAssetKey(*type) : "both";
    if (normalizedType == "both") {
      saberTypes = {0, 1};
    } else if (normalizedType == "left" || normalizedType == "sabera") {
      saberTypes = {0};
    } else if (normalizedType == "right" || normalizedType == "saberb") {
      saberTypes = {1};
    }

    for (int saberType : saberTypes) {
      applyAsset(*saber, "saber", AssignedPrefabKind::Object, "asset", {}, saberType);
      applyTrail(*saber, saberType);
      saberChanged = true;
    }
  }
  if (saberChanged) {
    if (IsQuestXrRuntime()) {
      // CustomSaberAPI has already constructed the same VR hierarchy by the
      // time this map event arrives.  Applying Vivify's model in that exact
      // frame can stall the first submitted Quest frame.  Preserve the map's
      // assignment, then apply it after the gameplay hierarchy has rendered
      // several stable frames.
      int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
      _deferredSaberVisualsUntilFrame = frame + 8;
      _saberVisualRetryUntilFrame = frame + 300;
      (void)0;
    } else {
      ApplySaberVisualsToActive();
    }
  }

  if (notesChanged) {
    RefreshActiveNoteVisuals(affectedNoteTracks);
  }
}

std::uint64_t Runtime::ComputePrefabFingerprint(std::vector<AssignedPrefabInfo*> const& infos) const {
  std::uint64_t fingerprint = kFingerprintOffset;
  std::uint64_t const count = infos.size();
  FingerprintValue(fingerprint, count);
  for (auto const* info : infos) {
    bool const present = info != nullptr;
    FingerprintValue(fingerprint, present);
    if (!present) continue;
    FingerprintString(fingerprint, info->asset);
    FingerprintValue(fingerprint, info->additive);
    auto const kind = static_cast<std::uint8_t>(info->kind);
    FingerprintValue(fingerprint, kind);
  }
  return fingerprint;
}

std::uint64_t Runtime::ComputeSaberFingerprint(std::vector<AssignedPrefabInfo*> const& modelInfos,
                                               std::vector<AssignedPrefabInfo*> const& trailInfos) const {
  std::uint64_t fingerprint = ComputePrefabFingerprint(modelInfos);
  std::uint8_t const sectionMarker = 0xa7;
  FingerprintValue(fingerprint, sectionMarker);
  std::uint64_t const count = trailInfos.size();
  FingerprintValue(fingerprint, count);
  for (auto const* info : trailInfos) {
    bool const present = info != nullptr;
    FingerprintValue(fingerprint, present);
    if (!present) continue;
    FingerprintString(fingerprint, info->asset);
    FingerprintValue(fingerprint, info->additive);
    FingerprintOptionalVector(fingerprint, info->trailTopPos);
    FingerprintOptionalVector(fingerprint, info->trailBottomPos);
    FingerprintOptionalFloat(fingerprint, info->trailDuration);
    FingerprintOptionalInt(fingerprint, info->trailSamplingFrequency);
    FingerprintOptionalInt(fingerprint, info->trailGranularity);
  }
  return fingerprint;
}

bool Runtime::ReplacementIntact(VisualReplacement const& replacement) const {
  for (auto* spawned : replacement.spawnedObjects) {
    if (!IsAlive(spawned)) return false;
  }
  for (auto* followedTrail : replacement.followedTrails) {
    if (!IsAlive(followedTrail)) return false;
    auto* trailRenderer = followedTrail->____trailRenderer.unsafePtr();
    if (!IsAlive(trailRenderer) || !IsAlive(trailRenderer->____meshRenderer.unsafePtr())) return false;
  }
  return true;
}

// A portable body may not contain the separate arrow renderer used in its
// source environment. Keep the stock arrow rather than making the note unreadable.
static bool IsNoteArrowRenderer(UnityEngine::Renderer* renderer){
  if(!IsManagedAlive(renderer))return false;
  auto containsArrow=[](std::string name){std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});return name.find("arrow")!=std::string::npos;};
  auto* go=renderer->get_gameObject().unsafePtr();
  if(IsManagedAlive(go)&&containsArrow(ToStdString(go->get_name())))return true;
  auto materials=renderer->get_sharedMaterials();
  if(materials)for(auto m:materials)if(IsManagedAlive(m.unsafePtr())){
    auto* shader=m->get_shader().unsafePtr();if(IsManagedAlive(shader)&&containsArrow(ToStdString(shader->get_name())))return true;
  }
  return false;
}
// These authored shaders use increasing _Cutout as visibility (the stock
// game's cutout instead increases toward hidden). Do not apply this policy to
// other maps, borrowed kits, debris or unrelated shaders.
static bool IsYouDissolveShader(UnityEngine::Renderer* renderer, bool authoredVisibility=false) {
  if (!IsManagedAlive(renderer)) return false;
  auto materials = renderer->get_sharedMaterials();
  if (!materials || materials.size() == 0) return false;
  for (auto mat : materials) {
    if (!IsManagedAlive(mat.unsafePtr())) return false;
    auto* shader = mat->get_shader().unsafePtr();
    if (!IsManagedAlive(shader)) return false;
    auto name = ToStdString(shader->get_name());
    if (name != "You/ReflectiveNote" && name != "You/GlassNote" && name != "You/PortalNote" &&
        !(authoredVisibility&&name=="You/FlickeringArrow")) return false;
  }
  return true;
}
void Runtime::ReassertNoteReplacement(GlobalNamespace::NoteController* noteController,
                                      VisualReplacement& replacement) {

  if (!replacement.hideOriginal || !IsAlive(noteController)) return;
  for(auto* renderer:replacement.suppressedPersonalArrows)if(IsAlive(renderer)&&renderer->get_enabled())renderer->set_enabled(false);
  std::unordered_set<UnityEngine::Renderer*> ours(replacement.replacementRenderers.begin(),
                                                  replacement.replacementRenderers.end());
  std::unordered_set<UnityEngine::Renderer*> recorded(replacement.disabledRenderers.begin(),
                                                      replacement.disabledRenderers.end());
  auto renderers = noteController->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  for (int i = 0; i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (!IsAlive(renderer) || !renderer->get_enabled() || ours.contains(renderer) ||
        (replacement.keepStockArrow&&IsNoteArrowRenderer(renderer)) ||
        std::find(replacement.stockNoteCues.begin(),replacement.stockNoteCues.end(),renderer)!=replacement.stockNoteCues.end()) continue;
    renderer->set_enabled(false);
    if (!recorded.contains(renderer)) {
      replacement.disabledRenderers.emplace_back(renderer);
    }
  }
}

void Runtime::ApplyNotePrefabFor(GlobalNamespace::NoteController* noteController) {
  if (!IsAlive(noteController)) return;
  _activeNoteControllers.insert(noteController);
  if (_isResetting || (_currentBeatmapData == nullptr && !EnsurePersonalModelSession())) return;
  auto* noteData = noteController->get_noteData();
  if (noteData == nullptr) {
    RestoreNoteVisuals(noteController);
    return;
  }
  auto gameplayType = noteData->get_gameplayType();
  std::string_view objectType;
  AssignedPrefabKind kind = AssignedPrefabKind::Object;
  if (gameplayType == GlobalNamespace::NoteData_GameplayType::Normal) {
    objectType = "colorNotes";
    kind = noteData->get_cutDirection().value__ == GlobalNamespace::NoteCutDirection::Any.value__
               ? AssignedPrefabKind::AnyDirectionObject
               : AssignedPrefabKind::Object;
  } else if (gameplayType == GlobalNamespace::NoteData_GameplayType::Bomb) {
    objectType = "bombNotes";
  } else if (gameplayType == GlobalNamespace::NoteData_GameplayType::BurstSliderHead) {
    objectType = "burstSliders";
  } else if (gameplayType == GlobalNamespace::NoteData_GameplayType::BurstSliderElement) {
    objectType = "burstSliderElements";
  } else {
    RestoreNoteVisuals(noteController);
    return;
  }
  auto infos = FindAssignedPrefabs(objectType, noteData, kind);
  if (infos.empty()) {

    RestoreNoteVisuals(noteController);
    return;
  }
  auto fingerprint=ComputePrefabFingerprint(infos);
  if(std::any_of(infos.begin(),infos.end(),[](auto* i){return i&&i->asset.starts_with("__vivify_personal/");})){FingerprintValue(fingerprint,noteData->get_gameplayType().value__);FingerprintValue(fingerprint,noteData->get_scoringType().value__);FingerprintValue(fingerprint,noteData->get_cutDirection().value__);}
  auto existing = _noteReplacements.find(noteController);
  if (existing != _noteReplacements.end() &&
      existing->second.hasAppliedFingerprint &&
      existing->second.appliedFingerprint == fingerprint &&
      ReplacementIntact(existing->second)) {
    ReassertNoteReplacement(noteController, existing->second);
    return;
  }
  ReplaceNoteVisuals(noteController, infos);
}

void Runtime::RefreshActiveNoteVisuals(std::vector<TrackW> const& affectedTracks) {
  if (_currentBeatmapData == nullptr || _isResetting || _activeNoteControllers.empty()) return;

  // Axo's 0.4.1 fix refreshed the known note pool rather than scanning every
  // Unity object for every AssignObjectPrefab event. Keep that behavior while
  // retaining later compatibility with mid-song first assignments: Init hooks
  // register every pooled controller, including notes without a replacement.
  std::vector<GlobalNamespace::NoteController*> active;
  active.reserve(_activeNoteControllers.size());
  for (auto it = _activeNoteControllers.begin(); it != _activeNoteControllers.end();) {
    auto* noteController = *it;
    if (!IsAlive(noteController)) {
      it = _activeNoteControllers.erase(it);
      continue;
    }
    ++it;
    auto gameObject = noteController->get_gameObject();
    if (!IsAlive(gameObject.unsafePtr()) || !gameObject->get_activeInHierarchy()) continue;
    if (!NoteMatchesTracks(affectedTracks, noteController->get_noteData())) continue;
    active.emplace_back(noteController);
  }

  _noteRefreshEvents++;
  _noteRefreshCandidates += active.size();
  for (auto* noteController : active) {
    ApplyNotePrefabFor(noteController);
  }
}

void Runtime::CleanCustomObject(UnityEngine::GameObject* go) {
  if (!IsAlive(go)) return;

  auto rigidbodies = go->GetComponentsInChildren<UnityEngine::Rigidbody*>(true);
  for (int i = 0; i < rigidbodies.size(); i++) {
    rigidbodies[i]->set_isKinematic(true);
    rigidbodies[i]->set_useGravity(false);
  }
  auto colliders = go->GetComponentsInChildren<UnityEngine::Collider*>(true);
  for (int i = 0; i < colliders.size(); i++) {
    colliders[i]->set_enabled(false);
  }
}

void Runtime::PreloadInstantiatePrefabs() {
  if (_currentBeatmapData == nullptr) {
    return;
  }
  bool const v2 = _currentBeatmapData->v2orEarlier;

  std::unordered_set<std::string> loadedIds;
  int immediatelyReady = 0;
  int historicalPrewarmSkipped = 0;
  for (auto* customEventData : _currentBeatmapData->customEventDatas) {
    if (customEventData == nullptr) continue;
    if (customEventData->type == kDestroyObjectEvent) {
      if (auto* json = GetEventJson(customEventData); json != nullptr) {
        for (auto const& id : ReadStringListOrSingle(*json, "id")) {
          loadedIds.erase(id);
        }
      }
      continue;
    }
    if (customEventData->type != kInstantiatePrefabEvent) {
      continue;
    }
    auto* json = GetEventJson(customEventData);
    if (json == nullptr) {
      continue;
    }
    auto asset = ReadStringView(*json, "asset");
    if (!asset.has_value()) {
      continue;
    }
    InstantiatePrefabData data;
    data.asset = std::string(*asset);
    if (auto id = ReadStringView(*json, "id"); id.has_value()) {
      if (!loadedIds.emplace(std::string(*id)).second) {
        (void)0;
        continue;
      }
      data.id = std::string(*id);
    }
    data.transformData = Tracks::TransformData(*json, v2);
    data.tracks = ReadTracks(*json, v2);
    bool const prefabFound = IsAlive(GetAssetAs<UnityEngine::GameObject>(data.asset));
    if (!prefabFound) {
      std::string const missingKey = NormalizeAssetKey(data.asset);
      if (_missingInstantiatePrefabAssets.emplace(missingKey).second) {
        (void)0;
      }
      continue;
    }

    bool const referenceAether = HasAuthoredGlassCapture();
    if (referenceAether) {
      // Same preparation order as upstream: lower before deactivating the
      // preloaded instance. Later event activation does not rebuild its mesh.
      auto* prefab = GetAssetAs<UnityEngine::GameObject>(data.asset);
      auto* instance = UnityEngine::Object::Instantiate(prefab);
      if (IsAlive(instance)) {
        LoweredGeometry::Prepare(instance);
        instance->SetActive(false);
        data.instance = instance;
        ++immediatelyReady;
      }
    }
    _instantiatePrefabs.emplace(customEventData, std::move(data));
    if (referenceAether) continue;

    // An object needed as soon as a chart starts must still be ready before
    // the first gameplay frame.  Later events are intentionally not all
    // instantiated here: large charts can have hundreds of prefabs whose
    // first use is over a minute into the song.  Creating them synchronously
    // in this method blocks the scene transition on Quest.
    if (!GetStaggerPrefabPrewarm()) {
      // Feature disabled: keep only the event metadata. InstantiatePrefab will
      // create the object on demand when the event actually fires.
      continue;
    }

    float const currentSongTime = std::max(0.0f, CurrentSongTime());
    float const immediateThrough =
        currentSongTime + GetImmediatePrefabPrewarmSeconds();

    // Historical InstantiatePrefab events are reconstructed by catch-up.
    // Do not prewarm past events through map-specific grace windows.
    if (customEventData->time + 0.01f < currentSongTime) {
      historicalPrewarmSkipped++;
      continue;
    }
    if (customEventData->time <= immediateThrough) {
      if (PrewarmPrefabInstance(customEventData)) immediatelyReady++;
    } else {
      _deferredPrefabPrewarms.emplace_back(customEventData);
    }
  }
  std::sort(_deferredPrefabPrewarms.begin(), _deferredPrefabPrewarms.end(),
            [](auto* left, auto* right) { return left->time < right->time; });
  (void)0;
}

bool Runtime::PrewarmPrefabInstance(CustomJSONData::CustomEventData* customEventData) {
  auto it = _instantiatePrefabs.find(customEventData);
  if (it == _instantiatePrefabs.end() || IsAlive(it->second.instance)) return it != _instantiatePrefabs.end();

  auto* prefab = GetAssetAs<UnityEngine::GameObject>(it->second.asset);
  if (!IsAlive(prefab)) {
    (void)0;
    return false;
  }

  auto* instance = UnityEngine::Object::Instantiate(prefab);
  if (!IsAlive(instance)) {
    (void)0;
    return false;
  }
  instance->SetActive(false);
  it->second.instance = instance;

  (void)0;
  return true;
}

void Runtime::UpdatePrefabPrewarm() {
  if (!GetStaggerPrefabPrewarm() || _deferredPrefabPrewarms.empty()) return;

  // One object per frame avoids a long Unity allocation burst.  The generous
  // lead time means a large effect is fully prepared long before it becomes
  // visible, while a normal map transition remains responsive.
  float const readyThrough = CurrentSongTime() + GetPrefabPrewarmLeadSeconds();
  int warmed = 0;
  int const perFrame = GetPrefabsPerFrame();
  while (!_deferredPrefabPrewarms.empty() && warmed < perFrame) {
    auto* eventData = _deferredPrefabPrewarms.front();
    if (eventData == nullptr) {
      _deferredPrefabPrewarms.erase(_deferredPrefabPrewarms.begin());
      continue;
    }
    if (eventData->time > readyThrough) break;
    _deferredPrefabPrewarms.erase(_deferredPrefabPrewarms.begin());
    PrewarmPrefabInstance(eventData);
    warmed++;
  }
}

std::string Runtime::GetPrefabStorageId(CustomJSONData::CustomEventData* customEventData,
                                        InstantiatePrefabData const& data) const {
  if (data.id.has_value()) {
    return *data.id;
  }
  return "vivify_prefab_" + std::to_string(reinterpret_cast<std::uintptr_t>(customEventData));
}

void Runtime::InstantiatePrefab(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const&) {
  auto it = _instantiatePrefabs.find(customEventData);
  if (it == _instantiatePrefabs.end()) {
    (void)0;
    return;
  }
  auto& data = it->second;
  std::string storageId = GetPrefabStorageId(customEventData, data);
  (void)0;
  if (_livePrefabs.contains(storageId)) {

    DestroyPrefabById(storageId);
  }
  bool const referenceAether = HasAuthoredGlassCapture();
  if (!IsAlive(data.instance)) {
    auto* prefab = GetAssetAs<UnityEngine::GameObject>(data.asset);
    if (!IsAlive(prefab)) {
      (void)0;
      return;
    }
    data.instance = UnityEngine::Object::Instantiate(prefab);
    if (!IsAlive(data.instance)) {
      data.instance = nullptr;
      (void)0;
      return;
    }
    if (referenceAether) LoweredGeometry::Prepare(data.instance);
    data.instance->SetActive(false);
  }
  auto* instance = data.instance;
  // Match upstream's scenery physics cleanup on the measured problem map.
  // Do not change collision behavior on unrelated maps or borrowed models.
  if (referenceAether) {
    CleanCustomObject(instance);
    (void)0;
  }
  // R105F: opt in only the exact diagnosed terrain, using an owned material.
  // Revert R104F's ineffective ShadowCaster override; retain normal depth.
  std::vector<SafePtrUnity<UnityEngine::Material>> ownedMaterials;
  if(!UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999" &&
      NormalizeAssetKey(data.asset)=="assets/libary/libraryscene2.prefab") {
    for(auto* renderer:instance->GetComponentsInChildren<UnityEngine::MeshRenderer*>(true)) {
      if(!IsAlive(renderer))continue;
      auto mats=renderer->get_sharedMaterials();
      if(!mats || mats.size()!=1)continue;
      auto* original=mats[0].unsafePtr();
      if(!IsAlive(original) || !FluxR99Policy::LibraryTerrain(NormalizeAssetKey(data.asset),
          ToStdString(renderer->get_gameObject()->get_name()),ToStdString(original->get_name()),
          ShaderNameForLog(original->get_shader().unsafePtr())))continue;
      if(_r99FluxMode=="noground") {
        renderer->set_enabled(false);
        (void)0;
        continue;
      }
      if(!_r105GroundMask || !FluxR99Policy::GroundMask(_r99FluxMode))continue;
      UnityEngine::Material* clone=nullptr;
      bool owned=false;
      try {
        // Actual SandFog has authored alpha=0. Refuse an unfamiliar material
        // rather than overwrite its opacity or accidentally tag other assets.
        if(!original->HasProperty(u"_Color") || original->GetColor(u"_Color").a!=0.f) {
          (void)0;continue;
        }
        clone=UnityEngine::Material::New_ctor(original);
        if(!IsAlive(clone))continue;
        ownedMaterials.emplace_back();ownedMaterials.back()=clone;owned=true;
        renderer->set_sharedMaterial(clone);
        (void)0;
      } catch(...) {
        if(!owned && IsAlive(clone))UnityEngine::Object::Destroy(clone);
        (void)0;
      }
    }
  }
  if (!UsingPcConversion() && _preloadedBundlePath.find("triangle-r119-sweet-corners-")!=std::string::npos) {
    int prepared=0;
    bool const valid=LoweredGeometry::PrepareNative(instance,&prepared);
    (void)0;
  }
  if (UsingPcConversion()) ValidateParticleInstancing(instance,data.asset);
  instance->SetActive(true);
  auto transform = instance->get_transform();
  bool const v2 = _currentBeatmapData != nullptr && _currentBeatmapData->v2orEarlier;
  data.transformData.Apply(transform, false, v2);
  if (auto* mirroredParent = EnsureMirroredPrefabParent(); IsAlive(mirroredParent)) {
    transform->SetParent(mirroredParent, true);
  }
  if (!data.tracks.empty()) {
    for (auto const& track : data.tracks) {
      track.RegisterGameObject(instance);
    }
    auto tracksSpan = std::span<TrackW const>(data.tracks.data(), data.tracks.size());
    Tracks::GameObjectTrackController::HandleTrackData(
        instance,
        tracksSpan,
        GlobalNamespace::StaticBeatmapObjectSpawnMovementData::kNoteLinesDistance,
        v2,
        false);
  }
  auto animatorArray = instance->GetComponentsInChildren<UnityEngine::Animator*>(true);
  std::vector<UnityEngine::Animator*> animators;
  animators.reserve(animatorArray.size());
  for (auto animator : animatorArray) {
    if (animator != nullptr) {
      animators.emplace_back(animator);
    }
  }

  auto particleArray = instance->GetComponentsInChildren<UnityEngine::ParticleSystem*>(true);
  std::vector<UnityEngine::ParticleSystem*> particleSystems;
  particleSystems.reserve(particleArray.size());
  for (auto particleSystem : particleArray) {
    if (particleSystem != nullptr) {
      particleSystems.emplace_back(particleSystem);
    }
  }

  NoteTextureCameras(MakeTextureCamerasSingleView(instance));
  RegisterSingleViewMaterials(instance);

  if (UsingPcConversion()) NoteReflectionProbes(instance);
  if (UsingPcConversion()) {
    if (!referenceAether) LoweredGeometry::Prepare(instance);
    SeparateEye::RememberRenderers(instance);
  }
  if (SeparateEye::NativeWireframeDonors()) SeparateEye::RememberRenderers(instance);
  int const culledAnimators = CullOffscreenAnimators(instance);
  (void)0;
  _livePrefabs[storageId] = LivePrefab{
      .gameObject = instance,
      .tracks = data.tracks,
      .animators = std::move(animators),
      .particleSystems = std::move(particleSystems),
      .ownedMaterials = std::move(ownedMaterials),
  };
  RegisterSyncedObject(instance, customEventData->time);
}

bool Runtime::DestroyPrefabById(std::string const& id) {
  auto it = _livePrefabs.find(id);
  if (it == _livePrefabs.end()) {
    return false;
  }
  (void)0;
  auto prefab = std::move(it->second);
  _livePrefabs.erase(it);
  SeparateEye::InvalidateNativeProof();
  if (prefab.gameObject != nullptr) {
    // R101F: InstantiatePrefabData also holds this raw instance pointer.
    // Clear every alias before Destroy, so random-start catch-up, prewarm and
    // later reset never revisit an already-retired instance.
    for (auto& [eventData, prewarm] : _instantiatePrefabs) {
      if (prewarm.instance == prefab.gameObject) prewarm.instance = nullptr;
    }
    UnregisterSyncedObject(prefab.gameObject);
    for (auto const& track : prefab.tracks) {
      track.UnregisterGameObject(prefab.gameObject);
    }
    if (!IsAlive(prefab.gameObject)) {
      for(auto& material:prefab.ownedMaterials)if(material && IsAlive(material.ptr()))UnityEngine::Object::Destroy(material.ptr());
      return true;
    }
    bool const fluxOutgoing=FluxR99Active() &&
        (id=="screenscene" || id=="screenpodium" || id=="blackhole");
    if (SeparateEye::UsesReferenceProjection() || fluxOutgoing) {
      // Unity Destroy is deferred; retire the outgoing scene before culling.
      prefab.gameObject->SetActive(false);
      if (!fluxOutgoing) SeparateEye::NotifySceneTransition();
    }
    UnityEngine::Object::Destroy(prefab.gameObject);
  }
  for(auto& material:prefab.ownedMaterials)if(material && IsAlive(material.ptr()))UnityEngine::Object::Destroy(material.ptr());
  return true;
}

void Runtime::DestroyObjects(rapidjson::Value const& json) {
  for (auto const& id : ReadStringListOrSingle(json, "id")) {

    if (DestroySecondaryCameraById(id)) continue;
    if (DestroyDeclaredTextureById(id)) continue;
    if (DestroyPrefabById(id)) continue;
    (void)0;
  }
}

template<class Mesh = UnityEngine::Mesh>
static std::vector<BorrowedDebrisPart> CaptureBorrowedDebris(VisualReplacement const& replacement);
void Runtime::PushActiveDebrisPrefabs(std::vector<AssignedPrefabInfo*> infos, GlobalNamespace::NoteController* note) {
  _borrowedDebrisStack.emplace_back();
  if(infos.empty()&&IsAlive(note))if(auto it=_noteReplacements.find(note);it!=_noteReplacements.end()&&it->second.personalNote) {
    try{_borrowedDebrisStack.back()=CaptureBorrowedDebris(it->second);}catch(...){_borrowedDebrisStack.back().clear();}
  }
  _lastCutDebrisPrefabs = infos;
  _activeDebrisPrefabStack.emplace_back(std::move(infos));
}

void Runtime::PopActiveDebrisPrefabs() {
  if(!_borrowedDebrisStack.empty())_borrowedDebrisStack.pop_back();
  if (!_activeDebrisPrefabStack.empty()) {
    _activeDebrisPrefabStack.pop_back();
  }

}

void ShowDistanceHiddenNote(VisualReplacement& replacement) {
  for (auto* renderer : replacement.distanceDisabled)
    if (IsManagedAlive(renderer) && std::find(replacement.personalVisibilityHidden.begin(), replacement.personalVisibilityHidden.end(), renderer)==replacement.personalVisibilityHidden.end()) renderer->set_enabled(true);
  replacement.distanceDisabled.clear();
  replacement.distanceHidden = false;
}

namespace {
// TrailRenderer is absent from some generated bs-cordl packages. The actual
// Unity component may still exist in a bundle. Resolve its managed Clear
// method without referencing a generated TrailRenderer C++ type.
void ClearBorrowedTrailHistory(UnityEngine::GameObject* root) {
  try {
    static auto const* clear = il2cpp_utils::FindMethodUnsafe("UnityEngine", "TrailRenderer", "Clear", 0);
    if (!clear || !clear->klass) return;
    for (auto* renderer : root->GetComponentsInChildren<UnityEngine::Renderer*>(true)) {
      if (!IsManagedAlive(renderer)) continue;
      if (il2cpp_functions::object_get_class(reinterpret_cast<Il2CppObject*>(renderer)) != clear->klass) continue;
      il2cpp_utils::RunMethodRethrow<void>(renderer, clear);
    }
  } catch (...) {
    // Stripped metadata or a failed invocation must not interrupt note reuse.
  }
}
template<class Particle>
void ClearBorrowedParticleHistory(Particle* particle) {
  if constexpr (requires(Particle* p) { p->Clear(false); }) particle->Clear(false);
  else {
    try {
      static auto const* clear = il2cpp_utils::FindMethodUnsafe("UnityEngine", "ParticleSystem", "Clear", 1);
      if (clear) il2cpp_utils::RunMethodRethrow<void>(particle, clear, false);
    } catch (...) {}
  }
}
}

void Runtime::PreparePersonalNoteReuse(GlobalNamespace::NoteController* noteController, GlobalNamespace::NoteData* next) {
  auto it=_noteReplacements.find(noteController);
  if(it==_noteReplacements.end()||!it->second.personalNote)return;
  // Restore BEFORE the game's Init changes the stock markers, but keep the
  // existing pooled replacement for identical note types and directions.
  auto const& old=it->second;
  if(!next||old.personalGameplayType!=next->get_gameplayType().value__||old.personalScoringType!=next->get_scoringType().value__||old.personalCutDirection!=next->get_cutDirection().value__){
    RestoreNoteVisuals(noteController);return;
  }
  // A pooled note may jump several metres in one frame. Clear only the
  // donor's trail/particle history, never a chart-authored afterimage.
  auto& rep=it->second;
  if(IsAlive(rep.personalScaleRoot)) {
    rep.personalScaleRoot->set_localScale(UnityEngine::Vector3(1.f,1.f,1.f));
    rep.personalScaleRoot->set_localPosition(UnityEngine::Vector3(0.f,0.f,0.f));
  }
  rep.personalLastVisibility=1.f;
  for(auto* renderer:rep.personalVisibilityHidden)if(IsAlive(renderer)) {
    if(rep.distanceHidden) { if(std::find(rep.distanceDisabled.begin(),rep.distanceDisabled.end(),renderer)==rep.distanceDisabled.end())rep.distanceDisabled.push_back(renderer); }
    else renderer->set_enabled(true);
  }
  rep.personalVisibilityHidden.clear();
  for(auto* root:rep.spawnedObjects)if(IsAlive(root)&&root->get_transform().unsafePtr()!=rep.personalScaleRoot&&
      !ToStdString(root->get_name()).ends_with("ChainSize")) {
    ClearBorrowedTrailHistory(root);
    for(auto* particle:root->GetComponentsInChildren<UnityEngine::ParticleSystem*>(true))if(IsAlive(particle))ClearBorrowedParticleHistory(particle);
  }
}
void Runtime::RestorePersonalNoteCuesAfterInit(GlobalNamespace::NoteController* noteController) {
  auto it=_noteReplacements.find(noteController);
  if(it==_noteReplacements.end()||!it->second.personalNote)return;
  for(auto const& [go,active]:it->second.personalCueActive)if(IsAlive(go)&&!go->get_activeSelf())go->SetActive(true);
  for(auto* cue:it->second.stockNoteCues)if(IsAlive(cue)&&!cue->get_enabled())cue->set_enabled(true);
}
void Runtime::RestoreNoteVisuals(GlobalNamespace::NoteController* noteController) {
  auto it = _noteReplacements.find(noteController);
  if (it == _noteReplacements.end()) return;
  ShowDistanceHiddenNote(it->second);
  // Retire only borrowed note geometry before deferred Destroy. Otherwise a
  // pooled controller's next variant may measure the old custom body as stock.
  if(it->second.personalNote)for(auto* go:it->second.spawnedObjects)if(IsAlive(go)) {
    go->SetActive(false);
    if(auto* tr=go->get_transform().unsafePtr();IsAlive(tr))tr->SetParent(nullptr,false);
  }
  RestoreReplacementData(it->second);
  _noteReplacements.erase(it);
}

void Runtime::RestoreDebrisVisuals(GlobalNamespace::NoteDebris* debris) {
  auto it = _debrisReplacements.find(debris);
  if (it == _debrisReplacements.end()) return;
  if(!it->second.generatedDebrisMeshes.empty())for(auto* go:it->second.spawnedObjects)if(IsAlive(go))go->SetActive(false);
  RestoreReplacementData(it->second);
  _debrisReplacements.erase(it);
}

void Runtime::RestoreSaberVisuals(GlobalNamespace::SaberModelController* smc) {
  auto it = _saberReplacements.find(smc);
  if (it == _saberReplacements.end()) return;
  RestoreReplacementData(it->second);
  _saberReplacements.erase(it);
}

bool Runtime::OwnsSaberTrail(GlobalNamespace::SaberTrail* trail) const {
  if (!IsManagedAlive(trail)) return false;
  for (auto const& [_, replacement] : _saberReplacements) {
    for (auto* followed : replacement.followedTrails) {
      if (IsManagedAlive(followed) &&
          static_cast<GlobalNamespace::SaberTrail*>(followed) == trail) {
        return true;
      }
    }
  }
  return false;
}

bool Runtime::OwnsSaberTrailRenderer(GlobalNamespace::SaberTrailRenderer* renderer) const {
  if (!IsManagedAlive(renderer)) return false;
  for (auto const& [_, replacement] : _saberReplacements) {
    for (auto* followed : replacement.followedTrails) {
      if (!IsManagedAlive(followed)) continue;
      auto* ownedRenderer = followed->____trailRenderer.unsafePtr();
      if (IsManagedAlive(ownedRenderer) && ownedRenderer == renderer) return true;
    }
  }
  return false;
}

void Runtime::DisableOriginalRenderers(UnityEngine::GameObject* gameObject, VisualReplacement& replacement) {
  if (!IsAlive(gameObject)) return;
  auto renderers = gameObject->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  for (int i = 0; i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (IsAlive(renderer) && renderer->get_enabled()) {
      renderer->set_enabled(false);
      replacement.disabledRenderers.emplace_back(renderer);
    }
  }
}

void Runtime::DisableOriginalRenderers(ArrayW<UnityEngine::Renderer*, Array<UnityEngine::Renderer*>*> const& renderers,
                                       VisualReplacement& replacement) {
  if (!renderers) return;
  for (int i = 0; i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (IsAlive(renderer) && renderer->get_enabled()) {
      renderer->set_enabled(false);
      replacement.disabledRenderers.emplace_back(renderer);
    }
  }
}

void Runtime::DisableOriginalRenderers(std::vector<UnityEngine::Renderer*> const& renderers,
                                       VisualReplacement& replacement) {
  for (auto* renderer : renderers) {
    if (IsAlive(renderer) && renderer->get_enabled()) {
      renderer->set_enabled(false);
      replacement.disabledRenderers.emplace_back(renderer);
    }
  }
}

UnityEngine::Transform* Runtime::GetReplacementParent(GlobalNamespace::NoteController* noteController) {
  if (!IsAlive(noteController)) return nullptr;

  auto* noteTransform = noteController->____noteTransform.unsafePtr();
  if (IsAlive(noteTransform)) return noteTransform;

  return noteController->get_transform().unsafePtr();
}

GlobalNamespace::MaterialPropertyBlockController* Runtime::GetReplacementMaterialPropertyBlockController(
    GlobalNamespace::NoteController* noteController, UnityEngine::Transform* replacementParent) {
  if (!IsAlive(noteController)) return nullptr;
  if (IsAlive(replacementParent)) {
    auto parentObject = replacementParent->get_gameObject();
    if (IsAlive(parentObject.unsafePtr())) {
      auto* childMpb = parentObject->GetComponent<GlobalNamespace::MaterialPropertyBlockController*>();
      if (IsAlive(childMpb)) return childMpb;
    }
  }
  auto* controllerMpb = noteController->GetComponent<GlobalNamespace::MaterialPropertyBlockController*>();
  if (IsAlive(controllerMpb)) return controllerMpb;
  return noteController->GetComponentInChildren<GlobalNamespace::MaterialPropertyBlockController*>(true);
}

void Runtime::RestoreReplacementData(VisualReplacement& replacement) {
  if (replacement.hasOriginalMaterialBlockRenderers && IsAlive(replacement.materialPropertyBlockController)) {
    if (replacement.originalMaterialBlockRenderers) {
      std::vector<UnityEngine::Renderer*> aliveRenderers;
      aliveRenderers.reserve(replacement.originalMaterialBlockRenderers.size());
      for (int i = 0; i < replacement.originalMaterialBlockRenderers.size(); i++) {
        auto* renderer = replacement.originalMaterialBlockRenderers[i].unsafePtr();
        if (IsAlive(renderer)) {
          aliveRenderers.emplace_back(renderer);
        }
      }
      auto restoredRenderers = ArrayW<UnityW<UnityEngine::Renderer>>(aliveRenderers.size());
      for (size_t i = 0; i < aliveRenderers.size(); i++) {
        restoredRenderers[i] = aliveRenderers[i];
      }
      replacement.materialPropertyBlockController->____renderers = restoredRenderers;
    } else {
      replacement.materialPropertyBlockController->____renderers =
          ArrayW<UnityW<UnityEngine::Renderer>>(static_cast<il2cpp_array_size_t>(0));
    }
    replacement.materialPropertyBlockController->ApplyChanges();
  }
  for (auto* followedTrail : replacement.followedTrails) {
    if (IsAlive(followedTrail)) {
      followedTrail->Cleanup();
    }
  }
  for (auto* renderer : replacement.disabledRenderers) {
    if (IsAlive(renderer)) {
      renderer->set_enabled(true);
    }
  }
  for (auto* spawned : replacement.spawnedObjects) {
    if (IsAlive(spawned)) {
      UnregisterSyncedObject(spawned);
      UnityEngine::Object::Destroy(spawned);
    }
  }
  for(auto* mesh:replacement.generatedDebrisMeshes)if(IsAlive(mesh))UnityEngine::Object::Destroy(mesh);
  replacement.generatedDebrisMeshes.clear();
  replacement.disabledRenderers.clear();
  replacement.spawnedObjects.clear();
  for(auto* renderer:replacement.replacementRenderers)_personalReflectionBindings.erase(renderer);
  replacement.replacementRenderers.clear();
  replacement.followedTrails.clear();
  replacement.materialPropertyBlockController = nullptr;
  replacement.originalMaterialBlockRenderers = nullptr;
  replacement.hasOriginalMaterialBlockRenderers = false;
  replacement.hasLastSaberColor = false;
  replacement.appliedFingerprint = 0;
  replacement.hasAppliedFingerprint = false;
  replacement.hideOriginal = false;
  replacement.hideOriginalTrails = false;
  replacement.keepStockArrow = false;
  replacement.youAuthoredVisibility = false;
  replacement.youPortalVisibility = false;
  replacement.personalNote = false;
  replacement.personalScaleRoot=nullptr;replacement.personalBodySource=nullptr;
  replacement.personalVisibilityHidden.clear();replacement.personalMarkerTints.clear();
  for(auto const& [transform,position]:replacement.personalCuePositions)
    if(IsAlive(transform))transform->set_localPosition(position);
  for(auto const& [renderer,enabled]:replacement.personalCueEnabled)
    if(IsAlive(renderer))renderer->set_enabled(enabled);
  for(auto const& [go,active]:replacement.personalCueActive)if(IsAlive(go))go->SetActive(active);
  replacement.personalCueActive.clear();
  replacement.personalCuePositions.clear();replacement.personalCueEnabled.clear();
  replacement.stockNoteCues.clear();
  replacement.suppressedPersonalArrows.clear();
}

void Runtime::CacheReplacementRenderers(UnityEngine::GameObject* spawned, VisualReplacement& replacement) {
  if (!IsAlive(spawned)) return;
  auto renderers = spawned->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  replacement.replacementRenderers.reserve(replacement.replacementRenderers.size() + renderers.size());
  for (int i = 0; i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (IsAlive(renderer)) {
      replacement.replacementRenderers.emplace_back(renderer);
    }
  }
}

void Runtime::InstantiateReplacementPrefab(AssignedPrefabInfo const& info,
                                           UnityEngine::Transform* parent,
                                           VisualReplacement& replacement,
                                           float timelineStart) {
  if (!IsAlive(parent)) return;
  auto* prefab = GetAssetAs<UnityEngine::GameObject>(info.asset);
  if (!IsManagedAlive(prefab)) return;
  bool const fluxOutroNote=!UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999" &&
      FluxR100Policy::PreparedBundle(_preloadedBundlePath) && FluxR100Policy::Note(NormalizeAssetKey(info.asset));
  bool const quietFlux=fluxOutroNote && FluxR100Policy::CompactBundle(_preloadedBundlePath);
  // Templates must also be quiet before an active clone gets OnEnable.
  if(quietFlux) {
    for(auto* animator:prefab->GetComponentsInChildren<UnityEngine::Animator*>(true))if(IsAlive(animator))animator->set_enabled(false);
    for(auto* anim:prefab->GetComponentsInChildren<UnityEngine::Animation*>(true))if(IsAlive(anim))anim->set_enabled(false);
  }

  auto* spawned = UnityEngine::Object::Instantiate(prefab);
  if (!IsAlive(spawned)) return;
  // Cross-mod ownership marker used by Quest Noodle's zero-dissolve fallback.
  // The stock note may be hidden, but an authored Vivify replacement must stay
  // alive even when its custom shader intentionally ignores Beat Saber's Cutout.
  bool const authoredYouNote = UsingPcConversion() && !info.asset.starts_with("__vivify_personal/") &&
      LegacyMaps::Key(_selectedLevelPath) == "bs:43a1f" &&
      (info.objectType == "colorNotes" || info.objectType == "burstSliders" || info.objectType == "burstSliderElements") &&
      info.kind != AssignedPrefabKind::Debris;
  if (!authoredYouNote || ((replacement.youAuthoredVisibility||replacement.youPortalVisibility)&&
      YouNotes::OwnedAsset(NormalizeAssetKey(info.asset))))
    spawned->set_name(StringW(std::string("__VivifyReplacement__") + ToStdString(spawned->get_name())));
  CleanCustomObject(spawned);
  bool const borrowed = info.asset.starts_with("__vivify_personal/");
  if (!borrowed) RepairGameObjectMaterials(spawned, info.asset);
  spawned->get_transform()->SetParent(parent, false);

  auto animators = spawned->GetComponentsInChildren<UnityEngine::Animator*>(true);
  for (int i = 0; i < animators.size(); i++) {
    auto* animator = animators[i];
    if (!IsAlive(animator)) continue;
    if(quietFlux) { animator->set_enabled(false); continue; }
    animator->Rebind();
    animator->Update(0.01f);
  }

  if(quietFlux) {
    for(auto* anim:spawned->GetComponentsInChildren<UnityEngine::Animation*>(true))if(IsAlive(anim)){anim->Stop();anim->set_enabled(false);}
  }
  if(fluxOutroNote) SuppressFluxOutroParticles(spawned,true);
  if (!borrowed) {
    NoteTextureCameras(MakeTextureCamerasSingleView(spawned));
    RegisterSingleViewMaterials(spawned);

    if (UsingPcConversion()) NoteReflectionProbes(spawned);
    if (UsingPcConversion()) LoweredGeometry::Prepare(spawned);
    if (UsingPcConversion() || SeparateEye::NativeWireframeDonors()) SeparateEye::RememberRenderers(spawned);
  } else {
    SetLayerRecursively(spawned,parent->get_gameObject()->get_layer());
    // Allow borrowed reflection/PBR materials to use target-scene probes
    // with a skybox fallback, rather than forcing reflection capture globally.
    for(auto* renderer:spawned->GetComponentsInChildren<UnityEngine::Renderer*>(true)){
      if(!IsAlive(renderer))continue;
      bool reflective=false;
      for(auto m:renderer->get_sharedMaterials())if(IsAlive(m.unsafePtr())){
        auto name=ShaderNameForLog(m->get_shader().unsafePtr());
        std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
        if(name.find("reflect")!=std::string::npos||name.find("glass")!=std::string::npos||name.find("pbr")!=std::string::npos||name=="standard")reflective=true;
      }
      if(reflective){
        renderer->set_reflectionProbeUsage(UnityEngine::Rendering::ReflectionProbeUsage(2));
        // One custom probe per donor cube, shared by every borrowed note.
        // Keep its influence volume away from the destination map. Only the
        // borrowed renderers explicitly anchor their reflection sampling here.
        auto source = _personalReflectionCubes.find(info.asset);
        if (source != _personalReflectionCubes.end() && IsAlive(source->second)) try {
          // Beat Saber 1.40.8's generated Renderer bindings omit probeAnchor.
          // Use it only if the underlying managed setter survived stripping.
          static auto const* setProbeAnchor = [] {
            auto const* method = il2cpp_utils::FindMethodUnsafe("UnityEngine", "Renderer", "set_probeAnchor", 1);
            if (!method) (void)0;
            return method;
          }();
          auto* cube = source->second;
          auto [entry,firstAttempt] = _personalReflectionAnchors.try_emplace(cube,nullptr);
          auto& anchor = entry->second;
          if (firstAttempt) {
            anchor = UnityEngine::GameObject::New_ctor(u"Vivify Borrowed Reflection Anchor");
            if (IsAlive(anchor)) {
              anchor->get_transform()->set_position(UnityEngine::Vector3(10000.0f,10000.0f,10000.0f));
              auto* probe = anchor->AddComponent<UnityEngine::ReflectionProbe*>();
              if (IsAlive(probe)) {
                probe->set_mode(UnityEngine::Rendering::ReflectionProbeMode(2)); // Custom
                probe->set_boxProjection(false);
                probe->set_size(UnityEngine::Vector3(1.0f,1.0f,1.0f));
                probe->set_customBakedTexture(cube);
              } else {
                UnityEngine::Object::Destroy(anchor);anchor=nullptr;
              }
            }
          }
          if (IsAlive(anchor)) {
            auto* transform=anchor->get_transform().unsafePtr();
            if(setProbeAnchor) il2cpp_utils::RunMethodRethrow<void>(renderer,setProbeAnchor,transform);
            // Supply the donor cube to the renderer's property block as well.
            // This is per borrowed renderer: never set global RenderSettings or a global cube.
            auto* probe=anchor->GetComponent<UnityEngine::ReflectionProbe*>();
            if(IsAlive(probe)){
              if(!_sharedColorPropertyBlock){auto* created=UnityEngine::MaterialPropertyBlock::New_ctor();if(created)_sharedColorPropertyBlock.emplace(created);}
              if(auto* block=_sharedColorPropertyBlock?_sharedColorPropertyBlock.ptr():nullptr){
                static int const cubeId=UnityEngine::Shader::PropertyToID(u"unity_SpecCube0");
                static int const hdrId=UnityEngine::Shader::PropertyToID(u"unity_SpecCube0_HDR");
                auto hdr=_personalLinearReflectionCubes.contains(cube)?UnityEngine::Vector4(1.f,1.f,0.f,0.f):probe->get_textureHDRDecodeValues();
                _personalReflectionBindings.insert_or_assign(renderer,PersonalReflectionBinding{cube,hdr});
                block->Clear();renderer->GetPropertyBlock(block);block->SetTexture(cubeId,cube);
                block->SetVector(hdrId,hdr);renderer->SetPropertyBlock(block);
              }
            }
            if(setProbeAnchor)renderer->set_reflectionProbeUsage(UnityEngine::Rendering::ReflectionProbeUsage(3)); // Simple
          }
        } catch (...) {
          auto failed = _personalReflectionAnchors.find(source->second);
          if (failed != _personalReflectionAnchors.end()) {
            if (IsAlive(failed->second)) UnityEngine::Object::Destroy(failed->second);
            failed->second=nullptr;
          }
          renderer->set_reflectionProbeUsage(UnityEngine::Rendering::ReflectionProbeUsage(2));
        }
      }
    }
  }
  bool const staticModel = borrowed && GetPersonalDisableAnimations(info.personalChoiceKey);
  if(staticModel){
    // Freeze the initialized animator pose. Keep its skinned meshes and base
    // renderer; do not strip arbitrary shaders or remove model geometry.
    for(auto* animator:spawned->GetComponentsInChildren<UnityEngine::Animator*>(true))
      if(IsAlive(animator))animator->set_speed(0.0f);
    for(auto* anim:spawned->GetComponentsInChildren<UnityEngine::Animation*>(true))
      if(IsAlive(anim)){anim->Stop();anim->set_enabled(false);}
    auto meshes=spawned->GetComponentsInChildren<UnityEngine::MeshRenderer*>(true);
    auto skinned=spawned->GetComponentsInChildren<UnityEngine::SkinnedMeshRenderer*>(true);
    bool hasBody=false;
    for(auto* mesh:meshes)if(IsAlive(mesh)&&mesh->get_enabled()&&mesh->get_gameObject()->get_activeInHierarchy())hasBody=true;
    for(auto* mesh:skinned)if(IsAlive(mesh)&&mesh->get_enabled()&&mesh->get_gameObject()->get_activeInHierarchy())hasBody=true;
    // Don't erase particle-only models: freeze their clocks instead.
    for(auto* particle:spawned->GetComponentsInChildren<UnityEngine::ParticleSystem*>(true))if(IsAlive(particle)){
      if(hasBody)particle->Stop(false,UnityEngine::ParticleSystemStopBehavior::StopEmittingAndClear);
      else particle->Pause(false);
    }
    if(hasBody)for(auto* renderer:spawned->GetComponentsInChildren<UnityEngine::ParticleSystemRenderer*>(true))
      if(IsAlive(renderer))renderer->set_enabled(false);
  }else if(!quietFlux){
    CullOffscreenAnimators(spawned);
    RegisterSyncedObject(spawned, std::isfinite(timelineStart) ? timelineStart : CurrentSongTime(),
                         borrowed && info.objectType=="saber" && info.kind==AssignedPrefabKind::Object, true, fluxOutroNote);
  }
  replacement.spawnedObjects.emplace_back(spawned);
  CacheReplacementRenderers(spawned, replacement);
}

UnityEngine::Color Runtime::GetSaberColor(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber) {
  if (IsAlive(smc) && smc->____colorManager != nullptr) {
    return smc->____colorManager->ColorForSaberType(saber->get_saberType());
  }
  return saber != nullptr && saber->get_saberType().value__ == GlobalNamespace::SaberType::SaberA.value__
      ? UnityEngine::Color(1.0f, 0.0f, 0.0f, 1.0f)
      : UnityEngine::Color(0.0f, 0.55f, 1.0f, 1.0f);
}

UnityEngine::Color Runtime::GetNoteColor(GlobalNamespace::NoteController* noteController) {
  if (IsAlive(noteController)) {
    auto* noteData = noteController->get_noteData();
    if (noteData != nullptr) {
      auto* visuals = noteController->GetComponentInChildren<GlobalNamespace::ColorNoteVisuals*>();
      if (IsAlive(visuals) && visuals->____colorManager != nullptr) {
        return visuals->____colorManager->ColorForType(noteData->get_colorType());
      }
      return noteData->get_colorType().value__ == GlobalNamespace::ColorType::ColorA.value__
          ? UnityEngine::Color(1.0f, 0.0f, 0.0f, 1.0f)
          : UnityEngine::Color(0.0f, 0.55f, 1.0f, 1.0f);
    }
  }
  return UnityEngine::Color(1.0f, 1.0f, 1.0f, 1.0f);
}

void Runtime::ApplyColorToRenderers(std::vector<UnityEngine::Renderer*> const& renderers, UnityEngine::Color color) {
  if (renderers.empty()) return;

  // Unity copies a MaterialPropertyBlock in SetPropertyBlock, so a single
  // mod-lifetime instance can serve notes, sabers and debris. The old path
  // allocated a managed block for every replacement color application.
  if (!_sharedColorPropertyBlock) {
    auto* created = UnityEngine::MaterialPropertyBlock::New_ctor();
    if (created != nullptr) _sharedColorPropertyBlock.emplace(created);
  }
  auto* block = _sharedColorPropertyBlock ? _sharedColorPropertyBlock.ptr() : nullptr;
  if (block == nullptr) return;
  for (auto* renderer : renderers) {
    if (IsAlive(renderer)) {
      // SetPropertyBlock replaces, rather than merges, the renderer's block.
      // Preserve cutout, animation and other mods' per-renderer values.
      block->Clear();
      renderer->GetPropertyBlock(block);
      block->SetColor(ColorPropertyId(), color);
      renderer->SetPropertyBlock(block);
    }
  }
}

void Runtime::ApplySaberReplacementColor(GlobalNamespace::SaberModelController* smc,
                                         GlobalNamespace::Saber* saber,
                                         VisualReplacement& replacement,
                                         bool force) {
  if (!IsAlive(smc) || !IsAlive(saber) || replacement.spawnedObjects.empty()) return;
  auto color = GetSaberColor(smc, saber);
  if (!force && replacement.hasLastSaberColor && NearlySameColor(color, replacement.lastSaberColor)) {
    return;
  }
  ApplyColorToRenderers(replacement.replacementRenderers, color);
  replacement.lastSaberColor = color;
  replacement.hasLastSaberColor = true;
}

void Runtime::UpdateSaberReplacementColors() {
  if (_saberReplacements.empty() || !HasVisualSession() || _isResetting) return;
  PurgeInvalidActiveSabers();
  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  // External custom-saber mods can rebuild their model/trail a few frames after
  // Beat Saber's own saber setup. Reassert often enough that a non-additive
  // Vivify replacement does not leave the external trail visible for half a
  // second, without doing the full hierarchy scan every frame.
  bool const checkIntegrity = frame - _lastSaberIntegrityFrame >= 4;
  if (checkIntegrity) _lastSaberIntegrityFrame = frame;
  for (auto& target : _activeSabers) {
    if (!RefreshSaberRoots(target)) continue;
    auto it = _saberReplacements.find(target.controller);
    if (it != _saberReplacements.end()) {
      if (checkIntegrity && !ReplacementIntact(it->second)) {
        ApplySaberVisuals(target.controller, target.saber,
                          target.replacementParent, target.visualRoot);
      } else {
        if (checkIntegrity) {
          ReassertSaberReplacement(target.controller, target.saber, it->second);
        }
        ApplySaberReplacementColor(target.controller, target.saber, it->second);
      }
    }
  }
}

void Runtime::ReassertSaberReplacement(GlobalNamespace::SaberModelController* smc,
                                       GlobalNamespace::Saber* saber,
                                       VisualReplacement& replacement) {
  if (!IsAlive(smc) || !IsAlive(saber)) return;
  auto* replacementParent = SaberReplacementParent(saber, smc, nullptr);
  auto* visualRoot = SaberVisualRoot(smc, nullptr, replacementParent);
  if (!IsAlive(replacementParent) || !IsAlive(visualRoot)) return;

  for (auto* spawned : replacement.spawnedObjects) {
    if (!IsAlive(spawned)) continue;
    auto* transform = spawned->get_transform().unsafePtr();
    if (!IsAlive(transform)) continue;

    // The FollowedSaberTrail component samples endpoints in world space using
    // the stable Saber transform, so its owner belongs under the Saber just
    // like every other Vivify replacement. The actual SaberTrailRenderer mesh
    // is intentionally world-rooted inside FollowedSaberTrail.
    if (transform->get_parent().unsafePtr() != replacementParent) {
      transform->SetParent(replacementParent, false);
    }
  }

  auto isReplacementRenderer = [&replacement](UnityEngine::Renderer* candidate) {
    return std::find(replacement.replacementRenderers.begin(),
                     replacement.replacementRenderers.end(), candidate) !=
           replacement.replacementRenderers.end();
  };
  for (auto* renderer : replacement.disabledRenderers) {
    if (IsAlive(renderer) && renderer->get_enabled() && !isReplacementRenderer(renderer)) {
      renderer->set_enabled(false);
    }
  }
  if (replacement.hideOriginal) {
    // A non-additive Vivify saber replaces the complete visible saber, not just
    // Beat Saber's stock SaberModelController subtree. Custom-saber mods attach
    // their model as a sibling under the stable Saber root, so scanning only
    // the stock controller leaves that model visible and allows it to rebuild
    // over Vivify later. Hide newly-created external renderers without touching
    // any renderer owned by the Vivify replacement.
    auto hideExternalRenderersUnder = [&](UnityEngine::Transform* root) {
      if (!IsAlive(root)) return;
      auto rootRenderers = root->get_gameObject()->GetComponentsInChildren<UnityEngine::Renderer*>(true);
      for (auto* renderer : rootRenderers) {
        if (!IsAlive(renderer) || !renderer->get_enabled() || isReplacementRenderer(renderer)) continue;
        renderer->set_enabled(false);
        if (std::find(replacement.disabledRenderers.begin(), replacement.disabledRenderers.end(), renderer) ==
            replacement.disabledRenderers.end()) {
          replacement.disabledRenderers.emplace_back(renderer);
        }
      }
    };
    hideExternalRenderersUnder(visualRoot);
    if (replacementParent != visualRoot) hideExternalRenderersUnder(replacementParent);
  }

  if (replacement.hideOriginalTrails) {
    // Trail-only assignments must not hide an external saber model, but they
    // must continue suppressing stock and custom-saber trail renderers if a
    // separate mod recreates them after Vivify's initial replacement.
    auto hideForeignTrailsUnder = [&](UnityEngine::Transform* root) {
      if (!IsAlive(root)) return;
      auto trails = root->get_gameObject()->GetComponentsInChildren<GlobalNamespace::SaberTrail*>(true);
      for (auto* trail : trails) {
        if (!IsAlive(trail) || OwnsSaberTrail(trail)) continue;
        auto* trailRenderer = trail->____trailRenderer.unsafePtr();
        auto* meshRenderer = IsAlive(trailRenderer) ? trailRenderer->____meshRenderer.unsafePtr() : nullptr;
        if (!IsAlive(meshRenderer) || !meshRenderer->get_enabled() || isReplacementRenderer(meshRenderer)) continue;
        meshRenderer->set_enabled(false);
        if (std::find(replacement.disabledRenderers.begin(), replacement.disabledRenderers.end(), meshRenderer) ==
            replacement.disabledRenderers.end()) {
          replacement.disabledRenderers.emplace_back(meshRenderer);
        }
      }
    };
    hideForeignTrailsUnder(visualRoot);
    if (replacementParent != visualRoot) hideForeignTrailsUnder(replacementParent);
  }
}

// Compute the model's height along the note's own Y axis. World AABBs
// include the note's cut rotation, so their Y extent is not its thickness.
struct PersonalVisualHeight {
  float min=std::numeric_limits<float>::infinity();
  float max=-std::numeric_limits<float>::infinity();
  float minX=std::numeric_limits<float>::infinity(),maxX=-std::numeric_limits<float>::infinity();
  float minZ=std::numeric_limits<float>::infinity(),maxZ=-std::numeric_limits<float>::infinity();
  float area=0.f;
  void Add(UnityEngine::Renderer* renderer, UnityEngine::Transform* parent, bool cue=false) {
    if (!IsManagedAlive(renderer) || (!cue&&!renderer->get_enabled())) return;
    auto* go=renderer->get_gameObject().unsafePtr();
    if (!IsManagedAlive(go)) return; // the note may still be inactive during pooled Init
    UnityEngine::Mesh* mesh=nullptr;
    if (auto* skin=il2cpp_utils::try_cast<UnityEngine::SkinnedMeshRenderer>(renderer).value_or(nullptr);IsManagedAlive(skin))
      mesh=skin->get_sharedMesh().unsafePtr();
    else if (il2cpp_utils::try_cast<UnityEngine::MeshRenderer>(renderer).value_or(nullptr)) {
      auto* filter=go->GetComponent<UnityEngine::MeshFilter*>();
      if (IsManagedAlive(filter)) mesh=filter->get_sharedMesh().unsafePtr();
    }
    if (!IsManagedAlive(mesh)) return;
    auto* tr=go->get_transform().unsafePtr();
    if (!IsManagedAlive(tr)) return;
    auto bounds=mesh->get_bounds();auto center=bounds.get_center();auto extent=bounds.get_extents();
    PersonalVisualHeight sample;
    for (int i=0;i<8;i++) {
      auto point=UnityEngine::Vector3(center.x+((i&1)?extent.x:-extent.x),center.y+((i&2)?extent.y:-extent.y),center.z+((i&4)?extent.z:-extent.z));
      auto p=parent->InverseTransformPoint(tr->TransformPoint(point));
      if (!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)) return;
      sample.min=std::min(sample.min,p.y);sample.max=std::max(sample.max,p.y);
      sample.minX=std::min(sample.minX,p.x);sample.maxX=std::max(sample.maxX,p.x);
      sample.minZ=std::min(sample.minZ,p.z);sample.maxZ=std::max(sample.maxZ,p.z);
    }
    float const width=sample.maxX-sample.minX, depth=sample.maxZ-sample.minZ;
    // Real body has 3D extent. Ignore thin arrow/dot planes and tiny trim;
    // for a cue we deliberately allow a flat mesh.
    if(cue){*this=sample;return;}
    if(width<=.0001f||depth<=.0001f||sample.max-sample.min<=.0001f)return;
    // Body selection by footprint, not combined bounds of particle/VFX pieces.
    sample.area=width*depth;
    if(sample.area>area)*this=sample;
  }
  float Width()const{return maxX-minX;}
};
static bool IsPersonalDotRenderer(UnityEngine::Renderer* renderer){
  if(!IsManagedAlive(renderer))return false;
  auto* go=renderer->get_gameObject().unsafePtr();if(!IsManagedAlive(go))return false;
  auto markerName=[](std::string name){
    // Recognize explicit marker object/mesh names, not an arbitrary shader
    // containing "dot" (which may draw the whole body including a baked dot).
    std::string compact;
    for(unsigned char c:name)if(std::isalnum(c))compact.push_back(char(std::tolower(c)));
    while(!compact.empty()&&std::isdigit(static_cast<unsigned char>(compact.back())))compact.pop_back();
    return compact=="dot"||compact=="circle"||compact=="dotmesh"||compact=="circlemesh"||
        compact=="notedot"||compact=="notecircle"||compact=="dotrenderer"||compact=="circlerenderer"||
        compact=="notedotmesh"||compact=="notecirclemesh"||compact=="chaincircle"||compact=="chaindot";
  };
  if(markerName(ToStdString(go->get_name())))return true;
  if(auto* filter=go->GetComponent<UnityEngine::MeshFilter*>();IsManagedAlive(filter)){
    auto* mesh=filter->get_sharedMesh().unsafePtr();
    if(IsManagedAlive(mesh)&&markerName(ToStdString(mesh->get_name())))return true;
  }
  return false;
}

static bool ExplicitlyMarkerless(std::string_view asset) {
  auto slash=asset.find_last_of("/\\");if(slash!=std::string_view::npos)asset.remove_prefix(slash+1);
  auto dot=asset.find_last_of('.');if(dot!=std::string_view::npos)asset=asset.substr(0,dot);
  std::string stem;for(unsigned char c:asset)if(std::isalnum(c))stem+=char(std::tolower(c));
  return BorrowedModelPolicy::Markerless(stem);
}

void Runtime::ReplaceNoteVisuals(GlobalNamespace::NoteController* noteController,
                                 std::vector<AssignedPrefabInfo*> const& infos) {
  if (GetDisableCustomNoteVisuals() || ShouldDisableVisualsForMultiplayer()) return;
  RestoreNoteVisuals(noteController);
  if (!IsAlive(noteController) || infos.empty()) return;
  UnityEngine::Transform* replacementParent = GetReplacementParent(noteController);
  if (!IsAlive(replacementParent)) return;
  std::vector<AssignedPrefabInfo*> validInfos = GetValidPrefabInfos(infos);
  if (validInfos.empty()) {

    (void)0;
    return;
  }

  // Preserve note readability while the replacement is being constructed and
  // when an authored replacement intentionally leaves stock geometry visible.

  VisualReplacement replacement;
  bool const requestedHideOriginal = ShouldHideOriginal(validInfos);
  auto originalRenderers = noteController->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  auto* noteData=noteController->get_noteData();
  bool const personal=std::all_of(validInfos.begin(),validInfos.end(),[](auto* i){return i&&i->asset.starts_with("__vivify_personal/");});
  bool const authoredYou=!personal&&UsingPcConversion()&&LegacyMaps::Key(_selectedLevelPath)=="bs:43a1f";
  replacement.youPortalVisibility=authoredYou&&std::any_of(validInfos.begin(),validInfos.end(),[](auto* i){return i&&!i->additive&&NormalizeAssetKey(i->asset)==YouNotes::Portal;});
  replacement.youAuthoredVisibility=authoredYou&&!replacement.youPortalVisibility&&
      (HasYouLiteralTrack(noteData,"outroNote")||std::any_of(validInfos.begin(),validInfos.end(),[&](auto* i){
        if(!i||i->additive)return false;auto asset=NormalizeAssetKey(i->asset);
        return asset==YouNotes::Chain||asset==YouNotes::Link||(asset==YouNotes::Glass&&noteData&&YouNotes::AtBeat(noteData->get_beat(),"colorNotes",false));
      }));
  bool const link=noteData&&PersonalNoteVariants::IsChainLink(noteData->get_gameplayType().value__,noteData->get_scoringType().value__);
  bool const head=noteData&&PersonalNoteVariants::IsChainHead(noteData->get_gameplayType().value__,noteData->get_scoringType().value__);
  bool const dot=noteData&&!head&&!link&&noteData->get_gameplayType()==GlobalNamespace::NoteData_GameplayType::Normal&&noteData->get_cutDirection().value__==GlobalNamespace::NoteCutDirection::Any.value__;
  bool const fallback=personal&&std::all_of(validInfos.begin(),validInfos.end(),[](auto* i){return i->objectType=="colorNotes";});
  bool const synthDirectionless=fallback&&(dot||link)&&std::any_of(validInfos.begin(),validInfos.end(),[](auto* i){return i->kind==AssignedPrefabKind::Object;});
  replacement.personalNote=personal;
  if(personal&&noteData){replacement.personalGameplayType=noteData->get_gameplayType().value__;replacement.personalScoringType=noteData->get_scoringType().value__;replacement.personalCutDirection=noteData->get_cutDirection().value__;}
  bool const synthChain=personal&&(head||link)&&requestedHideOriginal;
  // Authored dot prefabs (e.g. Perfect Pair) retain their authored symbol.
  // Collect stock cues provisionally, then decide after inspecting the donor.
  bool const normalDirectionalDonor=fallback&&std::any_of(validInfos.begin(),validInfos.end(),[](auto* i){return i->kind==AssignedPrefabKind::Object;});
  bool useStockCircle=personal&&requestedHideOriginal&&((dot&&normalDirectionalDonor)||link);
  // Read the stock marker arrays before spawning anything. Keep the actual
  // game-owned circle, with its normal material and dissolve behavior.
  std::vector<UnityEngine::Renderer*> stockCircles,stockArrows;
  if(useStockCircle||synthChain) {
    for(auto* visuals:noteController->GetComponentsInChildren<GlobalNamespace::ColorNoteVisuals*>(true))if(IsAlive(visuals)){
      if(visuals->____circleMeshRenderers)for(auto cue:visuals->____circleMeshRenderers)if(IsAlive(cue.unsafePtr())&&std::find(stockCircles.begin(),stockCircles.end(),cue.unsafePtr())==stockCircles.end())stockCircles.push_back(cue.unsafePtr());
      if(visuals->____arrowMeshRenderers)for(auto cue:visuals->____arrowMeshRenderers)if(IsAlive(cue.unsafePtr())&&std::find(stockArrows.begin(),stockArrows.end(),cue.unsafePtr())==stockArrows.end())stockArrows.push_back(cue.unsafePtr());
    }
    if(stockCircles.empty())for(auto* renderer:originalRenderers)if(IsAlive(renderer)&&IsPersonalDotRenderer(renderer))stockCircles.push_back(renderer);
  }
  for (auto* info : validInfos) {
    InstantiateReplacementPrefab(*info, replacementParent, replacement);
  }
  if(useStockCircle || synthChain){
    auto rejectSynth=[&](){for(auto* spawned:replacement.spawnedObjects)if(IsAlive(spawned)) {spawned->SetActive(false);if(auto* tr=spawned->get_transform().unsafePtr();IsAlive(tr))tr->SetParent(nullptr,false);}RestoreReplacementData(replacement);};
    bool separateArrow=false,separateDot=false,body=false;
    for(auto* renderer:replacement.replacementRenderers)if(IsAlive(renderer)&&renderer->get_enabled()){
      if(IsNoteArrowRenderer(renderer)) separateArrow=true;
      else if(IsPersonalDotRenderer(renderer)) separateDot=true;
      else if((il2cpp_utils::try_cast<UnityEngine::MeshRenderer>(renderer).value_or(nullptr)||il2cpp_utils::try_cast<UnityEngine::SkinnedMeshRenderer>(renderer).value_or(nullptr)))body=true;
    }
    // The user's existing per-kit stock-arrow opt-in can identify a model
    // without an authored arrow. Otherwise do not guess at baked symbols.
    bool const declaredArrowless=std::all_of(validInfos.begin(),validInfos.end(),[](auto* i){return i->kind!=AssignedPrefabKind::Object||GetPersonalStockArrow(i->personalChoiceKey)||ExplicitlyMarkerless(i->asset);});
    bool const authoredDot=std::any_of(validInfos.begin(),validInfos.end(),[](auto* i){return i->kind==AssignedPrefabKind::AnyDirectionObject;});
    // An arrow renderer on an authored dot prefab does not establish that its
    // dot is separate (the arrow may be an unused/inactive sibling).
    bool const removableMarker=separateDot||(!authoredDot&&separateArrow);
    useStockCircle=useStockCircle&&PersonalNoteVariants::WantsStockCircle(dot,link,normalDirectionalDonor,removableMarker,declaredArrowless);
    if(!body||(synthDirectionless&&!separateArrow&&!separateDot&&!declaredArrowless)){
      rejectSynth();return;
    }
    if(useStockCircle){
      // Never retain an identifiable donor arrow or separate donor dot when
      // the actual game-owned circle is being used.
      stockCircles.erase(std::remove_if(stockCircles.begin(),stockCircles.end(),[&](auto* cue){
        auto* go=IsAlive(cue)?cue->get_gameObject().unsafePtr():nullptr;
        if(!IsAlive(go))return true;
        auto* tr=go->get_transform().unsafePtr();
        if(!IsAlive(tr)||tr==replacementParent||tr==noteController->get_transform().unsafePtr())return true;
        // Reject inactive ancestors inside the note, rather than waking an
        // entire stock subtree. The pooled note root itself may be inactive.
        for(auto* p=tr->get_parent().unsafePtr();IsAlive(p)&&p!=noteController->get_transform().unsafePtr()&&p!=replacementParent;p=p->get_parent().unsafePtr())
          if(!p->get_gameObject()->get_activeSelf())return true;
        if(!go->get_activeSelf()&&go->template GetComponentsInChildren<UnityEngine::Renderer*>(true).size()!=1)return true;
        return false;
      }),stockCircles.end());
      if(stockCircles.empty()){rejectSynth();return;}
      for(auto* renderer:replacement.replacementRenderers)if(IsAlive(renderer)&&(IsNoteArrowRenderer(renderer)||IsPersonalDotRenderer(renderer))){renderer->set_enabled(false);replacement.suppressedPersonalArrows.push_back(renderer);}
      replacement.stockNoteCues=stockCircles;
    }
    PersonalVisualHeight stock,custom;
    for(auto* renderer:originalRenderers)if(IsAlive(renderer)&&!IsNoteArrowRenderer(renderer)&&!IsPersonalDotRenderer(renderer)&&
        std::find(stockCircles.begin(),stockCircles.end(),renderer)==stockCircles.end()&&
        std::find(stockArrows.begin(),stockArrows.end(),renderer)==stockArrows.end())stock.Add(renderer,replacementParent);
    for(auto* renderer:replacement.replacementRenderers)if(IsAlive(renderer)&&!IsNoteArrowRenderer(renderer)&&!IsPersonalDotRenderer(renderer))custom.Add(renderer,replacementParent);
    if(synthChain){
      auto const xAxis=replacementParent->TransformVector(UnityEngine::Vector3(1.f,0.f,0.f));
      auto const yAxis=replacementParent->TransformVector(UnityEngine::Vector3(0.f,1.f,0.f));
      auto length=[](UnityEngine::Vector3 v){return std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);};
      auto fit=PersonalNoteVariants::FitChainHeight(head,stock.min,stock.max,stock.Width(),custom.min,custom.max,custom.Width(),length(xAxis),length(yAxis));
      if(!fit){rejectSynth();return;}
      if(std::abs(fit->scale-1.f)>.0001f||std::abs(fit->offset)>.0001f){
        // Scale a visual-only wrapper in note space, so even rotated prefab
        // roots are compressed on the correct axis. Leave colliders/stock cues
        // and the note controller unchanged. The wrapper shares pool cleanup.
        auto* wrapper=UnityEngine::GameObject::New_ctor(u"__VivifyReplacement__ChainSize");
        if(!IsAlive(wrapper)){rejectSynth();return;}
        auto* tr=wrapper->get_transform().unsafePtr();
        tr->SetParent(replacementParent,false);
        wrapper->set_layer(replacementParent->get_gameObject()->get_layer());
        for(auto* spawned:replacement.spawnedObjects)if(IsAlive(spawned))spawned->get_transform()->SetParent(tr,false);
        tr->set_localScale(UnityEngine::Vector3(1.f,fit->scale,1.f));
        tr->set_localPosition(UnityEngine::Vector3(0.f,fit->offset,0.f));
        replacement.spawnedObjects.emplace_back(wrapper);
      }
      (void)0;
    }
    // Keep the real stock circle, not an imitation. Correct its position only
    // if the custom body would otherwise bury it. Avoid changing a transform
    // that owns other renderers or the controller itself.
    if(useStockCircle)for(auto* cue:replacement.stockNoteCues)if(IsAlive(cue)){
      auto* go=cue->get_gameObject().unsafePtr();auto* tr=IsAlive(go)?go->get_transform().unsafePtr():nullptr;
      if(!IsAlive(tr))continue;
      if(!go->get_activeSelf()){replacement.personalCueActive.emplace_back(go,false);go->SetActive(true);}
      bool const enabled=cue->get_enabled();replacement.personalCueEnabled.emplace_back(cue,enabled);
      if(!enabled)cue->set_enabled(true);
      PersonalVisualHeight marker;marker.Add(cue,replacementParent,true);
      if(!std::isfinite(marker.minZ)||!std::isfinite(marker.maxZ)||stock.area<=0.f||custom.area<=0.f||tr==replacementParent||tr==noteController->get_transform().unsafePtr()||go->GetComponentsInChildren<UnityEngine::Renderer*>(true).size()!=1)continue;
      float center=(marker.minZ+marker.maxZ)*.5f;
      float sign=center<(stock.minZ+stock.maxZ)*.5f?-1.f:1.f;
      float front=sign<0?custom.minZ:custom.maxZ;
      float shift=sign*std::max(0.f,sign*(front-center)+.002f);
      if(std::abs(shift)>.0001f&&std::abs(shift)<stock.Width()){
        auto* cueParent=tr->get_parent().unsafePtr();if(!IsAlive(cueParent))continue;
        auto pos=replacementParent->InverseTransformPoint(tr->get_position());pos.z+=shift;
        replacement.personalCuePositions.emplace_back(tr,tr->get_localPosition());
        tr->set_localPosition(cueParent->InverseTransformPoint(replacementParent->TransformPoint(pos)));
      }
    }
  }
  // Keeping Beat Saber's original renderer together with a valid custom renderer makes
  // duplicated/striped notes when a non-additive replacement is active. Preserve the stock
  // note only when the replacement produced no live renderer at all.
  bool const hideOriginal = requestedHideOriginal && !replacement.replacementRenderers.empty();
  replacement.keepStockArrow=personal&&hideOriginal&&noteData&&!link&&(noteData->get_gameplayType()==GlobalNamespace::NoteData_GameplayType::Normal||head)&&
      noteData->get_cutDirection().value__!=GlobalNamespace::NoteCutDirection::Any.value__&&
      std::any_of(validInfos.begin(),validInfos.end(),[](auto* i){return i&&(GetPersonalStockArrow(i->personalChoiceKey)||ExplicitlyMarkerless(i->asset));});
  (void)0;
  if (replacement.spawnedObjects.empty() && replacement.disabledRenderers.empty()) {
    (void)0;
    return;
  }

  if (!personal && UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath) == "bs:43a1f") {
    for (auto* renderer : replacement.replacementRenderers) if (IsYouDissolveShader(renderer,replacement.youAuthoredVisibility||replacement.youPortalVisibility))
      replacement.youDissolveTargets.emplace_back(renderer,IsNoteArrowRenderer(renderer));
    for (auto* renderer : originalRenderers) if (IsAlive(renderer)) {
      if (IsNoteArrowRenderer(renderer)) { if (!replacement.youArrowSource) replacement.youArrowSource=renderer; }
      else if (!replacement.youBodySource) replacement.youBodySource=renderer;
    }
    replacement.youDissolve = !replacement.youDissolveTargets.empty() && (replacement.youAuthoredVisibility||IsAlive(replacement.youBodySource));
  }
  auto* mpb = GetReplacementMaterialPropertyBlockController(noteController, replacementParent);
  if(personal && hideOriginal && IsAlive(mpb) && mpb->____renderers) {
    for(auto item:mpb->____renderers)if(IsAlive(item.unsafePtr())&&!IsNoteArrowRenderer(item.unsafePtr())&&!IsPersonalDotRenderer(item.unsafePtr())) {
      replacement.personalBodySource=item.unsafePtr();break;
    }
    if(IsAlive(replacement.personalBodySource)) {
      // Isolated scale wrapper: note hitbox and stock directional cues never
      // inherit this transform. Center is measured in note-local coordinates.
      PersonalVisualHeight body;
      for(auto* renderer:replacement.replacementRenderers)if(IsAlive(renderer)&&!IsNoteArrowRenderer(renderer)&&!IsPersonalDotRenderer(renderer))body.Add(renderer,replacementParent);
      if(std::isfinite(body.min)&&std::isfinite(body.max)&&body.area>0.f) {
        auto* root=UnityEngine::GameObject::New_ctor(u"__VivifyReplacement__Visibility");
        if(IsAlive(root)) {
          root->set_layer(replacementParent->get_gameObject()->get_layer());
          auto* tr=root->get_transform().unsafePtr();tr->SetParent(replacementParent,false);
          for(auto* obj:replacement.spawnedObjects)if(IsAlive(obj)&&obj->get_transform()->get_parent().unsafePtr()==replacementParent)obj->get_transform()->SetParent(tr,false);
          replacement.spawnedObjects.emplace_back(root);replacement.personalScaleRoot=tr;
          replacement.personalScaleCenter=UnityEngine::Vector3((body.minX+body.maxX)*.5f,(body.min+body.max)*.5f,(body.minZ+body.maxZ)*.5f);
        }
      }
    }
    // Capture only discrete marker materials; never recolor an integrated
    // body submesh as an arrow. Neutral authored markers retain their hue.
    std::optional<UnityEngine::Color> bodyColor;
    for(auto* renderer:replacement.replacementRenderers)if(IsAlive(renderer)&&!IsNoteArrowRenderer(renderer)&&!IsPersonalDotRenderer(renderer))for(auto m:renderer->get_sharedMaterials())if(IsAlive(m.unsafePtr())&&m->HasProperty(u"_Color")) {
      auto c=m->GetColor(u"_Color");if(BorrowedModelPolicy::Chromatic(c.r,c.g,c.b))bodyColor=c;
    }
    auto choices=EffectivePersonalModelSelections();bool shared=!choices[0].empty()&&choices[0]==choices[3];
    for(auto* renderer:replacement.replacementRenderers)if(IsAlive(renderer)&&(IsNoteArrowRenderer(renderer)||IsPersonalDotRenderer(renderer))) {
      auto mats=renderer->get_sharedMaterials();if(!mats||mats.size()!=1||!IsAlive(mats[0].unsafePtr()))continue;
      for(auto name:{u"_ArrowColor",u"_DotColor",u"_MarkerColor",u"_Color"}) {
        auto* mat=mats[0].unsafePtr();if(!mat->HasProperty(StringW(name)))continue;
        auto c=mat->GetColor(StringW(name));bool chromatic=BorrowedModelPolicy::Chromatic(c.r,c.g,c.b);
        bool follow=chromatic&&((bodyColor&&BorrowedModelPolicy::SameHue(c.r,c.g,c.b,bodyColor->r,bodyColor->g,bodyColor->b))||(shared&&std::u16string_view(name)==u"_Color"));
        replacement.personalMarkerTints.push_back({renderer,UnityEngine::Shader::PropertyToID(StringW(name)),c,follow});break;
      }
    }
  }
  if (IsAlive(mpb)) {
    if (replacement.youDissolve && mpb->____renderers) {
      for (auto r : mpb->____renderers) if (IsAlive(r.unsafePtr()) && !IsNoteArrowRenderer(r.unsafePtr())) {
        replacement.youBodySource=r.unsafePtr();break;
      }
    }
    ApplyReplacementRenderersToMaterialBlock(mpb, replacement, hideOriginal);
  }
  if (hideOriginal) {
    if(replacement.keepStockArrow||!replacement.stockNoteCues.empty()){
      for(auto* renderer:originalRenderers)if(IsAlive(renderer)&&renderer->get_enabled()&&
          !(replacement.keepStockArrow&&IsNoteArrowRenderer(renderer))&&
          std::find(replacement.stockNoteCues.begin(),replacement.stockNoteCues.end(),renderer)==replacement.stockNoteCues.end()){
        renderer->set_enabled(false);replacement.disabledRenderers.emplace_back(renderer);
      }
    }else DisableOriginalRenderers(originalRenderers, replacement);
  }
  (void)0;
  replacement.hideOriginal = hideOriginal;
  replacement.appliedFingerprint = ComputePrefabFingerprint(infos);
  if(personal&&noteData){FingerprintValue(replacement.appliedFingerprint,noteData->get_gameplayType().value__);FingerprintValue(replacement.appliedFingerprint,noteData->get_scoringType().value__);FingerprintValue(replacement.appliedFingerprint,noteData->get_cutDirection().value__);}
  replacement.hasAppliedFingerprint = true;
  _noteReplacements[noteController] = std::move(replacement);
}

void Runtime::TrackSaberModel(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber,
                              UnityEngine::Transform* initParent) {

  if (!_selectedMapHasVivifyRequirement && (_personalAssignments.empty() || !HasPersonalModelAssets())) return;
  if (!IsAlive(smc) || !IsAlive(saber)) return;

  // Keep the model parent separate from the root whose existing renderers are
  // considered "the original saber". Desktop Vivify parents replacements to
  // the actual Saber transform, but captures/hides renderers from
  // SaberModelController.transform.parent so sibling custom-saber models are
  // included too.
  UnityEngine::Transform* replacementParent = SaberReplacementParent(saber, smc, initParent);
  UnityEngine::Transform* visualRoot = SaberVisualRoot(smc, initParent, replacementParent);
  if (!IsAlive(replacementParent) || !IsAlive(visualRoot)) return;
  (void)0;
  PurgeInvalidActiveSabers();
  // A custom-saber provider can create another SaberModelController for the
  // same physical Saber. Track one visual owner per Saber, not one per
  // controller, otherwise Vivify can create two replacements/trails for one
  // blade and later restore the wrong one.
  auto existing = std::find_if(_activeSabers.begin(), _activeSabers.end(), [saber, smc](ActiveSaberVisual const& target) {
    return target.saber == saber || target.controller == smc;
  });
  if (existing == _activeSabers.end()) {
    _activeSabers.push_back(ActiveSaberVisual{
        .controller = smc,
        .saber = saber,
        .replacementParent = replacementParent,
        .visualRoot = visualRoot});
  } else {
    if (existing->controller != smc) {
      RestoreSaberVisuals(existing->controller);
      existing->controller = smc;
    }
    existing->saber = saber;
    existing->replacementParent = replacementParent;
    existing->visualRoot = visualRoot;
  }

  if (IsQuestXrRuntime()) {
    // Custom-saber mods often finish replacing/reparenting SaberModelController
    // a few frames after its Init callback. Instantiating Vivify's replacement
    // inside that same callback races the other mod and can leave us holding
    // destroyed renderers/trails (or crash outright). Record the stable Saber
    // root now and apply after the hierarchy has settled, with the existing
    // bounded retry window covering late custom-saber rebuilds.
    int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
    int const applyFrame = frame + 8;
    if (_deferredSaberVisualsUntilFrame < 0 ||
        applyFrame < _deferredSaberVisualsUntilFrame) {
      _deferredSaberVisualsUntilFrame = applyFrame;
    }
    _saberVisualRetryUntilFrame = std::max(_saberVisualRetryUntilFrame, frame + 300);
    (void)0;
    return;
  }

  ApplySaberVisuals(smc, saber, replacementParent, visualRoot);
}

void Runtime::ApplySaberVisualsToActive() {
  PurgeInvalidActiveSabers();
  for (auto& target : _activeSabers) {
    if (!RefreshSaberRoots(target)) continue;
    ApplySaberVisuals(target.controller, target.saber,
                      target.replacementParent, target.visualRoot);
  }
}

void Runtime::ApplySaberVisuals(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber,
                                UnityEngine::Transform* replacementParent, UnityEngine::Transform* visualRoot) {
  if (!IsAlive(smc) || !IsAlive(saber) || !IsAlive(replacementParent) || !IsAlive(visualRoot) ||
      !HasVisualSession() || _isResetting) {
    RestoreSaberVisuals(smc);
    return;
  }
  int type = (int)saber->get_saberType();
  auto modelInfos = FindAssignedSaberPrefabs(type);
  auto trailInfos = FindAssignedSaberTrailPrefabs(type);
  auto existing = _saberReplacements.find(smc);
  if (existing != _saberReplacements.end() &&
      existing->second.hasAppliedFingerprint &&
      existing->second.appliedFingerprint == ComputeSaberFingerprint(modelInfos, trailInfos) &&
      ReplacementIntact(existing->second)) {
    ReassertSaberReplacement(smc, saber, existing->second);
    ApplySaberReplacementColor(smc, saber, existing->second, true);
    return;
  }
  RestoreSaberVisuals(smc);
  auto validModelInfos = GetValidPrefabInfos(modelInfos);
  auto validTrailInfos = GetValidPrefabInfos(trailInfos);
  if (validModelInfos.empty() && validTrailInfos.empty()) {
    if (!modelInfos.empty() || !trailInfos.empty()) {
      (void)0;
    }
    return;
  }

  VisualReplacement replacement;
  // Snapshot everything visible under the stable Saber root before Vivify adds
  // its own model. This includes stock renderers and external custom-saber
  // models, while guaranteeing we never accidentally disable the new Vivify
  // replacement itself.
  std::vector<UnityEngine::Renderer*> preexistingSaberRenderers;
  auto collectSaberRenderers = [&](UnityEngine::Transform* root) {
    if (!IsAlive(root)) return;
    auto renderers = root->get_gameObject()->GetComponentsInChildren<UnityEngine::Renderer*>(true);
    for (auto* renderer : renderers) {
      if (IsAlive(renderer) &&
          std::find(preexistingSaberRenderers.begin(), preexistingSaberRenderers.end(), renderer) ==
              preexistingSaberRenderers.end()) {
        preexistingSaberRenderers.emplace_back(renderer);
      }
    }
  };
  collectSaberRenderers(visualRoot);
  if (replacementParent != visualRoot) collectSaberRenderers(replacementParent);
  for (auto* info : validModelInfos) {
    InstantiateReplacementPrefab(*info, replacementParent, replacement);
  }
  bool const hideOriginal = ShouldHideOriginal(validModelInfos) &&
                            !replacement.replacementRenderers.empty();
  if (hideOriginal) DisableOriginalRenderers(preexistingSaberRenderers, replacement);
  ApplySaberTrailVisuals(smc, saber, validTrailInfos, replacement, replacementParent, visualRoot);
  ApplySaberReplacementColor(smc, saber, replacement, true);
  (void)0;
  if (!replacement.spawnedObjects.empty() || !replacement.disabledRenderers.empty()) {
    replacement.hideOriginal = hideOriginal;
    replacement.appliedFingerprint = ComputeSaberFingerprint(modelInfos, trailInfos);
    replacement.hasAppliedFingerprint = true;
    _saberReplacements[smc] = std::move(replacement);
  }
}

GlobalNamespace::SaberTrailRenderer* Runtime::FindSaberTrailRendererPrefab(GlobalNamespace::SaberModelController* smc) {
  auto prefabOf = [this](ArrayW<GlobalNamespace::SaberTrail*> trails) -> GlobalNamespace::SaberTrailRenderer* {
    if (!trails) return nullptr;
    for (int i = 0; i < trails.size(); i++) {
      auto* trail = trails[i];
      if (!IsAlive(trail) || OwnsSaberTrail(trail)) continue;
      auto* prefab = trail->____trailRendererPrefab.unsafePtr();
      if (IsAlive(prefab)) return prefab;
    }
    return nullptr;
  };
  if (IsAlive(smc)) {
    if (auto* prefab = prefabOf(smc->GetComponentsInChildren<GlobalNamespace::SaberTrail*>(true))) return prefab;
  }
  if (auto* prefab = prefabOf(UnityEngine::Resources::FindObjectsOfTypeAll<GlobalNamespace::SaberTrail*>())) {
    return prefab;
  }
  auto renderers = UnityEngine::Resources::FindObjectsOfTypeAll<GlobalNamespace::SaberTrailRenderer*>();
  for (int i = 0; renderers && i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (IsAlive(renderer) && IsAlive(renderer->____meshRenderer.unsafePtr())) return renderer;
  }
  return nullptr;
}

void Runtime::ApplySaberTrailVisuals(GlobalNamespace::SaberModelController* smc, GlobalNamespace::Saber* saber,
                                     std::vector<AssignedPrefabInfo*> const& infos,
                                     VisualReplacement& replacement,
                                     UnityEngine::Transform* replacementParent,
                                     UnityEngine::Transform* visualRoot) {
  if (infos.empty() || !IsAlive(smc)) return;
  (void)0;
  auto* sourceTrail = smc->____saberTrail.unsafePtr();
  bool const hasOwnTrail = IsAlive(sourceTrail) && sourceTrail->____movementData != nullptr &&
      IsAlive(sourceTrail->____trailRendererPrefab.unsafePtr()) && IsAlive(sourceTrail->____trailRenderer.unsafePtr());
  auto* fallbackPrefab = hasOwnTrail ? nullptr : FindSaberTrailRendererPrefab(smc);
  (void)0;
  if (!hasOwnTrail && (!IsAlive(saber) || !IsAlive(fallbackPrefab))) {(void)0;return;}
  if (!IsAlive(replacementParent)) replacementParent = SaberReplacementParent(nullptr, smc, nullptr);
  if (!IsAlive(visualRoot)) visualRoot = SaberVisualRoot(smc, nullptr, replacementParent);
  if (!IsAlive(replacementParent) || !IsAlive(visualRoot)) return;

  // External saber mods can own SaberTrail subclasses under the same stable
  // Saber root. Snapshot their visible trail renderers before creating Vivify's
  // followed trail so a non-additive assignment can hide them without disabling
  // or destroying the other mod's trail components.
  std::vector<UnityEngine::Renderer*> preexistingTrailRenderers;
  auto collectForeignTrails = [&](UnityEngine::Transform* root) {
    if (!IsAlive(root)) return;
    auto existingTrails = root->get_gameObject()->GetComponentsInChildren<GlobalNamespace::SaberTrail*>(true);
    for (auto* trail : existingTrails) {
      if (!IsAlive(trail) || OwnsSaberTrail(trail)) continue;
      auto* trailRenderer = trail->____trailRenderer.unsafePtr();
      auto* meshRenderer = IsAlive(trailRenderer) ? trailRenderer->____meshRenderer.unsafePtr() : nullptr;
      if (IsAlive(meshRenderer) && meshRenderer->get_enabled() &&
          std::find(preexistingTrailRenderers.begin(), preexistingTrailRenderers.end(), meshRenderer) ==
              preexistingTrailRenderers.end()) {
        preexistingTrailRenderers.emplace_back(meshRenderer);
      }
    }
  };
  collectForeignTrails(visualRoot);
  if (replacementParent != visualRoot) collectForeignTrails(replacementParent);

  auto const defaultTop = UnityEngine::Vector3(0.0f, 0.0f, 1.0f);
  auto const defaultBottom = UnityEngine::Vector3(0.0f, 0.0f, 0.0f);
  for (auto* info : infos) {
    if (info == nullptr) continue;
    if(info->asset.starts_with("__vivify_personal/")&&GetPersonalDisableAnimations(info->personalChoiceKey))continue;
    auto* material = GetAssetAs<UnityEngine::Material>(info->asset);
    if (!IsManagedAlive(material)) continue;
    if (!info->asset.starts_with("__vivify_personal/")) RepairMaterialShader(material, info->asset);

    auto top = info->trailTopPos.value_or(defaultTop);
    auto bottom = info->trailBottomPos.value_or(defaultBottom);
    float duration = info->trailDuration.value_or(0.4f);
    if (!std::isfinite(duration)) duration = 0.4f;
    duration = std::max(duration, 0.01f);
    int samplingFrequency = std::max(info->trailSamplingFrequency.value_or(50), 1);
    int granularity = std::max(info->trailGranularity.value_or(60), 1);

    auto* trailObject = UnityEngine::GameObject::New_ctor(u"VivifyFollowedSaberTrail");
    if (!IsAlive(trailObject)) continue;
    trailObject->get_transform()->SetParent(replacementParent, false);
    auto* followedTrail = trailObject->AddComponent<FollowedSaberTrail*>();
    if (!IsAlive(followedTrail)) {
      UnityEngine::Object::Destroy(trailObject);
      continue;
    }
    if (hasOwnTrail) {
      followedTrail->InitFollowed(sourceTrail, replacementParent, material, top, bottom,
                                  duration, samplingFrequency, granularity);
      followedTrail->SetColorSource(saber, smc);
    } else {
      followedTrail->InitFromSaber(saber, smc, fallbackPrefab, replacementParent, material,
                                   GetSaberColor(smc, saber), top, bottom, duration, samplingFrequency, granularity);
    }
    if (!IsAlive(followedTrail->____trailRenderer.unsafePtr())) {
      (void)0;
      UnityEngine::Object::Destroy(trailObject);
      continue;
    }
    replacement.spawnedObjects.emplace_back(trailObject);
    replacement.followedTrails.emplace_back(followedTrail);
    if(!info->asset.starts_with("__vivify_personal/")) replacement.mapAuthoredTrails.emplace_back(followedTrail);
    auto* vivifyTrailRenderer = followedTrail->____trailRenderer.unsafePtr();
    auto* vivifyTrailMesh = IsAlive(vivifyTrailRenderer) ? vivifyTrailRenderer->____meshRenderer.unsafePtr() : nullptr;
    if (IsAlive(vivifyTrailMesh) &&
        std::find(replacement.replacementRenderers.begin(), replacement.replacementRenderers.end(), vivifyTrailMesh) ==
            replacement.replacementRenderers.end()) {
      replacement.replacementRenderers.emplace_back(vivifyTrailMesh);
      // FollowedSaberTrail's actual mesh is WORLD ROOTED, not a child of
      // trailObject. Register exactly that authored mesh for explicit-eye
      // material swaps. Never scan/replace a stock or borrowed saber trail.
      if(!info->asset.starts_with("__vivify_personal/")&&UsingPcConversion()){
        auto* meshObject=vivifyTrailMesh->get_gameObject().unsafePtr();
        if(IsAlive(meshObject)){
          if(GetExperimentalSeparateEye()) {
            for(auto mat:vivifyTrailMesh->get_sharedMaterials()) SeparateEye::RememberMaterial(mat.unsafePtr());
            SeparateEye::RememberRenderers(meshObject);
          }
          RegisterSingleViewMaterials(meshObject);
        }
      }
    }
  }

  bool const hideOriginalTrails = !replacement.followedTrails.empty() && ShouldHideOriginal(infos);
  if (hideOriginalTrails) {
    for (auto* renderer : preexistingTrailRenderers) {
      if (!IsAlive(renderer) || !renderer->get_enabled()) continue;
      renderer->set_enabled(false);
      if (std::find(replacement.disabledRenderers.begin(), replacement.disabledRenderers.end(), renderer) ==
          replacement.disabledRenderers.end()) {
        replacement.disabledRenderers.emplace_back(renderer);
      }
    }
  }
  replacement.hideOriginalTrails = hideOriginalTrails;
}

namespace {
using namespace BorrowedDebris;
V3 DebrisV(UnityEngine::Vector3 v){return {v.x,v.y,v.z};}
UnityEngine::Vector3 DebrisV(V3 v){return {v.x,v.y,v.z};}
Basis DebrisWorldBasis(UnityEngine::Transform* tr){
  V3 o=DebrisV(tr->TransformPoint(UnityEngine::Vector3(0,0,0)));
  return {o,DebrisV(tr->TransformPoint(UnityEngine::Vector3(1,0,0)))-o,
    DebrisV(tr->TransformPoint(UnityEngine::Vector3(0,1,0)))-o,DebrisV(tr->TransformPoint(UnityEngine::Vector3(0,0,1)))-o};
}
V3 DebrisInverseRotation(UnityEngine::Quaternion q,V3 v){
  V3 u{-q.x,-q.y,-q.z};return v+Cross(u,Cross(u,v)+v*q.w)*2.f;
}
template<class Mesh> bool OrdinaryDebrisLayout(Mesh* mesh){
#ifdef VIVIFY_HAS_VERTEX_ATTRIBUTE_BINDING
  using A=UnityEngine::Rendering::VertexAttribute;
  if constexpr(requires(Mesh* m){m->HasVertexAttribute(A(0));m->GetVertexAttributeDimension(A(0));m->get_blendShapeCount();}) {
    if(mesh->get_blendShapeCount()!=0)return false;
    for(int i=5;i<=13;i++)if(mesh->HasVertexAttribute(A(i)))return false; // UV1..7 and skin weights/indices
    if(mesh->HasVertexAttribute(A(4))&&mesh->GetVertexAttributeDimension(A(4))!=2)return false;
    return true;
  }
#endif
  return false;
}
template<class Renderer> bool HasAdditionalDebrisStreams(Renderer* renderer){
  if constexpr(requires(Renderer* r){r->get_additionalVertexStreams().unsafePtr();})return IsManagedAlive(renderer->get_additionalVertexStreams().unsafePtr());
  return true;
}
template<class Renderer> bool CaptureDebrisSlotBlock(Renderer* renderer,UnityEngine::MaterialPropertyBlock* block){
  if constexpr(requires(Renderer* r){r->GetPropertyBlock(block,0);}){renderer->GetPropertyBlock(block,0);return true;}return false;
}
template<class Renderer> bool ApplyDebrisSlotBlock(Renderer* renderer,UnityEngine::MaterialPropertyBlock* block){
  if constexpr(requires(Renderer* r){r->SetPropertyBlock(block,0);}){renderer->SetPropertyBlock(block,0);return true;}return false;
}
template<class Debris> UnityEngine::Transform* NativeDebrisMeshParent(Debris* debris){
  if constexpr(requires(Debris* d){d->____meshTransform.unsafePtr();})return debris->____meshTransform.unsafePtr();
  return nullptr;
}
}
template<class Mesh>
static std::vector<BorrowedDebrisPart> CaptureBorrowedDebris(VisualReplacement const& replacement) {
  if constexpr (!requires(Mesh* m) { m->get_tangents(); m->get_colors(); }) {
    return {};
  } else {
  using namespace BorrowedDebris;
  std::vector<BorrowedDebrisPart> parts;size_t total=0;
  for(auto* renderer:replacement.replacementRenderers) {
    if(!IsManagedAlive(renderer)||!renderer->get_enabled()||!renderer->get_gameObject()->get_activeInHierarchy()||
       IsNoteArrowRenderer(renderer)||IsPersonalDotRenderer(renderer))continue;
    if(il2cpp_utils::try_cast<UnityEngine::SkinnedMeshRenderer>(renderer).value_or(nullptr))return {};
    auto* mr=il2cpp_utils::try_cast<UnityEngine::MeshRenderer>(renderer).value_or(nullptr);if(!IsManagedAlive(mr))continue;
    auto* filter=mr->GetComponent<UnityEngine::MeshFilter*>();if(!IsManagedAlive(filter))return {};
    auto* mesh=static_cast<Mesh*>(filter->get_sharedMesh().unsafePtr());auto mats=renderer->get_sharedMaterials();
    // Never cut an incomplete multi-slot surface, unreadable/expanded geometry, or skin.
    if(!IsManagedAlive(mesh)||!mesh->get_isReadable()||mesh->get_subMeshCount()!=1||!mats||mats.size()!=1||
       !IsManagedAlive(mats[0].unsafePtr())||parts.size()>=12||!OrdinaryDebrisLayout(mesh)||HasAdditionalDebrisStreams(mr)||
       mesh->GetTopology(0)!=UnityEngine::MeshTopology::Triangles||mesh->get_vertexCount()>12288)return {};
    auto* mat=mats[0].unsafePtr();auto* shader=mat->get_shader().unsafePtr();if(!IsManagedAlive(shader))return {};
    auto name=ToStdString(shader->get_name());std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(name.find("geometry")!=std::string::npos||name.find("tessell")!=std::string::npos)return {};
    auto indices=mesh->GetTriangles(0);auto pos=mesh->get_vertices();if(!indices||!pos||pos.size()==0||indices.size()==0||indices.size()%3||total+indices.size()/3>4096)return {};
    total+=indices.size()/3;
    auto normals=mesh->get_normals();auto tangents=mesh->get_tangents();auto colors=mesh->get_colors();auto uv=mesh->get_uv();
    BorrowedDebrisPart part;part.world=DebrisWorldBasis(renderer->get_transform().unsafePtr());
    if(!Finite(part.world.origin)||!Finite(part.world.x)||!Finite(part.world.y)||!Finite(part.world.z))return {};
    part.normals=normals&&normals.size()==pos.size();part.tangents=tangents&&tangents.size()==pos.size();part.colors=colors&&colors.size()==pos.size();part.uv=uv&&uv.size()==pos.size();
    if((normals&&normals.size()&&!part.normals)||(tangents&&tangents.size()&&!part.tangents)||(colors&&colors.size()&&!part.colors)||(uv&&uv.size()&&!part.uv))return {};
    part.vertices.reserve(pos.size());
    for(size_t i=0;i<pos.size();i++){
      Vertex v;v.p=DebrisV(pos[i]);if(!Finite(v.p))return {};
      if(part.normals)v.n=DebrisV(normals[i]);if(part.tangents){auto t=tangents[i];v.tangent={t.x,t.y,t.z,t.w};}
      if(part.colors){auto c=colors[i];v.color={c.r,c.g,c.b,c.a};}if(part.uv){auto u=uv[i];v.uv={u.x,u.y};}
      part.vertices.push_back(v);
    }
    for(auto i:indices){if(i<0||size_t(i)>=part.vertices.size())return {};part.triangles.push_back(i);}
    part.material=mat;part.layer=renderer->get_gameObject()->get_layer();
    auto* block=UnityEngine::MaterialPropertyBlock::New_ctor();auto* slot=UnityEngine::MaterialPropertyBlock::New_ctor();if(!block||!slot)return {};
    part.block.emplace(block);part.slotBlock.emplace(slot);renderer->GetPropertyBlock(block);if(!CaptureDebrisSlotBlock(renderer,slot))return {};
    parts.push_back(std::move(part));
  }
  return parts;
  }
}
template<class Mesh = UnityEngine::Mesh>
static bool BuildBorrowedDebris(std::vector<BorrowedDebrisPart> const& parts, GlobalNamespace::NoteDebris* debris,
    UnityEngine::Vector3 notePos,UnityEngine::Quaternion noteRot,UnityEngine::Vector3 noteScale,
    UnityEngine::Vector3 cutPoint,UnityEngine::Vector3 cutNormal,VisualReplacement& replacement) {
  if constexpr (!requires(Mesh* m, ArrayW<UnityEngine::Vector4> tangents, ArrayW<UnityEngine::Color> colors) {
    m->set_tangents(tangents); m->set_colors(colors);
  }) {
    return false;
  } else {
  using namespace BorrowedDebris;
  if(parts.empty()||std::min({std::abs(noteScale.x),std::abs(noteScale.y),std::abs(noteScale.z)})<1e-5f)return false;
  auto* parent=NativeDebrisMeshParent(debris);auto* root=debris->get_transform().unsafePtr();if(!IsManagedAlive(parent)||!IsManagedAlive(root))return false;
  V3 normal=Unit(DebrisV(cutNormal)),point=DebrisV(cutPoint);if(!Finite(normal)||!Finite(point)||Dot(normal,normal)<.5f)return false;
  auto distance=[&](BorrowedDebrisPart const& p,int i){return Dot(normal,p.world.Point(p.vertices[i].p)-point);};
  float min=std::numeric_limits<float>::infinity(),max=-min;for(auto const& p:parts)for(int i:p.triangles){float d=distance(p,i);if(!std::isfinite(d))return false;min=std::min(min,d);max=std::max(max,d);}
  if(min>=-1e-5f||max<=1e-5f)return false;
  V3 o=DebrisV(root->InverseTransformPoint(parent->TransformPoint(UnityEngine::Vector3(0,0,0))));
  Basis parentBasis{{},DebrisV(root->InverseTransformPoint(parent->TransformPoint(UnityEngine::Vector3(1,0,0))))-o,
    DebrisV(root->InverseTransformPoint(parent->TransformPoint(UnityEngine::Vector3(0,1,0))))-o,
    DebrisV(root->InverseTransformPoint(parent->TransformPoint(UnityEngine::Vector3(0,0,1))))-o};
  auto local=[&](V3 v,V3& out){v=DebrisInverseRotation(noteRot,v);v={v.x/noteScale.x,v.y/noteScale.y,v.z/noteScale.z};return InverseVector(parentBasis,v,out);};
  for(auto const& part:parts){
    if(!part.material||!IsManagedAlive(part.material.ptr())||!part.block||!part.slotBlock)return false;
    Basis b;if(!local(part.world.origin-DebrisV(notePos),b.origin)||!local(part.world.x,b.x)||!local(part.world.y,b.y)||!local(part.world.z,b.z))return false;
    V3 scale{std::sqrt(Dot(b.x,b.x)),std::sqrt(Dot(b.y,b.y)),std::sqrt(Dot(b.z,b.z))};if(!Finite(scale)||std::min({scale.x,scale.y,scale.z})<1e-5f)return false;
    b.x=Unit(b.x);b.y=Unit(b.y);b.z=Unit(b.z);if(std::max({std::abs(Dot(b.x,b.y)),std::abs(Dot(b.y,b.z)),std::abs(Dot(b.x,b.z))})>.001f)return false;
    if(Dot(Cross(b.x,b.y),b.z)<0){scale.x=-scale.x;b.x=b.x*(-1.f);}
    std::vector<Vertex> clipped;clipped.reserve(part.triangles.size());
    for(size_t i=0;i<part.triangles.size();i+=3){int a=part.triangles[i],bIndex=part.triangles[i+1],c=part.triangles[i+2];Clip({part.vertices[a],part.vertices[bIndex],part.vertices[c]},{distance(part,a),distance(part,bIndex),distance(part,c)},clipped);}
    if(clipped.empty())continue;
    auto count=static_cast<il2cpp_array_size_t>(clipped.size());auto positions=ArrayW<UnityEngine::Vector3>(count);auto indices=ArrayW<int32_t>(count);
    auto norms=part.normals?ArrayW<UnityEngine::Vector3>(count):ArrayW<UnityEngine::Vector3>();auto tangents=part.tangents?ArrayW<UnityEngine::Vector4>(count):ArrayW<UnityEngine::Vector4>();
    auto colors=part.colors?ArrayW<UnityEngine::Color>(count):ArrayW<UnityEngine::Color>();auto uvs=part.uv?ArrayW<UnityEngine::Vector2>(count):ArrayW<UnityEngine::Vector2>();
    for(size_t i=0;i<clipped.size();i++){auto const& v=clipped[i];positions[i]=DebrisV(v.p);indices[i]=static_cast<int32_t>(i);if(part.normals)norms[i]=DebrisV(v.n);if(part.tangents)tangents[i]=UnityEngine::Vector4(v.tangent[0],v.tangent[1],v.tangent[2],v.tangent[3]);if(part.colors)colors[i]=UnityEngine::Color(v.color[0],v.color[1],v.color[2],v.color[3]);if(part.uv)uvs[i]=UnityEngine::Vector2(v.uv[0],v.uv[1]);}
    auto* mesh=Mesh::New_ctor();if(!IsManagedAlive(mesh))return false;replacement.generatedDebrisMeshes.push_back(mesh);
    mesh->set_name(u"Vivify borrowed cut half");mesh->SetVertices(positions);if(part.normals)mesh->set_normals(norms);if(part.tangents)mesh->set_tangents(tangents);if(part.colors)mesh->set_colors(colors);if(part.uv)mesh->set_uv(uvs);mesh->set_subMeshCount(1);mesh->SetTriangles(indices,0,true);
    auto* go=UnityEngine::GameObject::New_ctor(u"__VivifyReplacement__CutDebris");if(!IsManagedAlive(go))return false;replacement.spawnedObjects.push_back(go);go->SetActive(false);go->set_layer(part.layer);
    auto* tr=go->get_transform().unsafePtr();tr->SetParent(parent,false);tr->set_localPosition(DebrisV(b.origin));tr->set_localRotation(UnityEngine::Quaternion::LookRotation(DebrisV(b.z),DebrisV(b.y)));tr->set_localScale(DebrisV(scale));
    auto* filter=go->AddComponent<UnityEngine::MeshFilter*>();auto* renderer=go->AddComponent<UnityEngine::MeshRenderer*>();if(!IsManagedAlive(filter)||!IsManagedAlive(renderer))return false;
    filter->set_sharedMesh(mesh);renderer->set_sharedMaterial(part.material.ptr());renderer->SetPropertyBlock(part.block.ptr());if(!ApplyDebrisSlotBlock(renderer,part.slotBlock.ptr()))return false;
  }
  return !replacement.spawnedObjects.empty();
  }
}

void Runtime::ReplaceDebrisVisuals(GlobalNamespace::NoteDebris* debris, UnityEngine::Vector3 notePos, UnityEngine::Quaternion noteRot,
                                  UnityEngine::Vector3 noteScale, UnityEngine::Vector3 cutPoint, UnityEngine::Vector3 cutNormal) {
  if (GetDisableCustomNoteVisuals() || ShouldDisableVisualsForMultiplayer()) return;
  RestoreDebrisVisuals(debris);
  if (!IsAlive(debris)) return;
  auto const& infos = _activeDebrisPrefabStack.empty() ? _lastCutDebrisPrefabs : _activeDebrisPrefabStack.back();
  if (infos.empty()) {
    if(_borrowedDebrisStack.empty()||_borrowedDebrisStack.back().empty())return;
    VisualReplacement generated;bool ready=false;
    try{ready=BuildBorrowedDebris(_borrowedDebrisStack.back(),debris,notePos,noteRot,noteScale,cutPoint,cutNormal,generated);}catch(...){ready=false;}
    if(ready){
      // Hide stock only once the entire half was built. Preserve native debris physics.
      DisableOriginalRenderers(debris->get_gameObject(),generated);
      for(auto* go:generated.spawnedObjects)if(IsAlive(go)){
        go->SetActive(true);if(auto* renderer=go->GetComponent<UnityEngine::MeshRenderer*>();IsAlive(renderer)){
          renderer->set_enabled(true);generated.disabledRenderers.erase(std::remove(generated.disabledRenderers.begin(),generated.disabledRenderers.end(),renderer),generated.disabledRenderers.end());
        }
      }
      _debrisReplacements[debris]=std::move(generated);
    }else RestoreReplacementData(generated);
    return;
  }
  auto validInfos = GetValidPrefabInfos(infos);
  if (validInfos.empty()) return;
  UnityEngine::Transform* parent = debris->get_transform();
  if (!IsAlive(parent)) return;

  VisualReplacement replacement;
  bool const hideOriginal = ShouldHideOriginal(validInfos);
  if (hideOriginal) {
    DisableOriginalRenderers(debris->get_gameObject(), replacement);
  }
  for (auto* info : validInfos) {
    InstantiateReplacementPrefab(*info, parent, replacement);
  }
  ApplyReplacementRenderersToMaterialBlock(debris->get_gameObject(), replacement, hideOriginal);
  if (!replacement.spawnedObjects.empty() || !replacement.disabledRenderers.empty()) {
    _debrisReplacements[debris] = std::move(replacement);
  }
}

// The game's ApplyChanges writes a complete renderer property block, so a
// local borrowed cubemap set at prefab creation is otherwise lost immediately.
// This pass runs only for renderer pointers explicitly registered by the donor
// reflection path, never on a chart-authored renderer or global shader state.
void Runtime::RestorePersonalReflectionBlocks(GlobalNamespace::MaterialPropertyBlockController* controller){
  if(_personalReflectionBindings.empty()||_isResetting||!IsAlive(controller)||!controller->____renderers)return;
  if(!_sharedColorPropertyBlock){auto* created=UnityEngine::MaterialPropertyBlock::New_ctor();if(created)_sharedColorPropertyBlock.emplace(created);}
  auto* block=_sharedColorPropertyBlock?_sharedColorPropertyBlock.ptr():nullptr;if(!block)return;
  static int const cubeId=UnityEngine::Shader::PropertyToID(u"unity_SpecCube0");
  static int const hdrId=UnityEngine::Shader::PropertyToID(u"unity_SpecCube0_HDR");
  for(size_t i=0;i<controller->____renderers.size();++i){
    auto* renderer=controller->____renderers[i].unsafePtr();auto it=_personalReflectionBindings.find(renderer);
    if(it==_personalReflectionBindings.end()||!IsAlive(renderer)||!IsAlive(it->second.cube))continue;
    block->Clear();renderer->GetPropertyBlock(block);block->SetTexture(cubeId,it->second.cube);
    block->SetVector(hdrId,it->second.hdr);renderer->SetPropertyBlock(block);
  }
}

void Runtime::ApplyReplacementRenderersToMaterialBlock(GlobalNamespace::MaterialPropertyBlockController* mpb,
                                                       VisualReplacement& replacement, bool hideOriginal) {
  if (!IsAlive(mpb)) return;
  std::vector<UnityEngine::Renderer*> replacementRenderers;
  replacementRenderers.reserve(replacement.replacementRenderers.size());
  for (auto* renderer : replacement.replacementRenderers) {
    if (IsAlive(renderer)) {
      replacementRenderers.emplace_back(renderer);
    }
  }
  if (replacementRenderers.empty()) return;
  if (!replacement.hasOriginalMaterialBlockRenderers) {
    replacement.materialPropertyBlockController = mpb;
    replacement.originalMaterialBlockRenderers = mpb->____renderers;
    replacement.hasOriginalMaterialBlockRenderers = true;
  }

  std::vector<UnityEngine::Renderer*> originalRenderers;
  if ((!hideOriginal||replacement.keepStockArrow||replacement.youDissolve||IsAlive(replacement.personalBodySource)||!replacement.stockNoteCues.empty()) && replacement.originalMaterialBlockRenderers) {
    originalRenderers.reserve(replacement.originalMaterialBlockRenderers.size());
    for (int i = 0; i < replacement.originalMaterialBlockRenderers.size(); i++) {
      auto* renderer = replacement.originalMaterialBlockRenderers[i].unsafePtr();
      if (IsAlive(renderer)&&(!hideOriginal||replacement.youDissolve||renderer==replacement.personalBodySource||(replacement.keepStockArrow&&IsNoteArrowRenderer(renderer))||std::find(replacement.stockNoteCues.begin(),replacement.stockNoteCues.end(),renderer)!=replacement.stockNoteCues.end())) {
        originalRenderers.emplace_back(renderer);
      }
    }
  }
  auto convertedRenderers = ArrayW<UnityW<UnityEngine::Renderer>>(originalRenderers.size() + replacementRenderers.size());
  for (size_t i = 0; i < originalRenderers.size(); i++) {
    convertedRenderers[i] = originalRenderers[i];
  }
  for (size_t i = 0; i < replacementRenderers.size(); i++) {
    convertedRenderers[originalRenderers.size() + i] = replacementRenderers[i];
  }
  mpb->____renderers = convertedRenderers;
  mpb->ApplyChanges();
}

void Runtime::ApplyReplacementRenderersToMaterialBlock(UnityEngine::GameObject* gameObject,
                                                       VisualReplacement& replacement, bool hideOriginal) {
  if (!IsAlive(gameObject)) return;
  auto* mpb = gameObject->GetComponentInChildren<GlobalNamespace::MaterialPropertyBlockController*>(true);
  if (IsAlive(mpb)) {
    ApplyReplacementRenderersToMaterialBlock(mpb, replacement, hideOriginal);
  }
}

void Runtime::RestoreAllVisualReplacements() {
  for (auto& [_, replacement] : _noteReplacements) { ShowDistanceHiddenNote(replacement); RestoreReplacementData(replacement); }
  _noteReplacements.clear();
  for (auto& [_, replacement] : _saberReplacements) RestoreReplacementData(replacement);
  _saberReplacements.clear();
  for (auto& [_, replacement] : _debrisReplacements) RestoreReplacementData(replacement);
  _debrisReplacements.clear();
}

void Runtime::PurgeInvalidActiveSabers() {
  // Custom-saber mods may rebuild/reparent their model hierarchy after
  // SaberModelController::Init. The controller and Saber are the stable owners;
  // cached transform roots are refreshable and must not make us drop tracking.
  _activeSabers.erase(std::remove_if(_activeSabers.begin(), _activeSabers.end(), [this](ActiveSaberVisual const& target) {
    return !IsAlive(target.controller) || !IsAlive(target.saber);
  }), _activeSabers.end());
}

void Runtime::SetLayerRecursively(UnityEngine::GameObject* gameObject, int layer) {
  if (!IsAlive(gameObject) || layer < 0 || layer > 31) return;
  gameObject->set_layer(layer);
  auto transform = gameObject->get_transform();
  if (!IsAlive(transform)) return;
  int const childCount = transform->get_childCount();
  for (int i = 0; i < childCount; i++) {
    auto* child = transform->GetChild(i).unsafePtr();
    if (!IsAlive(child)) continue;
    SetLayerRecursively(child->get_gameObject().unsafePtr(), layer);
  }
}

void Runtime::ApplyVivifyFoveation() {
#ifdef VIVIFY_GAME_1_45_3
  // 1.45.3 runs on OpenXR: the level goes through Meta's foveation feature
  // (same Off/Low/Medium/High/HighTop scale). It has no eye-tracked switch.
  int const wanted = GetVivifyFoveationLevel();
  if (!UsingPcConversion() || wanted <= 0 || _foveationApplied) return;
  try {
    using Feature = Meta::XR::MetaXRFoveationFeature;
    _foveationBefore = static_cast<int32_t>(Feature::get_foveatedRenderingLevel());
    _foveationEyeTracked = false;
    _eyeTrackedBefore = false;
    _foveationApplied = true;
    Feature::set_foveatedRenderingLevel(GlobalNamespace::OVRManager_FoveatedRenderingLevel(static_cast<int32_t>(wanted)));
    (void)0;
  } catch (...) {
    RestoreVivifyFoveation();
    (void)0;
  }
#else
  int const wanted = GetVivifyFoveationLevel();
  if (!UsingPcConversion() || wanted <= 0 || _foveationApplied) return;
  try {
    _foveationBefore = Unity::XR::Oculus::Utils::GetFoveationLevel();
    bool const eyeTracked = Unity::XR::Oculus::Utils::get_eyeTrackedFoveatedRenderingSupported();
    _eyeTrackedBefore = eyeTracked && Unity::XR::Oculus::Utils::get_eyeTrackedFoveatedRenderingEnabled();
    // Capture everything before the first mutation. Keep restoration pending
    // even if a native setter changes state and then throws.
    _foveationEyeTracked = eyeTracked && !_eyeTrackedBefore;
    _foveationApplied = true;
    if (_foveationEyeTracked) Unity::XR::Oculus::Utils::set_eyeTrackedFoveatedRenderingEnabled(true);
    bool const ok = Unity::XR::Oculus::Utils::SetFoveationLevel(wanted);
    if (!ok) {
      RestoreVivifyFoveation();
      (void)0;
      return;
    }
    (void)0;
  } catch (...) {
    RestoreVivifyFoveation();
    (void)0;
  }
#endif
}

void Runtime::RestoreVivifyFoveation() {
#ifdef VIVIFY_GAME_1_45_3
  if (!_foveationApplied) return;
  try {
    Meta::XR::MetaXRFoveationFeature::set_foveatedRenderingLevel(
        GlobalNamespace::OVRManager_FoveatedRenderingLevel(static_cast<int32_t>(_foveationBefore)));
    _foveationApplied = false;  // a failed restore is retried by a later reset
  } catch (...) {
  }
#else
  if (!_foveationApplied) return;
  bool restored = false;
  try {
    restored = Unity::XR::Oculus::Utils::SetFoveationLevel(_foveationBefore);
  } catch (...) {
  }
  // Restore each setting independently: a failed level restore must not
  // prevent eye tracking rollback. Only write it if our setter changed it.
  if (_foveationEyeTracked) {
    try {
      if (Unity::XR::Oculus::Utils::get_eyeTrackedFoveatedRenderingEnabled() != _eyeTrackedBefore)
        Unity::XR::Oculus::Utils::set_eyeTrackedFoveatedRenderingEnabled(_eyeTrackedBefore);
      _foveationEyeTracked = false;
    } catch (...) {
      restored = false;
    }
  }
  // A later reset retries failed restoration using the original snapshot.
  if (restored && !_foveationEyeTracked) _foveationApplied = false;
#endif
}

void Runtime::ApplyForcedBloom() {
  if (_isResetting || _bloomTried || _currentBeatmapData == nullptr ||
      !_selectedMapHasVivifyRequirement || !MapSettings::BloomRequest().value_or(false)) return;
  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  if (frame < _bloomNextAttemptFrame) return;
  _bloomNextAttemptFrame = frame + 30;
  try {
    auto* camera = UnityEngine::Camera::get_main().unsafePtr();
    auto* controller = IsAlive(camera) ? camera->GetComponent<GlobalNamespace::MainEffectController*>() : nullptr;
    if (!IsAlive(controller)) return;
    auto* container = controller->_mainEffectContainer.unsafePtr();
    if (!IsManagedAlive(container)) return;
    auto blooms = UnityEngine::Resources::FindObjectsOfTypeAll<GlobalNamespace::PyramidBloomMainEffectSO*>();
    if (!blooms || blooms.size() == 0) return;
    auto* bloom = static_cast<GlobalNamespace::MainEffectSO*>(blooms[0]);
    if (!IsManagedAlive(bloom)) return;

    auto enabled = container->_postProcessEnabled;
    _bloomContainer = container;
    _bloomPreviousEffect = container->_mainEffect.unsafePtr();
    _bloomPreviousEnabled = IsManagedAlive(enabled.unsafePtr()) && enabled->get_value();
    _bloomTried = true;
    _bloomForced = true;
    container->_mainEffect = bloom;
    if (IsManagedAlive(enabled.unsafePtr())) enabled->set_value(true);
#ifdef VIVIFY_GAME_1_45_3
    container->OnEnableChanged();
#endif
  } catch (...) {
    RestoreForcedBloom();
    _bloomNextAttemptFrame = frame + 30;
  }
}

void Runtime::RestoreForcedBloom() {
  _bloomTried = false;
  _bloomNextAttemptFrame=0;
  bool const wasCompat=_fluxBloomCompatibility;
  _fluxBloomAppliedEffect=nullptr; _fluxBloomVerifyFrame=0;
  if (!_bloomForced) { _fluxBloomCompatibility=false; _fluxBloomRestorePending=false;  return; }
  _bloomForced = false;
  try {
    auto* container = _bloomContainer ? _bloomContainer.ptr() : nullptr;
    if (IsManagedAlive(container)) {
      container->_mainEffect = _bloomPreviousEffect ? _bloomPreviousEffect.ptr() : nullptr;
      auto enabled = container->_postProcessEnabled;
      if (IsManagedAlive(enabled.unsafePtr())) enabled->set_value(_bloomPreviousEnabled);
#ifdef VIVIFY_GAME_1_45_3
      container->OnEnableChanged();
#endif
    }
  } catch (...) {
    (void)0;
    if(wasCompat) {
      // Do not discard the saved setting or allow full bloom to leak through
      // after a failed restore. Retry at the next update/reset.
      _bloomForced=true; _bloomTried=true; _fluxBloomRestorePending=true;
      return;
    }
  }
  _fluxBloomCompatibility=false;
  _fluxBloomRestorePending=false;
  
  _bloomContainer = nullptr;
  _bloomPreviousEffect = nullptr;
}

void Runtime::UpdateNoteDrawDistance() {
  int const metres = UsingPcConversion() ? GetNoteDrawDistance() : 0;
  auto setHidden = [](VisualReplacement& replacement, bool hidden) {
    if (replacement.distanceHidden == hidden) return;
    replacement.distanceHidden = hidden;
    if (hidden) {
      // Renderer.forceRenderingOff is stripped from the game; turn off only
      // what is on, and put back exactly that.
      for (auto* renderer : replacement.replacementRenderers)
        if (IsManagedAlive(renderer) && renderer->get_enabled()) {
          renderer->set_enabled(false);
          replacement.distanceDisabled.push_back(renderer);
        }
    } else {
      ShowDistanceHiddenNote(replacement);
    }
  };
  if (metres <= 0 || _currentBeatmapData == nullptr || _isResetting) {
    // Off: show anything this hid, once.
    if (_noteDrawDistanceActive) {
      for (auto& [note, replacement] : _noteReplacements) setHidden(replacement, false);
      _noteDrawDistanceActive = false;
    }
    return;
  }
  auto* camera = UnityEngine::Camera::get_main().unsafePtr();
  if (!IsAlive(camera)) return;
  _noteDrawDistanceActive = true;
  auto const eye = camera->get_transform()->get_position();
  float const limit = static_cast<float>(metres) * static_cast<float>(metres);
  for (auto& [note, replacement] : _noteReplacements) {
    if (!IsManagedAlive(note) || replacement.replacementRenderers.empty()) continue;
    auto const at = note->get_transform()->get_position();
    float const dx = at.x - eye.x, dy = at.y - eye.y, dz = at.z - eye.z;
    setHidden(replacement, dx * dx + dy * dy + dz * dz > limit);
  }
}

void Runtime::HideGameMirrors() {
  if (!UsingPcConversion() || _currentBeatmapData == nullptr || _isResetting || GetGameMirrors()) return;
  float const now = UnityEngine::Time::get_unscaledTime();
  if (now >= _lastMirrorSweep && now - _lastMirrorSweep < 1.0f) return;
  _lastMirrorSweep = now;
  auto mirrors = UnityEngine::Object::FindObjectsOfType<GlobalNamespace::Mirror*>();
  int changed = 0;
  for (int i = 0; mirrors && i < mirrors.size(); i++) {
    auto* mirror = mirrors[i];
    if (!IsAlive(mirror)) continue;
    auto* renderer = mirror->____renderer.unsafePtr();
    if (!IsAlive(renderer)) continue;
    auto* plain = mirror->____noMirrorMaterial.unsafePtr();
    bool const known = std::any_of(_plainMirrors.begin(), _plainMirrors.end(),
                                   [mirror](PlainMirror const& entry) { return entry.mirror == mirror; });
    if (known) {
      // The game can put the mirror material back; keep it plain.
      if (IsAlive(plain) && renderer->get_sharedMaterial().unsafePtr() != plain) renderer->set_sharedMaterial(plain);
      continue;
    }
    if (!mirror->get_enabled() && !renderer->get_enabled()) continue;
    PlainMirror entry{mirror, renderer, renderer->get_sharedMaterial().unsafePtr(), false};
    mirror->set_enabled(false);
    if (IsAlive(plain)) {
      renderer->set_sharedMaterial(plain);
    } else if (renderer->get_enabled()) {
      renderer->set_enabled(false);
      entry.rendererWasHidden = true;
    }
    _plainMirrors.push_back(entry);
    changed++;
  }
  if (changed > 0) {
    (void)0;
  }
}

void Runtime::RestoreGameMirrors() {
  for (auto const& entry : _plainMirrors) {
    if (IsAlive(entry.renderer)) {
      if (IsAlive(entry.material)) entry.renderer->set_sharedMaterial(entry.material);
      if (entry.rendererWasHidden) entry.renderer->set_enabled(true);
    }
    if (IsAlive(entry.mirror)) entry.mirror->set_enabled(true);
  }
  _plainMirrors.clear();
  _lastMirrorSweep = -1.0f;
}


void Runtime::NoteReflectionProbes(UnityEngine::GameObject* root) {
  if (!IsAlive(root)) return;
  int realtime = 0;
  auto probes = root->GetComponentsInChildren<UnityEngine::ReflectionProbe*>(true);
  for (int i = 0; probes && i < probes.size(); i++) {
    auto* probe = probes[i];
    if (!IsAlive(probe)) continue;
    if (UsingPcConversion()) SeparateEye::RememberReflectionProbe(probe);
    if (probe->get_mode().value__ != 1) continue;  // ReflectionProbeMode.Realtime
    realtime++;
    if (probe->get_refreshMode().value__ == 2 &&
        std::find(_slowProbes.begin(), _slowProbes.end(), probe) == _slowProbes.end()) {
      _slowProbes.push_back(probe);
    }
  }
  if (realtime > 0 && UsingPcConversion()) {
    InstallImportCameraCallbacks();
    NoteTextureCameras(realtime);
  }
}

// Only author-scripted probes need the legacy converted-map refresh bridge.
// EveryFrame/OnAwake probes run under Unity's authored resolution and cadence.
// Never restart a still-running scripted cubemap capture.
void Runtime::RefreshSlowProbes() {
  if (_slowProbes.empty() || _currentBeatmapData == nullptr || _isResetting) return;
  float const now = UnityEngine::Time::get_unscaledTime();
  bool const waitingForCompanion=UsingPcConversion() && GetSingleViewMapCameras() && !_companionPcBundlePath.empty() &&
      (_blitCompanionLoadingLevel==_selectedLevelPath || (_blitCompanionLevel==_selectedLevelPath && _blitCompanionWantsPrefabs && _singleViewSwaps.empty()));
  if(waitingForCompanion) {
    if(_rainProbeWaitStarted<0.0f){_rainProbeWaitStarted=now;return;}
    if(now-_rainProbeWaitStarted<10.0f)return;
  }
  _slowProbes.erase(std::remove_if(_slowProbes.begin(), _slowProbes.end(),
                                   [this](UnityEngine::ReflectionProbe* probe) { return !IsAlive(probe); }),
                    _slowProbes.end());
  for (auto it = _rainProbeRenders.begin(); it != _rainProbeRenders.end();) {
    if (std::find(_slowProbes.begin(), _slowProbes.end(), it->first) == _slowProbes.end()) it = _rainProbeRenders.erase(it);
    else ++it;
  }
  for (auto* probe : _slowProbes) {
    auto gameObject = probe->get_gameObject();
    if (!probe->get_enabled() || probe->get_refreshMode().value__ != 2 || !IsAlive(gameObject.unsafePtr()) || !gameObject->get_activeInHierarchy()) continue;
    auto found = _rainProbeRenders.find(probe);
    if (found != _rainProbeRenders.end() && found->second >= 0 && !probe->IsFinishedRendering(found->second)) continue;
    int const id = probe->RenderProbe();
    if (id >= 0) _rainProbeRenders[probe] = id;
    else _rainProbeRenders.erase(probe);
  }
}

void Runtime::ConfigureMirrorCamera(UnityEngine::Camera* camera) {
  if (!UsingPcConversion() || !_currentBeatmapData || _isResetting || !IsAlive(camera)) return;
  auto* go = camera->get_gameObject().unsafePtr();
  if (!IsAlive(go)) return;
  if (!IsAlive(go->GetComponent<SingleViewCameraShaders*>())) go->AddComponent<SingleViewCameraShaders*>();
}
template<class Block> static bool ReadYouCutout(Block* block, int id, float& result) {
  if constexpr (requires(Block* b) { b->HasFloat(id); }) {
    if (!block->HasFloat(id)) return false;
  }
  result=block->GetFloat(id);
  return std::isfinite(result);
}
template<class Block> static bool ReadYouArrowAlpha(Block* block, int id, float& result) {
  if constexpr (requires(Block* b) { b->HasColor(id); }) {
    if (block->HasColor(id)) { result=block->GetColor(id).a;return std::isfinite(result); }
  }
  return false;
}
void Runtime::SynchronizeBorrowedNoteVisibility() {
  if(_isResetting||!HasVisualSession()||_noteReplacements.empty())return;
  if(!_sharedColorPropertyBlock){auto* created=UnityEngine::MaterialPropertyBlock::New_ctor();if(created)_sharedColorPropertyBlock.emplace(created);}
  auto* block=_sharedColorPropertyBlock?_sharedColorPropertyBlock.ptr():nullptr;if(!block)return;
  static int const cutout=UnityEngine::Shader::PropertyToID(u"_Cutout");
  for(auto& [note,rep]:_noteReplacements) {
    if(!rep.personalNote||!IsAlive(note)||!note->get_gameObject()->get_activeInHierarchy())continue;
    if(IsAlive(rep.personalBodySource)&&IsAlive(rep.personalScaleRoot)) {
      block->Clear();rep.personalBodySource->GetPropertyBlock(block);float raw=0.f;
      if(ReadYouCutout(block,cutout,raw)) {
        float const visibility=BorrowedModelPolicy::Visibility(raw);
        if(std::abs(visibility-rep.personalLastVisibility)>.0001f) {
          auto center=rep.personalScaleCenter;float s=BorrowedModelPolicy::Scale(visibility);
          rep.personalScaleRoot->set_localScale(UnityEngine::Vector3(s,s,s));
          rep.personalScaleRoot->set_localPosition(UnityEngine::Vector3(center.x*(1.f-s),center.y*(1.f-s),center.z*(1.f-s)));
          if(visibility<=.0001f) {
            for(auto* renderer:rep.replacementRenderers)if(IsAlive(renderer)&&(renderer->get_enabled()||std::find(rep.distanceDisabled.begin(),rep.distanceDisabled.end(),renderer)!=rep.distanceDisabled.end())) {
              rep.personalVisibilityHidden.push_back(renderer);renderer->set_enabled(false);
            }
          } else {
            for(auto* renderer:rep.personalVisibilityHidden)if(IsAlive(renderer)) {
              if(rep.distanceHidden) { if(std::find(rep.distanceDisabled.begin(),rep.distanceDisabled.end(),renderer)==rep.distanceDisabled.end())rep.distanceDisabled.push_back(renderer); } else renderer->set_enabled(true);
            }
            rep.personalVisibilityHidden.clear();
          }
          rep.personalLastVisibility=visibility;
        }
      }
    }
    if(!rep.personalMarkerTints.empty()) {
      auto noteColor=GetNoteColor(note);
      // Prefer the game's current per-note block hue if a color mod has set it.
      if(IsAlive(rep.personalBodySource)){block->Clear();rep.personalBodySource->GetPropertyBlock(block);auto live=block->GetColor(ColorPropertyId());
        if(BorrowedModelPolicy::Chromatic(live.r,live.g,live.b))noteColor=live;}
      for(auto const& tint:rep.personalMarkerTints)if(IsAlive(tint.renderer)) {
        auto c=tint.authored;
        if(tint.follows){float peak=std::max({c.r,c.g,c.b}),hue=std::max({noteColor.r,noteColor.g,noteColor.b,.0001f});c.r=noteColor.r*peak/hue;c.g=noteColor.g*peak/hue;c.b=noteColor.b*peak/hue;}
        block->Clear();tint.renderer->GetPropertyBlock(block);
        // Preserve the live alpha written by the note's independent cue channel.
        float alpha=0.f;if(tint.property==ColorPropertyId()&&ReadYouArrowAlpha(block,tint.property,alpha))c.a=alpha;
        block->SetColor(tint.property,c);tint.renderer->SetPropertyBlock(block);
      }
    }
  }
}
void Runtime::SynchronizeYouNoteDissolve() {
  if (_isResetting || !_currentBeatmapData || LegacyMaps::Key(_selectedLevelPath) != "bs:43a1f") return;
  int const frame = UnityEngine::Time::get_frameCount();
  bool const firstInFrame=_youDissolveFrame!=frame;
  _youDissolveFrame = frame;
  if (!_sharedColorPropertyBlock) {
    auto* created = UnityEngine::MaterialPropertyBlock::New_ctor();
    if (created) _sharedColorPropertyBlock.emplace(created);
  }
  auto* block = _sharedColorPropertyBlock ? _sharedColorPropertyBlock.ptr() : nullptr;
  if (!block) return;
  static int const cutout = UnityEngine::Shader::PropertyToID(u"_Cutout");
  for (auto& [note,replacement] : _noteReplacements) {
    if (!replacement.youDissolve || (!firstInFrame&&!replacement.youAuthoredVisibility&&!replacement.youPortalVisibility) || !IsAlive(note) || (!replacement.youAuthoredVisibility&&!IsAlive(replacement.youBodySource)) ||
        !note->get_gameObject()->get_activeInHierarchy()) continue;
    if(replacement.youAuthoredVisibility) {
      // Outro glass and its authored chain models use material visibility;
      // stock dissolve intentionally hides the underlying note.
      // Keep the material's live value, including animation, instead of
      // replacing it with stock visibility. Preserve the rest of the MPB.
      for(auto const& [renderer,arrow]:replacement.youDissolveTargets)if(IsAlive(renderer)) {
        auto slots=renderer->get_sharedMaterials();
        if(!slots||slots.size()!=1||!IsAlive(slots[0].unsafePtr())||!slots[0]->HasProperty(cutout))continue;
        block->Clear();renderer->GetPropertyBlock(block);
        block->SetFloat(cutout,slots[0]->GetFloat(cutout));renderer->SetPropertyBlock(block);
      }
      continue;
    }
    block->Clear();replacement.youBodySource->GetPropertyBlock(block);
    float rawBody=0.0f;
    if (!ReadYouCutout(block,cutout,rawBody)) continue;
    float arrowVisibility = 1.0f-std::clamp(rawBody,0.0f,1.0f);
    if (IsAlive(replacement.youArrowSource)) {
      block->Clear();replacement.youArrowSource->GetPropertyBlock(block);
      // Arrows may use a separate MPB; leave body and arrow independent.
      float rawArrow=0.0f;
      if (ReadYouArrowAlpha(block,ColorPropertyId(),rawArrow)) arrowVisibility=std::clamp(rawArrow,0.0f,1.0f);
      else if (ReadYouCutout(block,cutout,rawArrow)) arrowVisibility=1.0f-std::clamp(rawArrow,0.0f,1.0f);
    }
    for (auto const& [renderer,arrow] : replacement.youDissolveTargets) if (IsAlive(renderer)) {
      block->Clear();renderer->GetPropertyBlock(block);
      float value=arrow?arrowVisibility:1.0f-std::clamp(rawBody,0.0f,1.0f);
      if(replacement.youPortalVisibility&&!arrow){
        auto materials=renderer->get_sharedMaterials();
        // VOID uses the same visible-fraction cutout as glass. The actual
        // portal variant uses a subtractive cut plane (raw stock cutout).
        if(materials&&materials.size()==1&&IsAlive(materials[0].unsafePtr())&&
            ShaderNameForLog(materials[0]->get_shader().unsafePtr())=="You/PortalNote"&&!materials[0]->IsKeywordEnabled(StringW("VOID")))
          value=std::clamp(rawBody,0.0f,1.0f);
      }
      block->SetFloat(cutout,value);
      renderer->SetPropertyBlock(block);
    }
  }
}
void Runtime::RefreshPersonalReflectionBindings(){
  if(_isResetting||!HasVisualSession()||_personalReflectionBindings.empty()||_personalLinearReflectionCubes.empty())return;
  // A later game MPB write or a nested camera in the same frame can replace
  // the cube. Reassert only registered borrowed renderers at each camera boundary.
  if(!_sharedColorPropertyBlock){auto* created=UnityEngine::MaterialPropertyBlock::New_ctor();if(created)_sharedColorPropertyBlock.emplace(created);}
  auto* block=_sharedColorPropertyBlock?_sharedColorPropertyBlock.ptr():nullptr;if(!block)return;
  static int const cubeId=UnityEngine::Shader::PropertyToID(u"unity_SpecCube0"),hdrId=UnityEngine::Shader::PropertyToID(u"unity_SpecCube0_HDR");
  for(auto const& [renderer,binding]:_personalReflectionBindings){
    if(!_personalLinearReflectionCubes.contains(binding.cube)||!IsAlive(renderer)||!IsAlive(binding.cube)||!renderer->get_enabled()||!renderer->get_gameObject()->get_activeInHierarchy())continue;
    block->Clear();renderer->GetPropertyBlock(block);block->SetTexture(cubeId,binding.cube);block->SetVector(hdrId,binding.hdr);renderer->SetPropertyBlock(block);
  }
}
void Runtime::CaptureRedProbeGrabBindings(UnityEngine::Camera* camera){
  auto names=GrabTextureNames();if(names.empty())return;
  if(std::any_of(_redProbeGrabScopes.begin(),_redProbeGrabScopes.end(),[camera](auto const& scope){return scope.camera==camera;}))return;
  ProbeGrabScope scope{camera,{}};
  for(auto const& name:NativeGrabFix::BindingNames(std::move(names))){
    auto* texture=UnityEngine::Shader::GetGlobalTexture(StringW(name)).unsafePtr();
    scope.bindings.emplace_back(name,IsAlive(texture)?SafePtr<UnityEngine::Texture>(texture):SafePtr<UnityEngine::Texture>());
  }
  _redProbeGrabScopes.push_back(std::move(scope));
}
void Runtime::RestoreRedProbeGrabBindings(UnityEngine::Camera* camera){
  if(camera&&std::none_of(_redProbeGrabScopes.begin(),_redProbeGrabScopes.end(),[camera](auto const& scope){return scope.camera==camera;}))return;
  while(!_redProbeGrabScopes.empty()){
    auto& scope=_redProbeGrabScopes.back();bool done=scope.camera==camera;
    for(auto& [name,texture]:scope.bindings)try{
      auto* old=texture&&IsAlive(texture.ptr())?texture.ptr():nullptr;
      if(old)if(auto* rt=il2cpp_utils::try_cast<UnityEngine::RenderTexture>(old).value_or(nullptr);IsAlive(rt)&&!rt->IsCreated())old=nullptr;
      UnityEngine::Shader::SetGlobalTexture(StringW(name),old);
    }catch(...){(void)0;}
    _redProbeGrabScopes.pop_back();if(done)break;
  }
}
void Runtime::ImportCameraPreCull(UnityEngine::Camera* camera) {
  if (IsAlive(camera) && camera->get_cameraType().value__ == 1) {
    SynchronizeYouNoteDissolve();SynchronizeBorrowedNoteVisibility();RefreshPersonalReflectionBindings();
    if(!_isResetting&&_currentBeatmapData&&!IsRenderSuspended()&&
       (_resolvedGrabOriginal||HasNativeResolvedGrabCandidate())&&camera==UnityEngine::Camera::get_main().unsafePtr())RefreshResolvedGrabTarget(camera);
  }
  if (!UsingPcConversion() || !_currentBeatmapData || _isResetting || !IsAlive(camera) || camera->get_cameraType().value__ != 16) return;
  if(HasNativeResolvedGrabCandidate())CaptureRedProbeGrabBindings(camera);
  if(!GetSingleViewMapCameras())return;
  if (SeparateEye::BeginTextureCamera(camera, camera)) return;
  if (_singleViewSwaps.empty()) return;
  if (_importProbeCameraScopes.contains(camera)) return;
  if (BeginSingleViewCamera()) _importProbeCameraScopes.insert(camera);
}
void Runtime::ImportCameraPostRender(UnityEngine::Camera* camera) {
  if (!IsAlive(camera) || camera->get_cameraType().value__ != 16) return;
  SeparateEye::EndTextureCamera(camera);
  if (_importProbeCameraScopes.erase(camera)) EndSingleViewCamera();
  RestoreRedProbeGrabBindings(camera);
}
void Runtime::InstallImportCameraCallbacks() {
  static bool installed = false;
  if (installed) return;
  installed = true;
  auto pre = custom_types::MakeDelegate<UnityEngine::Camera_CameraCallback*>(
      std::function<void(UnityEngine::Camera*)>([](UnityEngine::Camera* camera) {
        try {
          Runtime::Instance().ImportCameraPreCull(camera);
        } catch (...) {
        }
      }));
  auto post = custom_types::MakeDelegate<UnityEngine::Camera_CameraCallback*>(
      std::function<void(UnityEngine::Camera*)>([](UnityEngine::Camera* camera) {
        try {
          Runtime::Instance().ImportCameraPostRender(camera);
        } catch (...) {
        }
      }));
  UnityEngine::Camera::setStaticF_onPreCull(reinterpret_cast<UnityEngine::Camera_CameraCallback*>(
      System::Delegate::Combine(reinterpret_cast<System::Delegate*>(UnityEngine::Camera::getStaticF_onPreCull()),
                                reinterpret_cast<System::Delegate*>(pre))));
  UnityEngine::Camera::setStaticF_onPostRender(reinterpret_cast<UnityEngine::Camera_CameraCallback*>(
      System::Delegate::Combine(reinterpret_cast<System::Delegate*>(UnityEngine::Camera::getStaticF_onPostRender()),
                                reinterpret_cast<System::Delegate*>(post))));
  (void)0;
}


}
