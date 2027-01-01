#include "VivifyWireframePolicy.hpp"
#include "VivifyNativeGrabFix.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include "VivifyModelCatalog.hpp"
#include "bsml/shared/BSML.hpp"
#include "bsml/shared/BSML/MainThreadScheduler.hpp"
#include <map>
#include "main.hpp"
#include <algorithm>
#include <ctime>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include "VivifyRuntime.hpp"
#include <string>
#include <string_view>
#include <fstream>
#include <chrono>
#include <atomic>
#include <mutex>
#include <filesystem>
#include "HMUI/ViewController.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/XR/XRSettings.hpp"
#include "bsml/shared/BSML-Lite/Creation/Buttons.hpp"
#include "bsml/shared/BSML-Lite/Creation/Layout.hpp"
#include "bsml/shared/BSML-Lite/Creation/Settings.hpp"
#include "bsml/shared/BSML-Lite/Creation/Text.hpp"
#include "beatsaber-hook/shared/utils/typedefs-wrappers.hpp"
#include "HMUI/CurvedTextMeshPro.hpp"
#include "HMUI/ImageView.hpp"
#include "UnityEngine/Sprite.hpp"
#include "UnityEngine/SpriteMeshType.hpp"
#include "bsml/shared/BSML-Lite/Creation/Image.hpp"
#include "bsml/shared/Helpers/utilities.hpp"
#include "TMPro/TextMeshProUGUI.hpp"
#include "TMPro/TextOverflowModes.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "TMPro/FontStyles.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Texture2D.hpp"
#include "UnityEngine/TextureFormat.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/UI/Graphic.hpp"
#include "UnityEngine/UI/ColorBlock.hpp"
#include "UnityEngine/UI/Selectable.hpp"
#include "UnityEngine/Events/UnityAction.hpp"
#include "custom-types/shared/delegate.hpp"
#include "UnityEngine/RenderTexture.hpp"
#include "UnityEngine/Object.hpp"
#include <thread>
#include <stdexcept>
#include "UnityEngine/Vector2.hpp"
#include <cmath>
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/LayoutGroup.hpp"
#include "bsml/shared/BSML/Settings/BSMLSettings.hpp"
#include "custom-types/shared/register.hpp"
#include "scotland2/shared/modloader.h"
#include <dlfcn.h>
#include <vector>

static modloader::ModInfo modInfo{MOD_ID, VERSION, 0};
// A rebuild of the same version, shown beside it in the menu and the logs.
constexpr char const* kBuildLabel = "";

// Defined below, outside this namespace; the settings reset button re-applies it.
void EnsureConfigDefaults();

namespace {
constexpr std::string_view kMultipassRenderingConfigKey = "multipassRendering";
constexpr std::string_view kVivifyDebugLoggingConfigKey = "vivifyDebugLogging";
constexpr std::string_view kDisableBeat0FilmgrainBlitConfigKey = "disableBeat0FilmgrainBlit";
constexpr std::string_view kDisableAllBlitsConfigKey = "disableAllBlits";
constexpr std::string_view kDisableCreateCameraDepthConfigKey = "disableCreateCameraDepth";
// Ported from the rbatteries1-design/Lars27110 base.
constexpr std::string_view kDisableCustomNoteVisualsConfigKey = "disableCustomNoteVisuals";
constexpr std::string_view kDisableVisualsInMultiplayerConfigKey = "disableVisualsInMultiplayer";
constexpr std::string_view kDisableVRCenterAdjustConfigKey = "disableVRCenterAdjust";
constexpr std::string_view kConvertPcBundlesOnDeviceConfigKey = "convertPcBundlesOnDevice";
constexpr std::string_view kStandInShadingConfigKey = "standInShading";
constexpr std::string_view kSceneDepthConfigKey = "sceneDepthTexture";
constexpr std::string_view kTranslateShadersConfigKey = "translateShadersOnConversion";
constexpr std::string_view kAudioLinkConfigKey = "audioLink";
constexpr std::string_view kMapRealtimeShadowsConfigKey = "mapRealtimeShadows";
constexpr std::string_view kSingleViewMapCamerasConfigKey = "singleViewMapCameras";
constexpr std::string_view kAutoEffectResolutionConfigKey = "autoEffectResolution";
constexpr std::string_view kAutoSeparateEyeResolutionKey = "autoSeparateEyeResolution";
constexpr std::string_view kCrashRecoveryConfigKey = "crashRecovery";
constexpr std::string_view kReplayRenderModeConfigKey = "replayRenderMode";
constexpr std::string_view kBlitFixConfigKey = "blitScreenTextureFix";
// Renamed in 0.14.18 so every install starts with it off: 0.14.15 saved it
// as on, and it may be what froze converted maps in the menu.
constexpr std::string_view kPrepareShadersConfigKey = "prepareShadersInMenu";
constexpr std::string_view kGeometryEffectsConfigKey = "drawGeometryShaderEffects";
constexpr std::string_view kStandInShaderNameConfigKey = "standInShaderName";
constexpr std::string_view kEffectResolutionConfigKey = "effectResolutionPercent";
// Offscreen Culling is off by default since 0.15.3, under a new key so that
// everyone's saved "on" from earlier builds is reset once: an animator frozen
// while its objects are out of view never brings into view an object it
// animates from scale 0 or from a disabled renderer. Get Your Wish's lyrics
// and other elements only appeared with culling off (#102).
constexpr std::string_view kOffscreenCullingConfigKey = "offscreenCullingV2";
constexpr std::string_view kFarCullingConfigKey = "farCullingDistance";
bool gMultipassRenderingEnabled = false;




bool gDisableCustomNoteVisuals = false;
// Defaults to true, matching the base this was ported from: Vivify's world-space
// note/saber/debris replacements aren't validated for multiplayer lobbies, so they
// stay off there unless the player opts back in.
bool gDisableVisualsInMultiplayer = true;

// Replaces the old "allowUnsafeWindowsBundleFallback" toggle. That one handed a
// PC-built AssetBundle straight to Unity, which simply reports no assets on
// Android. This one instead retargets the archive to Android on device first
// (see VivifyBundleConvert), so the geometry/prefabs in it actually load.
// Defaults on: it only ever runs when a map has no Android bundle at all and no
// downloadable one, i.e. when the alternative is an unplayable map.
bool gConvertPcBundlesOnDevice = true;
// When a bundle's shader cannot run on this GPU, Vivify swaps in a generic
// stand-in so the mesh is at least visible. That trades "invisible" for
// "visible but wrong", and for a converted PC bundle "wrong" often means flat
// white. Turning this off leaves such meshes undrawn instead, which also means
// notes and sabers keep the game's own visuals rather than a white stand-in.
bool gStandInShading = true;
bool gSceneDepth = true;
// Vivify does not change note timing, scoring, or anything else a leaderboard
// cares about -- it changes how a map looks. Submission was nevertheless being
// turned off for every map carrying the Vivify requirement, and with it off
// BeatLeader and ScoreSaber record no replay, so Vivify maps had no replays to
// watch or render at all.
// On-device conversion now cross-compiles a PC bundle's DirectX shader programs
// to GLSL ES (VivifyDxbc) rather than only retargeting the archive, so a
// converted map can render its own shading instead of a stand-in. A shader
// using anything outside the translated subset is left exactly as it was, so
// the worst case is the behaviour this replaces. Turning this off falls back to
// the retarget-only conversion, which is the escape hatch if a translated
// bundle turns out worse than an unshaded one -- no new build required, just
// reconvert.
bool gTranslateShaders = true;
bool gAudioLink = true;
bool gMapRealtimeShadows = true;
bool gSingleViewMapCameras = true;



bool gBlitFix = true;
bool gPrepareShaders = true;
bool gGeometryEffects = true;
constexpr std::string_view kImportGeometryRightEyeCopy = "geometryRightEyeCopy";
bool gImportEstimatedLook = true;
constexpr std::string_view kImportEstimatedLook = "estimatedLook";

constexpr std::string_view kImportFoveation = "vivifyFoveationLevel", kImportNoteDistance = "noteDrawDistance", kImportFov = "fieldOfViewPercent";
bool gImportGeometryRightEyeCopy = true;
constexpr std::string_view kImportGeometryEffectsBothEyes = "geometryEffectsFlatV2";
bool gImportGeometryEffectsBothEyes = true;
constexpr std::string_view kImportExperimentalSeparateEye = "experimentalSeparateEyeRenderer";
bool gImportExperimentalSeparateEye = true;
constexpr std::string_view kImportUniformTriangleTessellation = "uniformTriangleTessellation";
bool gImportUniformTriangleTessellation = true;
constexpr char kLegacyEnabled[] = "legacyMultiviewCompatibilityV2";
constexpr char kLegacyOverrides[] = "legacyMultiviewMapOverrides";
bool gLegacyEnabled = true;
std::mutex gLegacyMutex;
std::atomic<uint64_t> gLegacyRevision{1};
std::string gAutomaticGeometryDonorMap;
bool gLegacyMasterSnapshot = true, gManualEyeSnapshot = true, gTessellationSnapshot = true;
std::map<std::string,bool,std::less<>> gLegacyMaps;
void RefreshLegacyPolicy() {
  auto const& doc=getConfig().config;
  std::map<std::string,bool,std::less<>> maps;
  if (doc.IsObject()) {
    auto it=doc.FindMember(kLegacyOverrides);
    if(it!=doc.MemberEnd() && it->value.IsObject()) for(auto const& entry:it->value.GetObject()) {
      if(entry.value.IsBool()) maps.emplace(entry.name.GetString(),entry.value.GetBool());
    }
  }
  std::lock_guard lock(gLegacyMutex);
  gLegacyMasterSnapshot=gLegacyEnabled; gLegacyMaps=std::move(maps);
  gManualEyeSnapshot=gImportExperimentalSeparateEye; gTessellationSnapshot=gImportUniformTriangleTessellation;
  gLegacyRevision.fetch_add(1, std::memory_order_release);
}
bool LegacyIncluded(std::string const& path) {
  std::lock_guard lock(gLegacyMutex); return Vivify::LegacyMaps::Included(Vivify::LegacyMaps::Key(path),gLegacyMaps,path);
}
void SetLegacyMap(std::string const& path,bool enabled) {
  auto const key=Vivify::LegacyMaps::Key(path);
  if(key.empty() || Vivify::LegacyMaps::Blocked(key)) return;
  auto& config=getConfig();auto& doc=config.config;auto& alloc=doc.GetAllocator();
  if(!doc.IsObject())doc.SetObject();
  auto it=doc.FindMember(kLegacyOverrides);
  if(it==doc.MemberEnd()) { doc.AddMember(rapidjson::Value(kLegacyOverrides,alloc),rapidjson::Value(rapidjson::kObjectType),alloc);it=doc.FindMember(kLegacyOverrides); }
  if(!it->value.IsObject())it->value.SetObject();
  auto& obj=it->value;auto existing=obj.FindMember(key.c_str());
  if(existing==obj.MemberEnd())obj.AddMember(rapidjson::Value(key.c_str(),alloc),rapidjson::Value(enabled),alloc);
  else existing->value.SetBool(enabled);
  RefreshLegacyPolicy();config.Write();
}
constexpr std::string_view kImportSeparateEyeFollowsEffectResolution = "separateEyeFollowsEffectResolution";
bool gImportSeparateEyeFollowsEffectResolution = true;
constexpr std::string_view kMapBloomRequests="allowMapBloomRequests";
bool gMapBloomRequests=true;
std::array<std::string,4> gPersonalSelections{};
constexpr char kPersonalMapProfiles[] = "personalModelMapProfiles";
std::map<std::string,std::array<std::string,4>> gPersonalMapProfiles;
std::string gModelEditMap; // Destination, never the source-map browser.
constexpr char kPersonalStockArrowKeys[] = "personalStockArrowModels";
std::set<std::string> gPersonalStockArrowModels;
constexpr char kPersonalStaticKeys[] = "personalStaticModels";
std::set<std::string> gPersonalStaticModels;

constexpr std::array<std::string_view,4> kPersonalSelectionKeys={"personalNotes","personalLeftSaber","personalRightSaber","personalRightNotes"};
constexpr std::string_view kImportGameMirrors = "gameMirrors";
bool gImportGameMirrors = true;
constexpr std::string_view kImportWindowsBundleAllMaps = "windowsBundleAllMaps";
bool gImportWindowsBundleAllMaps = false;
// Which shader to use as the stand-in, by name, overriding the automatic pick.
//
// Empty means "choose automatically". This exists because the right answer
// depends on what a particular Beat Saber build actually ships, and that list
// is only knowable from a headset: several builds shipped with a stand-in that
// turned out to render black on the device. The session log prints every
// runnable shader name, so a name from that list can be dropped in here and
// tried immediately rather than waiting for another build.
std::string gStandInShaderName;
// Percent of the eye resolution map post-process effects render at.
// Animators in a map's prefabs skip updating while none of their renderers is
// on screen (0.14.23).

// Two loads of a converted bundle that never finish put it into the
// untranslated (grey) fallback; off, that never happens (0.14.24).
// Metres beyond which the main camera draws nothing; 0 is off (0.14.23).

// Both diagnostic files live beside the mod's own data, and both are .txt.
//
}  // namespace

namespace {
void EnsureConfigObject() {
  auto& doc = getConfig().config;
  if (!doc.IsObject()) {
    doc.SetObject();
  }
}

// The string equivalent of EnsureBoolConfigValue, for settings whose value is a
// name rather than a switch.
bool EnsureStringConfigValue(std::string_view key, std::string const& defaultValue,
                             std::string& value) {
  auto& doc = getConfig().config;
  auto it = doc.FindMember(key.data());
  if (it != doc.MemberEnd() && it->value.IsString()) {
    value.assign(it->value.GetString(), it->value.GetStringLength());
    return false;
  }

  auto& allocator = doc.GetAllocator();
  value = defaultValue;
  rapidjson::Value stored(defaultValue.c_str(), static_cast<rapidjson::SizeType>(defaultValue.size()),
                          allocator);
  if (it == doc.MemberEnd()) {
    doc.AddMember(rapidjson::Value(key.data(), allocator), stored, allocator);
  } else {
    it->value = stored;
  }
  return true;
}

// The integer equivalent of EnsureBoolConfigValue; a stored value outside
// [minValue, maxValue] is replaced by the default.
bool EnsureIntConfigValue(std::string_view key, int defaultValue, int minValue, int maxValue, int& value) {
  auto& doc = getConfig().config;
  auto it = doc.FindMember(key.data());
  if (it != doc.MemberEnd() && it->value.IsInt() && it->value.GetInt() >= minValue &&
      it->value.GetInt() <= maxValue) {
    value = it->value.GetInt();
    return false;
  }

  auto& allocator = doc.GetAllocator();
  value = defaultValue;
  if (it == doc.MemberEnd()) {
    doc.AddMember(rapidjson::Value(key.data(), allocator), rapidjson::Value(defaultValue), allocator);
  } else {
    it->value.SetInt(defaultValue);
  }
  return true;
}

bool EnsureBoolConfigValue(std::string_view key, bool defaultValue, bool& value) {
  auto& doc = getConfig().config;
  auto it = doc.FindMember(key.data());
  if (it != doc.MemberEnd() && it->value.IsBool()) {
    value = it->value.GetBool();
    return false;
  }

  auto& allocator = doc.GetAllocator();
  value = defaultValue;
  if (it == doc.MemberEnd()) {
    doc.AddMember(rapidjson::Value(key.data(), allocator), rapidjson::Value(defaultValue), allocator);
  } else {
    it->value.SetBool(defaultValue);
  }
  return true;
}

// True only while the settings view controller is being constructed.
//
// BSML toggles are live the moment they exist, and a toggle that fires its
// change callback while it is still being set up writes that transient value
// straight through to the config file -- which is how "Stand-In Shading" went
// from on to off mid-session without anybody touching it, and with it every
// converted map's geometry stopped being repaired. A player cannot tap a
// control that is not on screen yet, so any change arriving in this window is
// construction noise and is dropped.
bool gSettingsMenuBuilding = false;

void SetBoolConfigValue(std::string_view key, bool enabled, bool& value) {
  if (gSettingsMenuBuilding) {
    (void)0;
    return;
  }
  auto& config = getConfig();
  auto& doc = config.config;
  EnsureConfigObject();
  auto& allocator = doc.GetAllocator();
  auto it = doc.FindMember(key.data());
  if (it == doc.MemberEnd()) {
    doc.AddMember(rapidjson::Value(key.data(), allocator), rapidjson::Value(enabled), allocator);
  } else {
    it->value.SetBool(enabled);
  }
  value = enabled;
  config.Write();
}

// "Use Windows Bundle For This Map" (0.14.29): song folder names whose PC
// bundle is converted and played even though they ship a Quest bundle.
constexpr char const* kWindowsBundleMapsConfigKey = "windowsBundleMaps";

std::string MapKeyOf(std::string const& levelPath) {
  std::string trimmed = levelPath;
  while (!trimmed.empty() && (trimmed.back() == '/' || trimmed.back() == '\\')) trimmed.pop_back();
  return std::filesystem::path(trimmed).filename().string();
}

void SetIntConfigValue(std::string_view key, int newValue, int& value) {
  if (gSettingsMenuBuilding) {
    (void)0;
    return;
  }
  auto& config = getConfig();
  auto& doc = config.config;
  EnsureConfigObject();
  auto& allocator = doc.GetAllocator();
  auto it = doc.FindMember(key.data());
  if (it == doc.MemberEnd()) {
    doc.AddMember(rapidjson::Value(key.data(), allocator), rapidjson::Value(newValue), allocator);
  } else {
    it->value.SetInt(newValue);
  }
  value = newValue;
  config.Write();
}

// Label under the bulk-convert button. The settings view controller is
// destroyed and rebuilt as the player navigates and conversion progress
// arrives asynchronously, so SafePtrUnity is used for its destroyed-object
// aware liveness check -- a plain SafePtr is not even permitted for Unity
// types.
SafePtrUnity<HMUI::CurvedTextMeshPro> gConvertStatusText;

// Settings layout (0.15.1, corrected in 0.15.3 build 2). Two things overlapped
// in the Vivify tab:
//  - a setting's label is laid out from the left edge with no width limit,
//    so a long one ran under its toggle or increment buttons. Each label now
//    shrinks to fit the room it has (TMP auto-size, down to 60%);
//  - a text whose content changes after the menu is built (conversion
//    status, the This Map row) kept the height of its first content, and a
//    longer message then drew over the widgets below it.
//
// BSML's settings list does not control its children's heights
// (childControlHeight is off), so a LayoutElement height is ignored there and
// a BSML text keeps the 0 x 0 rect it is created with. 0.15.1 gave those texts
// word wrap and an ellipsis on top of that zero-height rect, and TMP then cut
// every line away: the conversion progress, the This Map hint and the logs
// line showed nothing at all. The rect itself now gets the height, and text
// that still does not fit is drawn rather than hidden.
void FitSettingLabels(UnityEngine::Component* widget) {
  if (widget == nullptr) return;
  auto gameObject = widget->get_gameObject();
  if (!gameObject) return;
  auto texts = gameObject->GetComponentsInChildren<TMPro::TextMeshProUGUI*>(true);
  for (auto* text : texts) {
    if (text == nullptr) continue;
    float const size = text->get_fontSize();
    text->set_enableWordWrapping(false);
    text->set_fontSizeMax(size);
    text->set_fontSizeMin(size * 0.6f);
    text->set_enableAutoSizing(true);
  }
}

void FixTextHeight(HMUI::CurvedTextMeshPro* text, int lines, float lineHeight = 4.5f) {
  if (text == nullptr) return;
  float const height = static_cast<float>(lines) * lineHeight;
  text->set_enableWordWrapping(true);
  text->set_overflowMode(TMPro::TextOverflowModes::Overflow);
  auto* rect = reinterpret_cast<UnityEngine::RectTransform*>(text->get_transform().unsafePtr());
  auto size = rect->get_sizeDelta();
  size.y = height;
  rect->set_sizeDelta(size);
  auto* layout = text->get_gameObject()->GetComponent<UnityEngine::UI::LayoutElement*>();
  if (layout == nullptr) layout = text->get_gameObject()->AddComponent<UnityEngine::UI::LayoutElement*>();
  layout->set_minHeight(height);
  layout->set_preferredHeight(height);
}

// The latest conversion status, kept so the label shows it again whenever the
// menu is opened, not only while it was open when the progress arrived.
std::string gConvertStatus = "Idle";

void SetConvertStatusText(std::string const& text) {
  gConvertStatus = text;
  if (!gConvertStatusText) return;
  gConvertStatusText->set_text(StringW(text));
}

// A bar of 30 ticks, filled to done/total, in plain ASCII so the menu font has it.
std::string ProgressBarText(int done, int total) {
  constexpr int kTicks = 30;
  int filled = total > 0 ? std::clamp(done * kTicks / total, 0, kTicks) : 0;
  int const percent = total > 0 ? std::clamp(done * 100 / total, 0, 100) : 0;
  return "<color=#5fd35f>" + std::string(static_cast<size_t>(filled), '|') + "</color><color=#555555>" +
         std::string(static_cast<size_t>(kTicks - filled), '|') + "</color> " + std::to_string(percent) + "%";
}

// Settings menu state (0.14.29): the advanced widgets the "Show Advanced
// Settings" button hides and shows, and the This Map row.
std::vector<SafePtrUnity<UnityEngine::GameObject>> gAdvancedWidgets;
bool gShowAdvanced = false;
SafePtrUnity<UnityEngine::UI::Button> gAdvancedButton;
SafePtrUnity<HMUI::CurvedTextMeshPro> gThisMapText;
SafePtrUnity<UnityEngine::UI::Button> gThisMapButton;
SafePtrUnity<UnityEngine::UI::Button> gLegacyMapButton;

void RefreshThisMapRow() {
  std::string const path = Vivify::SelectedVivifyMapPath();
  std::string name = path;
  while (!name.empty() && (name.back() == '/' || name.back() == '\\')) name.pop_back();
  name = std::filesystem::path(name).filename().string();
  bool const allWindows = GetWindowsBundleAllMaps();
  bool const enabled = !path.empty() && (allWindows || GetWindowsBundleForMap(path));
  if (gThisMapText) {
    std::string line;
    if (path.empty()) {
      line = "<size=80%><color=#ffcc66>No Vivify map selected: pick one in the song list (and a difficulty "
             "that needs Vivify), then come back here</color></size>";
    } else {
      line = "<size=80%>" + name + "\n" +
             (enabled ? "<color=#5fd35f>Using its Windows (PC) bundle, converted on the headset</color>"
                      : "Using its Quest bundle when it has one") +
             "</size>";
    }
    gThisMapText->set_text(StringW(line));
  }
  if (gLegacyMapButton) {
    auto const key=Vivify::LegacyMaps::Key(path);
    bool const blocked=Vivify::LegacyMaps::Blocked(key);
    std::string label=path.empty()?"Legacy for this map: -":blocked?"Legacy for this map: excluded":LegacyIncluded(path)?"Legacy for this map: ON":"Legacy for this map: OFF";
    if(!gLegacyEnabled && !path.empty() && !blocked)label += " (master off)";
    BSML::Lite::SetButtonText(gLegacyMapButton.ptr(),StringW(label));
  }
  if (gThisMapButton) {
    BSML::Lite::SetButtonText(gThisMapButton.ptr(), StringW(path.empty() ? std::string("Use Windows Bundle: -")
                                                                         : std::string("Use Windows Bundle: ") +
                                                                               (allWindows ? "on (global)" : enabled ? "on" : "off")));
  }
}

struct ModelSource { std::string folder,title;std::vector<Vivify::Models::Choice> choices; };
std::vector<ModelSource> gModelLibrary;
std::vector<size_t> gModelSourceIndices,gModelChoiceIndices;
size_t gModelFolderIndex=0,gModelChoiceIndex=0,gModelPage=0;
bool gBrowseNotes=true,gModelOpen=false,gModelScanning=false;
float gModelYaw=20.f;
int gModelPreviewSide=0;
SafePtrUnity<HMUI::ViewController> gModelView;
SafePtrUnity<HMUI::CurvedTextMeshPro> gModelSourceText,gModelChoiceText,gModelStatusText,gModelPreviewText,gModelPageText,gModelNoticeText;
std::chrono::steady_clock::time_point gModelNoticeUntil{};
SafePtrUnity<UnityEngine::UI::Button> gModelLegacyButton,gModelNotesTab,gModelSabersTab,gModelScopeButton,gModelResetProfile,gModelStockArrowButton,gModelStaticButton;
constexpr size_t kModelPageSize=4;
std::array<SafePtrUnity<UnityEngine::UI::Button>,kModelPageSize> gModelRows;
// 0 = center, 1..4 = saber L, saber R, note L, note R.
constexpr std::array<int,4> kOverviewSlots={1,2,0,3};
constexpr std::array<const char*,4> kOverviewNames={"Saber L","Saber R","Note L","Note R"};
std::array<SafePtrUnity<HMUI::ImageView>,5> gModelImages;
std::array<SafePtrUnity<UnityEngine::Texture2D>,5> gModelTextures;
std::array<SafePtrUnity<UnityEngine::Sprite>,5> gModelSprites;
std::array<SafePtrUnity<HMUI::CurvedTextMeshPro>,4> gModelSlotTexts;
std::array<std::string,5> gModelPreviewKeys,gModelPreviewErrors;
std::array<bool,5> gModelPreviewPending{};
std::map<std::string,int> gModelPreviewRetryCount;
uint64_t gModelPreviewEpoch=0;
std::array<std::string,4> const& EditingModelSlots(){
  auto it=gPersonalMapProfiles.find(Vivify::LegacyMaps::Key(gModelEditMap));
  return !gModelEditMap.empty()&&it!=gPersonalMapProfiles.end()?it->second:gPersonalSelections;
}
void PersistMapProfiles(){
  auto& config=getConfig();auto& doc=config.config;auto& a=doc.GetAllocator();
  rapidjson::Value profiles(rapidjson::kObjectType);
  for(auto const& [key,slots]:gPersonalMapProfiles){
    rapidjson::Value values(rapidjson::kArrayType);
    for(auto const& slot:slots)values.PushBack(rapidjson::Value(slot.c_str(),a),a);
    profiles.AddMember(rapidjson::Value(key.c_str(),a),values,a);
  }
  auto it=doc.FindMember(kPersonalMapProfiles);
  if(it==doc.MemberEnd())doc.AddMember(rapidjson::Value(kPersonalMapProfiles,a),profiles,a);
  else it->value=std::move(profiles);
}
void ToggleModelStockArrow(std::string const& key){
  if(key.empty())return;
  if(!gPersonalStockArrowModels.erase(key))gPersonalStockArrowModels.insert(key);
  auto& config=getConfig();auto& doc=config.config;auto& a=doc.GetAllocator();
  rapidjson::Value values(rapidjson::kArrayType);
  for(auto const& value:gPersonalStockArrowModels)values.PushBack(rapidjson::Value(value.c_str(),a),a);
  auto it=doc.FindMember(kPersonalStockArrowKeys);
  if(it==doc.MemberEnd())doc.AddMember(rapidjson::Value(kPersonalStockArrowKeys,a),values,a);
  else it->value=std::move(values);
  config.Write();
}
void ToggleModelStatic(std::string const& key){
  if(key.empty())return;
  if(!gPersonalStaticModels.erase(key))gPersonalStaticModels.insert(key);
  auto& config=getConfig();auto& doc=config.config;auto& a=doc.GetAllocator();
  rapidjson::Value values(rapidjson::kArrayType);
  for(auto const& value:gPersonalStaticModels)values.PushBack(rapidjson::Value(value.c_str(),a),a);
  auto it=doc.FindMember(kPersonalStaticKeys);
  if(it==doc.MemberEnd())doc.AddMember(rapidjson::Value(kPersonalStaticKeys,a),values,a);
  else it->value=std::move(values);
  config.Write();
}
void SaveModelSlot(int slot,std::string value,bool write=true) {
  if(!gModelEditMap.empty()){
    auto key=Vivify::LegacyMaps::Key(gModelEditMap);
    if(key.empty())return;
    auto [it,inserted]=gPersonalMapProfiles.try_emplace(key,gPersonalSelections);
    it->second.at(slot)=std::move(value);PersistMapProfiles();if(write)getConfig().Write();return;
  }
  auto& config=getConfig();auto& doc=config.config;auto& a=doc.GetAllocator();
  auto key=kPersonalSelectionKeys.at(slot);auto it=doc.FindMember(key.data());
  if(it==doc.MemberEnd())doc.AddMember(rapidjson::Value(key.data(),a),rapidjson::Value(value.c_str(),a),a);
  else it->value.SetString(value.c_str(),a);
  gPersonalSelections[slot]=std::move(value);if(write)config.Write();
}
std::string MenuPlain(std::string text,size_t max=90){for(auto& c:text)if(c=='<'||c=='>'||c=='\n'||c=='\r')c=' ';if(text.size()>max){text.resize(max);while(!text.empty()&&(static_cast<unsigned char>(text.back())&0xc0)==0x80)text.pop_back();if(!text.empty()&&static_cast<unsigned char>(text.back())>=0xc0)text.pop_back();text+="...";}return text;}
ModelSource const* CurrentModelSource(){return gModelFolderIndex<gModelSourceIndices.size()?&gModelLibrary[gModelSourceIndices[gModelFolderIndex]]:nullptr;}
Vivify::Models::Choice const* CurrentModelChoice(){auto* source=CurrentModelSource();return source&&gModelChoiceIndex<gModelChoiceIndices.size()?&source->choices[gModelChoiceIndices[gModelChoiceIndex]]:nullptr;}
Vivify::Models::Choice const* EquippedChoice(int slot){auto const& key=EditingModelSlots()[slot];auto pos=key.find('\n');if(pos==std::string::npos)return nullptr;for(auto const& src:gModelLibrary)if(src.folder==key.substr(0,pos))for(auto const& c:src.choices)if(c.key==key.substr(pos+1))return &c;return nullptr;}
void DisposeModelTexture(UnityEngine::RenderTexture* texture){if(texture&&texture->m_CachedPtr.m_value){texture->Release();UnityEngine::Object::Destroy(texture);}}
void ClearModelImage(size_t i){
  if(gModelImages[i]){gModelImages[i]->set_sprite(nullptr);gModelImages[i]->set_enabled(false);}
  if(gModelSprites[i])UnityEngine::Object::Destroy(gModelSprites[i].ptr());gModelSprites[i].clear();
  if(gModelTextures[i])UnityEngine::Object::Destroy(gModelTextures[i].ptr());gModelTextures[i].clear();
  gModelPreviewKeys[i].clear();gModelPreviewErrors[i].clear();gModelPreviewPending[i]=false;
}
bool SetCurvedModelPreview(size_t i,UnityEngine::RenderTexture* rt){
  UnityEngine::Texture2D* texture=nullptr;UnityEngine::Sprite* sprite=nullptr;
  auto previous=UnityEngine::RenderTexture::get_active();
  try{
    int w=rt->get_width(),h=rt->get_height();
    if(w<=0||h<=0||w>512||h>512)throw std::runtime_error("invalid preview dimensions");
    texture=UnityEngine::Texture2D::New_ctor(w,h,UnityEngine::TextureFormat::RGBA32,false);
    if(!texture)throw std::runtime_error("preview texture unavailable");
    UnityEngine::RenderTexture::set_active(rt);texture->ReadPixels(UnityEngine::Rect(0,0,float(w),float(h)),0,0,false);
    UnityEngine::RenderTexture::set_active(previous);texture->Apply(false,false);
    sprite=UnityEngine::Sprite::Create(texture,UnityEngine::Rect(0,0,float(w),float(h)),UnityEngine::Vector2(.5f,.5f),100.f,0,UnityEngine::SpriteMeshType::FullRect).unsafePtr();
    if(!sprite)throw std::runtime_error("preview sprite unavailable");
    texture->Apply(false,true);
    gModelImages[i]->set_sprite(sprite);gModelImages[i]->set_enabled(true);gModelTextures[i]=texture;gModelSprites[i]=sprite;
    DisposeModelTexture(rt);return true;
  }catch(...){UnityEngine::RenderTexture::set_active(previous);if(sprite)UnityEngine::Object::Destroy(sprite);if(texture)UnityEngine::Object::Destroy(texture);DisposeModelTexture(rt);return false;}
}
void ClearAllModelImages(){++gModelPreviewEpoch;Vivify::CancelPersonalModelPreviews();for(size_t i=0;i<5;i++)ClearModelImage(i);}
std::string SlotSummary(int slot){if(EditingModelSlots()[slot].empty())return gModelEditMap.empty()?"Stock":"Map / stock";if(auto c=EquippedChoice(slot))return MenuPlain(c->label,26);return gModelScanning?"Scanning source...":"Saved source not found";}
void ShowModelNotice(std::string message,bool warning){
  if(!gModelNoticeText)return;
  gModelNoticeText->set_alpha(1.f);
  gModelNoticeText->set_text(StringW(std::string(warning?"<color=#FFD080>":"<color=#98E4B0>")+message+"</color>"));
  gModelNoticeUntil=std::chrono::steady_clock::now()+std::chrono::seconds(5);
}
void SetModelButtonText(UnityEngine::UI::Button* button,StringW value){
  if(!button)return;
  if(auto* label=button->GetComponentInChildren<HMUI::CurvedTextMeshPro*>(true))label->set_text(value);
}
void RefreshModelLabels(){
  auto* src=CurrentModelSource();auto* choice=CurrentModelChoice();
  if(gModelSourceText)gModelSourceText->set_text(StringW(gModelScanning?"Scanning installed levels...":!src?"No compatible models found":MenuPlain(src->title,72)+"\n"+std::to_string(gModelFolderIndex+1)+" / "+std::to_string(gModelSourceIndices.size())+" maps"));
  if(gModelChoiceText){std::string label=choice?MenuPlain(choice->label,70):"Select a model";if(choice&&choice->notes&&choice->sourceColors)label+="\nSource: "+std::string(choice->sourceColors==1?"Note L":choice->sourceColors==2?"Note R":"Both note colors");if(choice&&!choice->notes)label+="\nSource: "+std::string(choice->HasSaberModel(0)&&choice->HasSaberModel(1)?"Both sabers":choice->HasSaberModel(0)?"Saber L":"Saber R");gModelChoiceText->set_text(StringW(label));}
  for(size_t row=0;row<gModelRows.size();row++)if(gModelRows[row]){size_t i=gModelPage*kModelPageSize+row;bool available=src&&i<gModelChoiceIndices.size();gModelRows[row]->get_gameObject()->SetActive(available);if(available){auto const& c=src->choices[gModelChoiceIndices[i]];SetModelButtonText(gModelRows[row].ptr(),StringW(std::string(i==gModelChoiceIndex?"> ":"  ")+"["+Vivify::Models::SideLabel(c)+"] "+MenuPlain(c.label,20)));}}
  if(gModelPageText)gModelPageText->set_text(StringW(gModelChoiceIndices.empty()?"0 models":std::to_string(gModelPage+1)+" / "+std::to_string((gModelChoiceIndices.size()+kModelPageSize-1)/kModelPageSize)+" pages"));
  for(size_t i=0;i<4;i++)if(gModelSlotTexts[i])gModelSlotTexts[i]->set_text(StringW(std::string(kOverviewNames[i])+"\n"+SlotSummary(kOverviewSlots[i])+(gModelPreviewErrors[i+1].empty()||gModelTextures[i+1]?"":" (no preview)")));
  if(gModelPreviewText){std::string s=!choice?"Select a model to preview":gModelPreviewPending[0]?"Preparing preview (first use may convert bundle)...":!gModelPreviewErrors[0].empty()?gModelPreviewErrors[0]:"Mesh preview  |  "+std::string(gModelPreviewSide==0?"Left color":"Right color");gModelPreviewText->set_text(StringW(s));}
  if(gModelStatusText)gModelStatusText->set_text(StringW(Vivify::PersonalModelStatus()));
  if(gModelStockArrowButton){
    gModelStockArrowButton->get_gameObject()->SetActive(gBrowseNotes);
    gModelStockArrowButton->set_interactable(choice&&choice->notes);
    bool on=choice&&choice->notes&&GetPersonalStockArrow(Vivify::Models::Encode(*choice));
    SetModelButtonText(gModelStockArrowButton.ptr(),StringW(on?"Stock arrow: ON":"Stock arrow: OFF"));
  }
  if(gModelStaticButton){
    gModelStaticButton->set_interactable(choice!=nullptr);
    bool off=choice&&GetPersonalDisableAnimations(Vivify::Models::Encode(*choice));
    SetModelButtonText(gModelStaticButton.ptr(),StringW(off?"Effects / animation: OFF":"Effects / animation: ON"));
  }
  if(gModelScopeButton)SetModelButtonText(gModelScopeButton.ptr(),StringW(gModelEditMap.empty()?"Scope: Global":"Map: "+MenuPlain(std::filesystem::path(gModelEditMap).filename().string(),25)));
  if(gModelResetProfile)gModelResetProfile->set_interactable(!gModelEditMap.empty()&&gPersonalMapProfiles.contains(Vivify::LegacyMaps::Key(gModelEditMap)));
  if(gModelLegacyButton)SetModelButtonText(gModelLegacyButton.ptr(),StringW(!src?"Legacy: no map":Vivify::LegacyMaps::Blocked(Vivify::LegacyMaps::Key(src->folder))?"Legacy: excluded":LegacyIncluded(src->folder)?"Legacy: ON":"Legacy: OFF"));
  if(gModelNotesTab)SetModelButtonText(gModelNotesTab.ptr(),StringW(gBrowseNotes?"> Notes":"Notes"));
  if(gModelSabersTab)SetModelButtonText(gModelSabersTab.ptr(),StringW(gBrowseNotes?"Sabers":"> Sabers"));
}
void QueueModelImage(size_t image,Vivify::Models::Choice const* choice,int slot,float yaw){
  auto* spec=choice?Vivify::Models::PreviewSpec(*choice,slot):nullptr;
  if(!spec){ClearModelImage(image);return;}
  int side=Vivify::Models::IsNoteSlot(slot)?Vivify::Models::NoteSide(slot):slot-1;
  std::string key=choice->folder+"\n"+spec->asset+"\n"+std::to_string(side)+"\n"+std::to_string(yaw);
  if(key==gModelPreviewKeys[image]&&(gModelTextures[image]||gModelPreviewPending[image]||!gModelPreviewErrors[image].empty()))return;
  ClearModelImage(image);gModelPreviewKeys[image]=key;gModelPreviewPending[image]=true;auto epoch=gModelPreviewEpoch;
  Vivify::RequestPersonalModelPreview(choice->folder,spec->asset,!choice->notes,side,image==0?512:192,yaw,[image,key=std::move(key),epoch](UnityEngine::RenderTexture* tex,std::string status){
    if(!gModelOpen||epoch!=gModelPreviewEpoch||gModelPreviewKeys[image]!=key||!gModelImages[image]){DisposeModelTexture(tex);return;}
    gModelPreviewPending[image]=false;gModelPreviewErrors[image]=std::move(status);
    if(tex&&!SetCurvedModelPreview(image,tex))gModelPreviewErrors[image]="Curved preview readback unavailable";
    RefreshModelLabels();
  });
}
void RefreshModelMenu(){
  if(!gModelOpen)return;
  // Cancel stale jobs whenever the selection changes. Retain the completed
  // overview images; don't reload equipped models on every browsing click.
  ++gModelPreviewEpoch;Vivify::CancelPersonalModelPreviews();for(auto& pending:gModelPreviewPending)pending=false;
  auto* choice=CurrentModelChoice();int slot=gBrowseNotes?(gModelPreviewSide?3:0):(gModelPreviewSide?2:1);
  QueueModelImage(0,choice,slot,gModelYaw);
  for(size_t i=0;i<4;i++)QueueModelImage(i+1,EquippedChoice(kOverviewSlots[i]),kOverviewSlots[i],20.f);
  RefreshModelLabels();
}
void SetPreferredPreviewSide(){auto* c=CurrentModelChoice();gModelPreviewSide=c&&Vivify::Models::SourceSides(*c)==2?1:0;}
void SelectModelSource(){gModelChoiceIndices.clear();gModelChoiceIndex=0;gModelPage=0;gModelYaw=20.f;gModelPreviewSide=0;if(auto* src=CurrentModelSource())for(size_t i=0;i<src->choices.size();i++)if(Vivify::Models::BrowseChoice(src->choices[i],gBrowseNotes))gModelChoiceIndices.push_back(i);SetPreferredPreviewSide();RefreshModelMenu();}
void SelectModelCategory(bool notes,std::string preferredFolder={}){
  if(preferredFolder.empty())if(auto* src=CurrentModelSource())preferredFolder=src->folder;
  if(!notes&&!preferredFolder.empty()){
    // Switching from a shared RSIH source's notes to Sabers selects the single
    // visible library entry, not an unrelated alphabetical first map.
    bool shared=false;for(auto const& src:gModelLibrary)if(src.folder==preferredFolder)for(auto const& c:src.choices)if(c.sharedRsihHidden)shared=true;
    if(shared)for(auto const& src:gModelLibrary)if(std::any_of(src.choices.begin(),src.choices.end(),[](auto const& c){return Vivify::Models::CompleteRsihKit(c)&&!c.sharedRsihHidden;})){preferredFolder=src.folder;break;}
  }
  gBrowseNotes=notes;gModelSourceIndices.clear();gModelFolderIndex=0;
  for(size_t i=0;i<gModelLibrary.size();i++)if(std::any_of(gModelLibrary[i].choices.begin(),gModelLibrary[i].choices.end(),[notes](auto const& c){return Vivify::Models::BrowseChoice(c,notes);})){
    if(gModelLibrary[i].folder==preferredFolder)gModelFolderIndex=gModelSourceIndices.size();
    gModelSourceIndices.push_back(i);
  }
  SelectModelSource();
}
void MoveModelSource(int direction){if(gModelSourceIndices.empty())return;gModelFolderIndex=(gModelFolderIndex+(direction<0?gModelSourceIndices.size()-1:1))%gModelSourceIndices.size();SelectModelSource();}
void EquipModel(int target){auto* c=CurrentModelChoice();if(!c)return;auto key=Vivify::Models::Encode(*c);int l=c->notes?0:1,r=c->notes?3:2;if(target==0||target==2)SaveModelSlot(l,key,false);if(target==1||target==2)SaveModelSlot(r,key,false);getConfig().Write();RefreshModelMenu();}
void AutoConfigureModels(){
  if(gModelScanning){ShowModelNotice("Library is still scanning.",true);return;}
  auto* src=CurrentModelSource();if(!src){ShowModelNotice("Select a source map first.",true);return;}
  auto plan=Vivify::Models::PlanAutoConfigure(src->choices);
  std::string message;int applied=0;bool warning=false;
  auto append=[&](std::string const& part){if(!message.empty())message+="\n";message+=part;};
  auto apply=[&](Vivify::Models::AutoCategory const& cat,bool notes){
    using Vivify::Models::AutoIssue;
    std::string kind=notes?"note":"saber";
    if(cat.issue!=AutoIssue::None){warning=true;append(cat.issue==AutoIssue::TooMany?"More than 2 "+kind+" models detected.\nConfigure manually.":"Ambiguous "+kind+" assignments.\nConfigure manually.");return;}
    for(int side=0;side<2;side++)if(cat.slots[side]){
      SaveModelSlot(notes?(side?3:0):(side?2:1),*cat.slots[side],false);++applied;
    }
  };
  apply(plan.notes,true);apply(plan.sabers,false);
  if(applied){getConfig().Write();RefreshModelMenu();}
  if(plan.notes.issue!=Vivify::Models::AutoIssue::None&&plan.sabers.issue!=Vivify::Models::AutoIssue::None){
    message=plan.notes.issue==Vivify::Models::AutoIssue::TooMany&&plan.sabers.issue==Vivify::Models::AutoIssue::TooMany?
      "More than 2 note and saber models.\nConfigure manually.":"Conflicting note and saber models.\nConfigure manually.";
  }
  if(!warning)append(applied?"Auto-configured "+std::to_string(applied)+" model slots.":"No unambiguous models found.");
  ShowModelNotice(message,warning||!applied);
}
void ScanModelLibrary(){
  Vivify::RetryPersonalModelPreviews();gModelPreviewRetryCount.clear();
  if(gModelScanning)return;gModelScanning=true;RefreshModelLabels();
  auto roots=Vivify::ListPersonalModelSources();
  try{std::thread([roots=std::move(roots)](){std::vector<ModelSource> result;try{for(auto const& folder:roots){auto c=Vivify::Models::Scan(folder);if(!c.empty())result.push_back({folder,Vivify::Models::SongName(folder),std::move(c)});}// Collapse the seven chart-verified shared saber kits, never their notes.
        std::vector<Vivify::Models::Choice*> choices;for(auto& src:result)for(auto& c:src.choices)choices.push_back(&c);
        Vivify::Models::CollapseSharedRsihChoices(choices);
        std::sort(result.begin(),result.end(),[](auto const& a,auto const& b){return a.title<b.title;});}catch(...){}BSML::MainThreadScheduler::Schedule([result=std::move(result)]() mutable{std::string folder;if(auto* src=CurrentModelSource())folder=src->folder;gModelScanning=false;gModelSourceIndices.clear();gModelFolderIndex=0;gModelLibrary=std::move(result);if(gModelOpen){ClearAllModelImages();SelectModelCategory(gBrowseNotes,std::move(folder));}});}).detach();}catch(...){gModelScanning=false;RefreshModelLabels();}
}
void SetModelRect(UnityEngine::RectTransform* r,float l,float b,float right,float t){if(!r)return;r->set_anchorMin({l,b});r->set_anchorMax({right,t});r->set_offsetMin({0,0});r->set_offsetMax({0,0});}
void RegisterCustomModelsMenu(){
  if constexpr(kLiteBuild)return;
  BSML::Register::RegisterMainMenuViewControllerMethod("Vivify Custom Models","Vivify Custom Models","Choose and preview notes and sabers from installed maps",[](HMUI::ViewController* vc,bool first,bool,bool){
    if(!vc)return;try{
      gModelView=vc;gModelOpen=true;if(!gModelEditMap.empty())gModelEditMap=Vivify::SelectedCustomMapPath();
      if(first){auto* p=vc->get_transform().unsafePtr();
        auto text=[&](std::string const& t,float font,float l,float b,float r,float top){auto* w=BSML::Lite::CreateText(p,StringW(t),TMPro::FontStyles::Normal,font);w->set_alignment(TMPro::TextAlignmentOptions::Center);w->set_enableWordWrapping(true);w->set_enableAutoSizing(true);w->set_fontSizeMin(font*.65f);w->set_fontSizeMax(font);w->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);SetModelRect(reinterpret_cast<UnityEngine::RectTransform*>(w->get_transform().unsafePtr()),l,b,r,top);return w;};
        // Use the game's curved UI image, with BSML's native no-glow material.
        // A RawImage has flat geometry and cannot align with CurvedTextMeshPro.
        auto* whiteSprite=BSML::Utilities::ImageResources::GetWhitePixel();
        auto button=[&](std::string const& label,float l,float b,float r,float t,std::function<void()> action){
          // Build a plain button instead of cloning PracticeButton. Its
          // curved decorations and animator retain their native dimensions
          // and cannot be made to fit these compact, anchored library rows.
          auto* bg=BSML::Lite::CreateImage(p,whiteSprite);
          auto* obj=bg->get_gameObject().unsafePtr();
          obj->set_name(u"Vivify model button");
          obj->SetActive(false);
          obj->set_layer(p->get_gameObject()->get_layer());
          auto rect=bg->get_rectTransform();
          // Keep the original column width and shave only a little height.
          float const inset=.001f+(t-b)*.025f;
          SetModelRect(rect.unsafePtr(),l+.002f,b+inset,r-.002f,t-inset);
          rect->set_localScale(UnityEngine::Vector3(1.f,1.f,1.f));
          // Tint feedback multiplies the actual vertex color. Never use an
          // opaque white base and rely on a transition to make it readable.
          bg->set_color(UnityEngine::Color(.18f,.34f,.48f,.65f));
          bg->set_raycastTarget(true);
          auto* layout=obj->GetComponent<UnityEngine::UI::LayoutElement*>();
          if(layout)layout->set_ignoreLayout(true);
          auto* txt=BSML::Lite::CreateText(rect.unsafePtr(),StringW(label),TMPro::FontStyles::Normal,3.4f);
          auto* tr=reinterpret_cast<UnityEngine::RectTransform*>(txt->get_transform().unsafePtr());
          SetModelRect(tr,.035f,.04f,.965f,.96f);
          tr->set_localScale(UnityEngine::Vector3(1.f,1.f,1.f));
          txt->set_color(UnityEngine::Color(1.f,1.f,1.f,1.f));
          txt->set_alignment(TMPro::TextAlignmentOptions::Center);
          txt->set_enableWordWrapping(false);txt->set_fontSizeMin(2.5f);txt->set_fontSizeMax(3.4f);
          txt->set_enableAutoSizing(true);txt->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);
          txt->set_raycastTarget(false);
          auto* w=obj->AddComponent<UnityEngine::UI::Button*>();
          w->set_targetGraphic(bg);
          w->set_transition(UnityEngine::UI::Selectable_Transition(1)); // ColorTint
          auto colors=w->get_colors();
          colors.set_normalColor(UnityEngine::Color(1.f,1.f,1.f,1.f));
          colors.set_highlightedColor(UnityEngine::Color(1.f,1.f,1.f,1.f));
          colors.set_pressedColor(UnityEngine::Color(.68f,.78f,.88f,1.f));
          colors.set_selectedColor(UnityEngine::Color(.95f,1.f,1.f,1.f));
          colors.set_disabledColor(UnityEngine::Color(.48f,.48f,.48f,.55f));
          colors.set_colorMultiplier(1.f);colors.set_fadeDuration(.08f);w->set_colors(colors);
          w->set_onClick(UnityEngine::UI::Button::ButtonClickedEvent::New_ctor());
          if(action)w->get_onClick()->AddListener(custom_types::MakeDelegate<UnityEngine::Events::UnityAction*>(std::move(action)));
          w->set_interactable(true);
          obj->SetActive(true);
          return w;
        };
        auto image=[&](size_t i,float l,float b,float r,float t){auto* w=BSML::Lite::CreateImage(p,whiteSprite);auto* obj=w->get_gameObject().unsafePtr();obj->set_name(u"Vivify model preview");auto rect=w->get_rectTransform();SetModelRect(rect.unsafePtr(),l,b,r,t);if(auto* layout=obj->GetComponent<UnityEngine::UI::LayoutElement*>())layout->set_ignoreLayout(true);w->set_raycastTarget(false);w->set_color(UnityEngine::Color(1.f,1.f,1.f,1.f));w->set_enabled(false);gModelImages[i]=w;};
        // Soft panel backgrounds behind the three columns and the four equipped cards.
        auto panel=[&](float l,float b,float r,float t,UnityEngine::Color color){auto* w=BSML::Lite::CreateImage(p,whiteSprite);auto* obj=w->get_gameObject().unsafePtr();obj->set_name(u"Vivify library panel");auto rect=w->get_rectTransform();SetModelRect(rect.unsafePtr(),l,b,r,t);if(auto* layout=obj->GetComponent<UnityEngine::UI::LayoutElement*>())layout->set_ignoreLayout(true);w->set_color(color);w->set_raycastTarget(false);};
        panel(.01f,.015f,.32f,.905f,UnityEngine::Color(.025f,.075f,.13f,.64f));
        panel(.325f,.015f,.655f,.905f,UnityEngine::Color(.025f,.09f,.15f,.72f));
        panel(.665f,.015f,.99f,.905f,UnityEngine::Color(.025f,.075f,.13f,.64f));
        for(size_t i=0;i<4;i++){float l=(i%2==0?.67f:.835f),top=(i<2?.82f:.43f);panel(l-.003f,top-.375f,l+.148f,top+.005f,UnityEngine::Color(.10f,.17f,.24f,.72f));}
        text("<b>VIVIFY / CUSTOM MODELS</b>",4.4f,.02f,.91f,.49f,.99f);
        gModelScopeButton=button("Scope: Global",.50f,.91f,.80f,.99f,[](){
          if(!gModelEditMap.empty())gModelEditMap.clear();
          else {gModelEditMap=Vivify::SelectedCustomMapPath();if(gModelEditMap.empty()){ShowModelNotice("Select a custom level in the song browser first.",true);return;}}
          RefreshModelMenu();
        });
        gModelResetProfile=button("Use global",.81f,.91f,.98f,.99f,[](){
          if(gModelEditMap.empty())return;
          gPersonalMapProfiles.erase(Vivify::LegacyMaps::Key(gModelEditMap));PersistMapProfiles();getConfig().Write();RefreshModelMenu();
          ShowModelNotice("Map profile cleared; using global models.",false);
        });
        text("<color=#94C9F8><b>MODEL LIBRARY</b></color>",3.9f,.02f,.83f,.31f,.90f);
        gModelNotesTab=button("Notes",.02f,.75f,.16f,.82f,[](){SelectModelCategory(true);});gModelSabersTab=button("Sabers",.17f,.75f,.31f,.82f,[](){SelectModelCategory(false);});
        gModelSourceText=text("",3.6f,.02f,.65f,.31f,.745f);
        button("Previous map",.02f,.57f,.16f,.64f,[](){MoveModelSource(-1);});button("Next map",.17f,.57f,.31f,.64f,[](){MoveModelSource(1);});
        for(size_t i=0;i<kModelPageSize;i++){float top=.56f-.077f*i;gModelRows[i]=button("Model",.02f,top-.073f,.31f,top,[i](){size_t n=gModelPage*kModelPageSize+i;if(n<gModelChoiceIndices.size()){gModelChoiceIndex=n;gModelYaw=20.f;SetPreferredPreviewSide();RefreshModelMenu();}});}
        button("<",.02f,.18f,.08f,.245f,[](){if(gModelPage>0){--gModelPage;RefreshModelLabels();}});gModelPageText=text("",3.f,.085f,.18f,.245f,.245f);button(">",.25f,.18f,.31f,.245f,[](){if((gModelPage+1)*kModelPageSize<gModelChoiceIndices.size()){++gModelPage;RefreshModelLabels();}});
        button("Auto Configure",.02f,.105f,.31f,.17f,[](){AutoConfigureModels();});
        gModelLegacyButton=button("Legacy",.02f,.025f,.18f,.10f,[](){auto* src=CurrentModelSource();if(!src)return;SetLegacyMap(src->folder,!LegacyIncluded(src->folder));Vivify::SeparateEye::Reset(true);Vivify::ReselectSelectedMap();RefreshModelLabels();});button("Refresh",.19f,.025f,.31f,.10f,[](){ScanModelLibrary();});
        text("<color=#94C9F8><b>MODEL PREVIEW</b></color>",3.9f,.33f,.83f,.65f,.90f);gModelChoiceText=text("",3.6f,.33f,.74f,.65f,.83f);
        image(0,.345f,.56f,.635f,.74f);gModelPreviewText=text("",2.8f,.33f,.505f,.65f,.56f);
        button("Rotate",.33f,.35f,.48f,.43f,[](){gModelYaw=std::fmod(gModelYaw+45.f,360.f);RefreshModelMenu();});button("L / R color",.50f,.35f,.65f,.43f,[](){gModelPreviewSide=1-gModelPreviewSide;RefreshModelMenu();});
        button("Set left",.33f,.265f,.48f,.345f,[](){EquipModel(0);});button("Set right",.50f,.265f,.65f,.345f,[](){EquipModel(1);});button("Set for both",.33f,.18f,.65f,.26f,[](){EquipModel(2);});
        gModelStockArrowButton=button("Stock arrow: OFF",.33f,.105f,.65f,.175f,[](){auto* c=CurrentModelChoice();if(!c||!c->notes)return;ToggleModelStockArrow(Vivify::Models::Encode(*c));RefreshModelLabels();ShowModelNotice("Saved arrow setting for this note kit.",false);});
        gModelStaticButton=button("Effects / animation: ON",.33f,.03f,.65f,.10f,[](){auto* c=CurrentModelChoice();if(!c)return;ToggleModelStatic(Vivify::Models::Encode(*c));RefreshModelLabels();ShowModelNotice("Saved effects / animation setting for this model kit.",false);});
        gModelNoticeText=text("",2.8f,.33f,.435f,.65f,.505f);
        gModelNoticeText->set_raycastTarget(false);
        text("<color=#94C9F8><b>EQUIPPED</b></color>",3.9f,.67f,.83f,.98f,.90f);
        for(size_t i=0;i<4;i++){float l=(i%2==0?.67f:.835f),right=l+.145f,top=(i<2?.82f:.43f);gModelSlotTexts[i]=text(kOverviewNames[i],3.1f,l,top-.085f,right,top);image(i+1,l,top-.30f,right,top-.09f);button("Clear",l,top-.37f,right,top-.31f,[i](){SaveModelSlot(kOverviewSlots[i],{});RefreshModelMenu();});}
        gModelStatusText=text("",2.5f,.67f,.005f,.98f,.045f);
      }
      if(gModelLibrary.empty())ScanModelLibrary();else SelectModelCategory(gBrowseNotes);
    }catch(std::exception const& e){(void)0;}catch(...){(void)0;}
  });
}

void RegisterCompatibilitySettings() {
  if constexpr (kLiteBuild) return;
  BSML::BSMLSettings::get_instance()->TryAddSettingsMenu(
      [](HMUI::ViewController* viewController, bool firstActivation, bool, bool) {
        if (viewController == nullptr) return;
        if (!firstActivation) {
          RefreshThisMapRow();
          SetConvertStatusText(gConvertStatus);
          return;
        }
        gSettingsMenuBuilding = true;
        struct BuildGuard { ~BuildGuard() { gSettingsMenuBuilding = false; } } buildGuard;
        try {
          auto* container = BSML::Lite::CreateScrollableSettingsContainer(viewController->get_transform());
          if (container == nullptr) return;
          UnityEngine::Transform* parent = container->get_transform().unsafePtr();
          auto toggle = [&](StringW label, bool value, std::function<void(bool)> onChange) {
            auto* created = BSML::Lite::CreateToggle(parent, label, value, std::move(onChange));
            FitSettingLabels(reinterpret_cast<UnityEngine::Component*>(created));
          };
          FixTextHeight(BSML::Lite::CreateText(parent, StringW(std::string("Vivify ") + VERSION)), 1);
          gThisMapText = BSML::Lite::CreateText(parent, u"");
          FixTextHeight(gThisMapText.ptr(), 2);
          gThisMapButton = BSML::Lite::CreateUIButton(parent, u"Use Windows Bundle: -", []() {
            auto const path = Vivify::SelectedVivifyMapPath();
            if (path.empty() || GetWindowsBundleAllMaps()) { RefreshThisMapRow(); return; }
            SetWindowsBundleForMap(path, !GetWindowsBundleForMap(path));
            Vivify::ReselectSelectedMap(); RefreshThisMapRow();
          });
          toggle(u"Use Windows Bundle For All Maps", GetWindowsBundleAllMaps(), [](bool value) {
            if (gSettingsMenuBuilding) return;
            SetBoolConfigValue(kImportWindowsBundleAllMaps, value, gImportWindowsBundleAllMaps);
            Vivify::SeparateEye::Reset(true); Vivify::ReselectSelectedMap(); RefreshThisMapRow();
          });
          toggle(u"Legacy Multiview Compatibility", gLegacyEnabled, [](bool value) {
            if (gSettingsMenuBuilding) return;
            SetBoolConfigValue(kLegacyEnabled,value,gLegacyEnabled); RefreshLegacyPolicy();
            Vivify::SeparateEye::Reset(true); Vivify::ReselectSelectedMap(); RefreshThisMapRow();
          });
          gLegacyMapButton = BSML::Lite::CreateUIButton(parent,u"Legacy for this map: -",[](){
            auto const path=Vivify::SelectedVivifyMapPath();
            if(path.empty() || Vivify::LegacyMaps::Blocked(Vivify::LegacyMaps::Key(path))) {RefreshThisMapRow();return;}
            SetLegacyMap(path,!LegacyIncluded(path));
            Vivify::SeparateEye::Reset(true); Vivify::ReselectSelectedMap(); RefreshThisMapRow();
          });
          toggle(u"Bloom in Settings Setter",gMapBloomRequests,[](bool value){
            if(gSettingsMenuBuilding)return;
            SetBoolConfigValue(kMapBloomRequests,value,gMapBloomRequests);
          });
          RefreshThisMapRow();
          // Explicit maintenance only: keep automatic preparation deferred to Play.
          gConvertStatusText = BSML::Lite::CreateText(parent, u"Idle");
          FixTextHeight(gConvertStatusText.ptr(), 3);
          SetConvertStatusText(gConvertStatus);
          static auto const startConversion = [](bool force) {
            if (Vivify::IsBulkPcBundleConversionRunning()) return;
            SetConvertStatusText(force ? "Reconverting..." : "Scanning...");
            Vivify::StartBulkPcBundleConversion(
                [](Vivify::BulkConversionProgress const& progress) {
                  if (progress.finished) {
                    SetConvertStatusText(progress.status);
                    return;
                  }
                  SetConvertStatusText(ProgressBarText(progress.levelsScanned, progress.levelsTotal) + "\n" +
                                       std::to_string(progress.levelsScanned) + "/" +
                                       std::to_string(progress.levelsTotal) + "  <size=80%>" + progress.status +
                                       "</size>");
                }, force);
          };
          BSML::Lite::CreateUIButton(parent, u"Convert All PC Bundles", []() { startConversion(false); });
          BSML::Lite::CreateUIButton(parent, u"Force Reconvert All", []() { startConversion(true); });
          FixTextHeight(BSML::Lite::CreateText(parent, u" "), 3);
        } catch (...) {
          (void)0;
        }
      }, "Vivify Compatibility", false);
}
}

void TickPersonalModelMenu(bool inMenu){
  if(!gModelOpen)return;
  if(!inMenu||!gModelView||!gModelView->get_gameObject()->get_activeInHierarchy()){
    gModelOpen=false;if(gModelNoticeText)gModelNoticeText->set_text(StringW(""));gModelNoticeUntil={};ClearAllModelImages();return;
  }
  static auto last=std::chrono::steady_clock::time_point{};auto now=std::chrono::steady_clock::now();
  if(gModelNoticeUntil!=std::chrono::steady_clock::time_point{}){
    if(now>=gModelNoticeUntil){if(gModelNoticeText)gModelNoticeText->set_text(StringW(""));gModelNoticeUntil={};}
    else if(gModelNoticeText){float remaining=std::chrono::duration<float>(gModelNoticeUntil-now).count();gModelNoticeText->set_alpha(std::min(1.f,remaining/.5f));}
  }
  if(now-last>std::chrono::milliseconds(500)){last=now;if(gModelStatusText)gModelStatusText->set_text(StringW(Vivify::PersonalModelStatus()));}
  static auto lastRetry=std::chrono::steady_clock::time_point{};
  if(now-lastRetry>std::chrono::seconds(8)){
    lastRetry=now;bool retry=false;
    for(size_t i=0;i<gModelPreviewErrors.size();++i)if(gModelPreviewErrors[i].starts_with("Preview temporarily unavailable")&&gModelPreviewRetryCount[gModelPreviewKeys[i]]<4){++gModelPreviewRetryCount[gModelPreviewKeys[i]];gModelPreviewErrors[i].clear();retry=true;}
    if(retry)RefreshModelMenu();
  }
}
Configuration &getConfig() {
  static Configuration config(modInfo);
  return config;
}

bool GetMultipassRenderingEnabled() {
  // Hard-disabled regardless of gMultipassRenderingEnabled / the stored config
  // value. When enabled, MultipassKeywordController::OnPreRender() (see
  // VivifyComponents.cpp) calls Shader::SetGlobalInt("_StereoActiveEye", eye)
  // every frame a level is active, using Camera::get_stereoActiveEye(). That
  // value is only meaningful under legacy multi-pass XR rendering; Quest
  // renders single-pass-instanced, so this writes a near-arbitrary value into
  // a GLOBAL shader property that isn't scoped to Vivify's own materials --
  // any other shader reading it (note materials, UI/menu shaders, saber and
  // arc effects) gets corrupted for as long as a level is active, including
  // while paused. That's what was causing notes to go invisible after
  // entering a level and arcs/saber effects/menus to go invisible in some
  // levels. Confirmed by removing the initializer/EnsureConfigDefaults default
  // mismatch that let a stale or manually-enabled config value take effect;
  // the previous ref1 base avoided this entirely by hardcoding it off. Leave
  // this hardcoded false until MultipassKeywordController is actually fixed
  // for single-pass-instanced rendering and verified on-device.
  return false;
}



bool GetDisableBeat0FilmgrainBlit() {
  return false;
}

bool GetDisableAllBlits() {
  return false;
}

bool GetDisableCreateCameraDepth() {
  return false;
}

bool GetDisableCustomNoteVisuals() {
  return gDisableCustomNoteVisuals;
}

bool GetDisableVisualsInMultiplayer() {
  return gDisableVisualsInMultiplayer;
}

bool GetDisableVRCenterAdjust() {
  return false;
}

bool GetConvertPcBundlesOnDevice() {
  return gConvertPcBundlesOnDevice;
}

bool GetStandInShading() {
  return gStandInShading;
}

bool GetSceneDepthTexture() {
  return gSceneDepth;
}


bool GetTranslateShadersOnConversion() {
  return gTranslateShaders;
}

bool GetAudioLinkEnabled() {
  return gAudioLink;
}

bool GetSingleViewMapCameras() {
  return !kLiteBuild && gSingleViewMapCameras;
}







bool GetMapRealtimeShadows() {
  return gMapRealtimeShadows;
}

namespace {
// What conditional-dependencies' EXPOSE_API returns, laid out as in its
// utils.hpp (0.3.0). Its headers are not used: they include the old
// QuestLoader modloader header, which this scotland2 build does not have.
struct ExposedTypeInfo {
  std::string name;
  size_t size;
};
struct ExposedApi {
  ExposedTypeInfo ret;
  std::vector<ExposedTypeInfo> params;
  void* func;
};

using IsInRenderFunction = bool (*)();

// Replay's IsInRender, found through the loader rather than by file path, and
// type checked the way conditional-dependencies does before using it.
IsInRenderFunction FindReplayIsInRender() {
  CModInfo info{.id = "replay", .version = nullptr, .version_long = 0};
  CModResult mod = modloader_get_mod(&info, MatchType_IdOnly);
  if (mod.handle == nullptr) return nullptr;
  auto* exported = reinterpret_cast<ExposedApi (*)()>(dlsym(mod.handle, "__IsInRender"));
  if (exported == nullptr) return nullptr;
  ExposedApi const api = exported();
  if (api.ret.name != "bool" || api.ret.size != sizeof(bool) || !api.params.empty()) return nullptr;
  return reinterpret_cast<IsInRenderFunction>(api.func);
}

bool ReplayModInstalled() {
  CModInfo info{.id = "replay", .version = nullptr, .version_long = 0};
  return modloader_get_mod(&info, MatchType_IdOnly).handle != nullptr;
}

// Whether the Replay mod is rendering a replay right now. The lookup is
// retried until it succeeds, since one made before Replay has loaded would
// otherwise stay empty for the session.
bool ReplayModIsRendering() {
  static std::atomic<IsInRenderFunction> isInRender{nullptr};
  auto function = isInRender.load();
  if (function == nullptr) {
    function = FindReplayIsInRender();
    if (function == nullptr) return false;
    isInRender.store(function);
  }
  return function();
}
}

// Single-view programs are what replay renderers draw, but the headset draws
// none of them: a player who left this on got black maps (#92, #93). So it
// only applies while the Replay mod is actually rendering (0.14.28).
bool GetReplayRenderMode() {
  return false;
}

// The setting itself, rendering or not: while it is on and Replay is
// installed, maps get their single-view conversion prepared ahead of a render.
bool GetWindowsBundleForMap(std::string const& levelPath) {
  if (kLiteBuild || levelPath.empty()) return false;
  if (GetWindowsBundleAllMaps()) return true;
  auto const& doc = getConfig().config;
  if (!doc.IsObject()) return false;
  auto it = doc.FindMember(kWindowsBundleMapsConfigKey);
  if (it == doc.MemberEnd() || !it->value.IsArray()) return false;
  std::string const key = MapKeyOf(levelPath);
  for (auto const& entry : it->value.GetArray()) {
    if (entry.IsString() && key == entry.GetString()) return true;
  }
  return false;
}

void SetWindowsBundleForMap(std::string const& levelPath, bool enabled) {
  if (kLiteBuild || levelPath.empty()) return;
  auto& config = getConfig();
  auto& doc = config.config;
  EnsureConfigObject();
  auto& allocator = doc.GetAllocator();
  auto it = doc.FindMember(kWindowsBundleMapsConfigKey);
  if (it == doc.MemberEnd() || !it->value.IsArray()) {
    if (it != doc.MemberEnd()) doc.RemoveMember(it);
    doc.AddMember(rapidjson::Value(kWindowsBundleMapsConfigKey, allocator), rapidjson::Value(rapidjson::kArrayType),
                  allocator);
    it = doc.FindMember(kWindowsBundleMapsConfigKey);
  }
  auto& list = it->value;
  std::string const key = MapKeyOf(levelPath);
  for (auto entry = list.Begin(); entry != list.End();) {
    entry = entry->IsString() && key == entry->GetString() ? list.Erase(entry) : entry + 1;
  }
  if (enabled) list.PushBack(rapidjson::Value(key.c_str(), allocator), allocator);
  config.Write();
}

bool GetReplayRenderModeSetting() {
  return false;
}

bool GetReplayModInstalled() {
  return ReplayModInstalled();
}

bool GetBlitScreenTextureFix() {
  return !kLiteBuild && gBlitFix;
}

bool GetPrepareShadersBeforePlaying() {
  return !kLiteBuild && gPrepareShaders;
}

bool GetEstimatedLook() { return gImportEstimatedLook; }
int GetVivifyFoveationLevel() { return 0; }
int GetNoteDrawDistance() { return 0; }
int GetFieldOfViewPercent() { return 100; }
bool GetGeometryRightEyeCopy() { return gImportGeometryRightEyeCopy; }
bool GetGeometryEffectsBothEyes() { return gImportGeometryEffectsBothEyes; }
namespace {
struct EyePolicyCache { std::string path; uint64_t revision=0; bool geometry=false, legacy=false, eye=false; };
EyePolicyCache const& EyePolicyFor(std::string const& path) {
  static thread_local EyePolicyCache cached;
  auto rev=gLegacyRevision.load(std::memory_order_acquire);
  if(cached.revision==rev && cached.geometry==gGeometryEffects && cached.path==path) return cached;
  std::lock_guard lock(gLegacyMutex);
  auto key=Vivify::LegacyMaps::Key(path);
  cached.path=path;cached.revision=gLegacyRevision.load(std::memory_order_relaxed);cached.geometry=gGeometryEffects;
  cached.legacy=gLegacyMasterSnapshot && Vivify::LegacyMaps::Included(key,gLegacyMaps,path);
  cached.eye=(gGeometryEffects && !path.empty() && gAutomaticGeometryDonorMap==path) || gManualEyeSnapshot || gTessellationSnapshot || cached.legacy;
  return cached;
}
}
bool GetLegacyCompatibilityForMap(std::string const& path) { return !kLiteBuild && EyePolicyFor(path).legacy; }
bool GetLegacyPerEyeCompatibility() { return !GetReplayRenderMode() && GetLegacyCompatibilityForMap(Vivify::SelectedVivifyMapPathRef()); }
void SetAutomaticGeometryDonorMap(std::string const& path,bool needed) {
  std::lock_guard lock(gLegacyMutex);
  if(needed ? gAutomaticGeometryDonorMap!=path : gAutomaticGeometryDonorMap==path) {
    gAutomaticGeometryDonorMap=needed?path:std::string{};
    gLegacyRevision.fetch_add(1,std::memory_order_release);
  }
}
bool GetSeparateEyeForMap(std::string const& path) { return !kLiteBuild && EyePolicyFor(path).eye; }
bool GetExperimentalSeparateEye() { return !GetReplayRenderMode() && GetSeparateEyeForMap(Vivify::SelectedVivifyMapPathRef()); }
bool GetUniformTriangleTessellation() { return gImportUniformTriangleTessellation; }
bool GetSeparateEyeFollowsEffectResolution() { return gImportSeparateEyeFollowsEffectResolution; }
bool GetAllowMapBloomRequests() {return gMapBloomRequests;}
std::array<std::string,4> GetPersonalModelSelections() { return gPersonalSelections; }
bool GetPersonalStockArrow(std::string const& choice){return !choice.empty()&&gPersonalStockArrowModels.contains(choice);}
bool GetPersonalDisableAnimations(std::string const& choice){return !choice.empty()&&gPersonalStaticModels.contains(choice);}
bool HasPersonalModelOverride(std::string const& path){return !path.empty()&&gPersonalMapProfiles.contains(Vivify::LegacyMaps::Key(path));}
std::array<std::string,4> GetPersonalModelSelectionsForMap(std::string const& path){
  auto it=gPersonalMapProfiles.find(Vivify::LegacyMaps::Key(path));return !path.empty()&&it!=gPersonalMapProfiles.end()?it->second:gPersonalSelections;
}
bool GetGameMirrors() { return gImportGameMirrors; }
bool GetWindowsBundleAllMaps() { return gImportWindowsBundleAllMaps; }
bool GetSeparateEyeKeepSceneDepth() { return false; }
bool GetDrawGeometryShaderEffects() {
  return gGeometryEffects;
}

bool GetCrashGuard() {
  return false;
}

// Behind each post-0.14.7 getter below, the lite build answers with 0.14.7's
// behaviour whatever the saved value says, so a lite install never reads a
// setting it does not show.
bool GetOffscreenCulling() {
  return false;
}

int GetFarCullingDistance() {
  return 0;
}

int GetEffectResolutionPercent() { return 100; }

float GetEffectResolutionScale() {
  return static_cast<float>(GetEffectResolutionPercent()) / 100.0f;
}

std::string GetStandInShaderName() {
  return gStandInShaderName;
}

void EnsureConfigDefaults() {
  auto& config = getConfig();
  auto& doc = config.config;
  EnsureConfigObject();
  bool needsWrite = doc.RemoveMember("experimentalGpuInstancingR76");
  needsWrite |= doc.RemoveMember("mapReflectionProbesV2");
  needsWrite |= doc.RemoveMember("fullReflectionProbesR118");

  // Apply the stable revision-49 preset once to existing installations as well
  // as new ones. Remove only the preset's settings (plus conflicting legacy
  // rendering overrides), then use the same defaults as a fresh install.
  // The persisted marker prevents subsequent launches from undoing menu edits.
  constexpr char kStablePresetApplied[] = "stable62Revision49DefaultsApplied";
  const auto preset = doc.FindMember(kStablePresetApplied);
  const bool applyStablePreset = preset == doc.MemberEnd() ||
      !preset->value.IsBool() || !preset->value.GetBool();
  if (applyStablePreset) {
    constexpr std::string_view presetKeys[] = {
      kMultipassRenderingConfigKey, kDisableCustomNoteVisualsConfigKey,
      kDisableVisualsInMultiplayerConfigKey, kConvertPcBundlesOnDeviceConfigKey,
      kStandInShadingConfigKey, kSceneDepthConfigKey,
      kTranslateShadersConfigKey, kAudioLinkConfigKey, kMapRealtimeShadowsConfigKey,
      kSingleViewMapCamerasConfigKey, kBlitFixConfigKey, kPrepareShadersConfigKey,
      kGeometryEffectsConfigKey, kImportEstimatedLook, kImportGeometryRightEyeCopy,
      kImportGeometryEffectsBothEyes, kImportExperimentalSeparateEye,
      kImportUniformTriangleTessellation, kImportSeparateEyeFollowsEffectResolution,
      kImportGameMirrors, kImportWindowsBundleAllMaps,
      kLegacyEnabled,
      kPersonalSelectionKeys[0], kPersonalSelectionKeys[1],
      kPersonalSelectionKeys[2], kPersonalSelectionKeys[3], kStandInShaderNameConfigKey,
      // Do not allow old bloom migration or per-map routing choices to undo
      // the new baseline on the first launch. Personal model profiles are kept.
      kLegacyOverrides, kWindowsBundleMapsConfigKey
    };
    for (auto key : presetKeys) doc.RemoveMember(key.data());
  }

  needsWrite |= EnsureBoolConfigValue(kMultipassRenderingConfigKey, false, gMultipassRenderingEnabled);

  needsWrite |= doc.RemoveMember(kVivifyDebugLoggingConfigKey.data());
  needsWrite |= doc.RemoveMember(kDisableBeat0FilmgrainBlitConfigKey.data());
  needsWrite |= doc.RemoveMember(kDisableAllBlitsConfigKey.data());
  needsWrite |= doc.RemoveMember(kDisableCreateCameraDepthConfigKey.data());
  // R137F: migrate away from the retired Flux quality setting.
  needsWrite |= doc.RemoveMember("fluxNormalOutroQuality");
  needsWrite |= EnsureBoolConfigValue(kDisableCustomNoteVisualsConfigKey, false, gDisableCustomNoteVisuals);
  needsWrite |= EnsureBoolConfigValue(kDisableVisualsInMultiplayerConfigKey, true, gDisableVisualsInMultiplayer);
  needsWrite |= doc.RemoveMember(kDisableVRCenterAdjustConfigKey.data());
  needsWrite |= EnsureBoolConfigValue(kConvertPcBundlesOnDeviceConfigKey, true, gConvertPcBundlesOnDevice);
  needsWrite |= EnsureBoolConfigValue(kStandInShadingConfigKey, true, gStandInShading);
  needsWrite |= EnsureBoolConfigValue(kSceneDepthConfigKey, true, gSceneDepth);
  needsWrite |= EnsureBoolConfigValue(kTranslateShadersConfigKey, true, gTranslateShaders);
  needsWrite |= EnsureBoolConfigValue(kAudioLinkConfigKey, true, gAudioLink);
  needsWrite |= EnsureBoolConfigValue(kMapRealtimeShadowsConfigKey, true, gMapRealtimeShadows);
  needsWrite |= EnsureBoolConfigValue(kSingleViewMapCamerasConfigKey, true, gSingleViewMapCameras);
  needsWrite |= doc.RemoveMember(kAutoEffectResolutionConfigKey.data());
  needsWrite |= doc.RemoveMember(kAutoSeparateEyeResolutionKey.data());
  needsWrite |= doc.RemoveMember(kCrashRecoveryConfigKey.data());
  needsWrite |= doc.RemoveMember(kReplayRenderModeConfigKey.data());
  needsWrite |= EnsureBoolConfigValue(kBlitFixConfigKey, true, gBlitFix);
  needsWrite |= EnsureBoolConfigValue(kPrepareShadersConfigKey, true, gPrepareShaders);
  needsWrite |= EnsureBoolConfigValue(kGeometryEffectsConfigKey, true, gGeometryEffects);
  needsWrite |= EnsureBoolConfigValue(kImportEstimatedLook, true, gImportEstimatedLook);
  needsWrite |= doc.RemoveMember(kImportFoveation.data());
  needsWrite |= doc.RemoveMember(kImportNoteDistance.data());
  needsWrite |= doc.RemoveMember(kImportFov.data());
  needsWrite |= EnsureBoolConfigValue(kImportGeometryRightEyeCopy, true, gImportGeometryRightEyeCopy);
  needsWrite |= EnsureBoolConfigValue(kImportGeometryEffectsBothEyes, true, gImportGeometryEffectsBothEyes);
  needsWrite |= EnsureBoolConfigValue(kImportExperimentalSeparateEye, true, gImportExperimentalSeparateEye);
  needsWrite |= EnsureBoolConfigValue(kImportUniformTriangleTessellation, true, gImportUniformTriangleTessellation);
  needsWrite |= EnsureBoolConfigValue(kImportSeparateEyeFollowsEffectResolution, true, gImportSeparateEyeFollowsEffectResolution);
  needsWrite |= EnsureBoolConfigValue(kMapBloomRequests,true,gMapBloomRequests);
  needsWrite |= doc.RemoveMember("forceBloom");
  needsWrite |= doc.RemoveMember("bloomModeV2");
  for(int i=0;i<3;i++) needsWrite |= EnsureStringConfigValue(kPersonalSelectionKeys[i],std::string(),gPersonalSelections[i]);
  // Migrate old shared notes into both sides only when the new key is absent.
  needsWrite |= EnsureStringConfigValue(kPersonalSelectionKeys[3],gPersonalSelections[0],gPersonalSelections[3]);
  gPersonalStockArrowModels.clear();
  if(auto arrow=doc.FindMember(kPersonalStockArrowKeys);arrow!=doc.MemberEnd()&&arrow->value.IsArray()){
    for(auto const& key:arrow->value.GetArray())if(key.IsString()&&key.GetStringLength())gPersonalStockArrowModels.emplace(key.GetString(),key.GetStringLength());
  }
  gPersonalStaticModels.clear();
  if(auto st=doc.FindMember(kPersonalStaticKeys);st!=doc.MemberEnd()&&st->value.IsArray()){
    for(auto const& key:st->value.GetArray())if(key.IsString()&&key.GetStringLength())gPersonalStaticModels.emplace(key.GetString(),key.GetStringLength());
  }
  gPersonalMapProfiles.clear();
  if(auto profiles=doc.FindMember(kPersonalMapProfiles);profiles!=doc.MemberEnd()&&profiles->value.IsObject()){
    for(auto const& entry:profiles->value.GetObject()){
      if(!entry.value.IsArray()||entry.value.Size()!=4)continue;
      std::array<std::string,4> slots;bool valid=true;
      for(rapidjson::SizeType i=0;i<4;i++){if(!entry.value[i].IsString()){valid=false;break;}slots[i]=entry.value[i].GetString();}
      if(valid)gPersonalMapProfiles.emplace(entry.name.GetString(),std::move(slots));
    }
  }
  needsWrite |= EnsureBoolConfigValue(kImportGameMirrors, true, gImportGameMirrors);
  needsWrite |= EnsureBoolConfigValue(kImportWindowsBundleAllMaps, false, gImportWindowsBundleAllMaps);
  // Retire PC shader grafting on native Android bundles, including old saved preferences.
  needsWrite |= doc.RemoveMember("pcShadersForEmptyQuestShaders");
  needsWrite |= EnsureStringConfigValue(kStandInShaderNameConfigKey, std::string(),
                                        gStandInShaderName);
  needsWrite |= doc.RemoveMember(kEffectResolutionConfigKey.data());
  needsWrite |= doc.RemoveMember(kOffscreenCullingConfigKey.data());
  // Retire the obsolete whole-PC substitution preference on existing installs.
  needsWrite |= doc.RemoveMember("pcBundleForMissingShaders");
  needsWrite |= doc.RemoveMember(kFarCullingConfigKey.data());
  needsWrite |= EnsureBoolConfigValue(kLegacyEnabled, true, gLegacyEnabled);
  RefreshLegacyPolicy();
  if (applyStablePreset) {
    doc.RemoveMember(kStablePresetApplied);
    auto& allocator = doc.GetAllocator();
    doc.AddMember(rapidjson::Value(kStablePresetApplied, allocator),
                  rapidjson::Value(true), allocator);
    needsWrite = true;
    (void)0;
  }
  if (needsWrite) {
    config.Write();
  }
}

MOD_EXTERN_FUNC void setup(CModInfo *info) noexcept {
  *info = modInfo.to_c();
#ifndef VIVIFY_GAME_1_45_3
  // Match upstream 802136d's 1.40.8 custom-types compatibility path.
  // Its legacy debug liveness hook assumes the older Unity filter layout.
  // The supported process-only bypass retains original Unity traversal/GC.
  (void)::setenv("CT_DISABLE_LIVENESS_CHECKS", "1", 0);
#endif
  // A config file another tool or a crash left unreadable must not take the
  // game down at launch (setup is noexcept): Vivify starts from its defaults.
  try {
    getConfig().Load();
  } catch (std::exception const& ex) {
    (void)0;
    getConfig().config.SetObject();
  } catch (...) {
    getConfig().config.SetObject();
  }
  try {
    EnsureConfigDefaults();
  } catch (std::exception const& ex) {
    (void)0;
  } catch (...) {
  }
  // Note: gMultipassRenderingEnabled / gVivifyDebugLogging are intentionally NOT
  // reset here. EnsureConfigDefaults() above already loaded the saved values (or
  // wrote the defaults on first run); hardcoding them back to a fixed value here
  // would silently discard the player's saved settings-menu choice on every launch.
  (void)0;
}
MOD_EXTERN_FUNC void late_load() noexcept {
  try {
    il2cpp_functions::Init();
    custom_types::Register::AutoRegister();
    // R142F.2: manual bundle, legacy compatibility and Bloom controls.
    RegisterCompatibilitySettings();
    Vivify::LateLoad();
  } catch (std::exception const& ex) {
    try { (void)0; } catch (...) {}
  } catch (...) {
    try { (void)0; } catch (...) {}
  }
}

// Standalone compatibility accessors retained for the original Quest port.
bool IsQuestXrRuntime() {
  return UnityEngine::XR::XRSettings::get_enabled();
}

bool GetQuestCompatibilityMode() { return false; }
bool GetStaggerPrefabPrewarm() { return false; }
float GetImmediatePrefabPrewarmSeconds() { return 12.0f; }
float GetPrefabPrewarmLeadSeconds() { return 18.0f; }
int GetPrefabsPerFrame() { return 1; }
