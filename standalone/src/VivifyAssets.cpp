#include "VivifyMapSettings.hpp"
#include "VivifyPackedUnity.hpp"
#include "VivifyGeometryDonorPolicyR131.hpp"
#include <filesystem>
#include "VivifyBundleIntegrity.hpp"
#include "VivifyNetPolicy.hpp"
#include "VivifyInstancingR121.hpp"
#include "VivifyWireframePolicy.hpp"
#include "VivifyFluxR100Policy.hpp"
#include "VivifyLookEstimate.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifyProjectors.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include "VivifyFinalEffects.hpp"
#include "UnityEngine/MeshFilter.hpp"
#include "UnityEngine/MeshRenderer.hpp"
#include "UnityEngine/SkinnedMeshRenderer.hpp"
#include "UnityEngine/Bounds.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/Color32.hpp"
#include "UnityEngine/CameraClearFlags.hpp"
#include "UnityEngine/MaterialPropertyBlock.hpp"
#include "UnityEngine/StereoTargetEyeMask.hpp"
#include <deque>
#include <cmath>
#include <limits>
#include "UnityEngine/Mesh.hpp"
#include "UnityEngine/Transform.hpp"
#include "VivifyLoweredGeometry.hpp"
#include "UnityEngine/ParticleSystemRenderer.hpp"
#include "VivifyRuntimeInternal.hpp"
#include "VivifyComponents.hpp"
#include "VivifyBundleConvert.hpp"
#include "VivifyNativeFluxRepair.hpp"
#include "VivifyCompatibilityR132.hpp"
#include "VivifyTextureDecode.hpp"
#include "VivifyZip.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/Texture2D.hpp"
#include "UnityEngine/Cubemap.hpp"
#include "UnityEngine/AssetBundleRequest.hpp"
#include "UnityEngine/HideFlags.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/Light.hpp"
#include "UnityEngine/Material.hpp"
#include <set>
#include <unordered_set>
#include "UnityEngine/TextureFormat.hpp"
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <condition_variable>
#include <sys/resource.h>
#include <unistd.h>
#include <thread>
#include <tuple>
#include <vector>

namespace Vivify {

namespace {

// What conversion produces for a given input. Bumped whenever the converter
// starts writing a different bundle from the same source.
//
// A converted bundle is cached on the headset and reused forever, keyed on the
// source file. Without this, the shader-translating conversion would never run
// for any map already converted by an earlier build: the cache would answer
// first, with a bundle whose shaders are still DirectX, and the fix would look
// like it had done nothing until someone found the reconvert button.
//
//   1  retarget only (every build up to 0.9.6)
//   2  retarget plus DirectX -> GLSL ES shader translation
//   3  the same, but actually finding the DXBC: version 2 looked for the
//      container at offset zero, where Unity's own program header sits, so it
//      translated nothing at all and its caches are worth no more than a
//      version 1 one
//   4  the same, plus marking block-compressed textures readable so their
//      pixels survive load and can be decoded on device. A version 3 cache has
//      textures whose CPU copy Unity drops, which is a level that renders
//      untextured
//   5  shaders converted through m_ParsedForm: every variant Unity selects is
//      relabelled as a GLES program, vertex and fragment are linked into one
//      program the way Unity stores GLES variants, and everything is emitted
//      for the Quest's single-pass multiview eye buffer. A version 4 cache left
//      m_ParsedForm calling every program Direct3D 11, so Unity found no program
//      it could run in any converted shader (isSupported = false throughout),
//      and its programs could not have drawn into a multiview framebuffer if it
//      had
//   6  the same, translated with the reflection Unity keeps in m_ParsedForm.
//      Built bundles have no RDEF in their DXBC, so version 5 translated no
//      shader at all ("reads constant buffer b0, which its reflection data does
//      not describe" for all 355 in one session) and its caches are no better
//      than version 4's
//   7  the same, with the four-byte padding Unity expects after a program's
//      code. Unity 2019 bundles keep each program's parameter tables right
//      after its code; version 6 wrote the translated GLSL without that padding,
//      Unity read the tables from the wrong offset, and the game crashed as
//      soon as such a level was selected
//   8  the same, with GPU instancing's per-instance arrays sized at load time
//      (UNITY_RUNTIME_INSTANCING_ARRAY_SIZE) instead of at Unity's
//      placeholder of 2. Version 7 gave every instance after the second in a
//      batch garbage transforms: chords and chains were drawn in the wrong
//      places and pointing the wrong way
//   9  the same, reading the per-eye camera matrices from the UnityStereoGlobals
//      uniform block that multiview fills. Version 8 read them as loose
//      uniforms nothing keeps current, and everything a translated shader drew
//      (scenery, custom notes) landed in the wrong place
//  10  separate single-view and multiview programs (see
//      ShaderConversionOptions::separateStereoVariants) when the game uses
//      STEREO_MULTIVIEW_ON. Version 9 put multiview programs in the plain
//      variants, which GL refuses in any single-view framebuffer: blits,
//      render textures and secondary cameras on converted maps flickered or
//      showed garbage. The marker records which way a bundle was converted
//  11  small named cbuffers back to loose uniforms, large ones as uniform
//      blocks with an explicit binding. Version 10 made every named cbuffer a
//      block with no binding, all on binding 0, and custom notes lost their
//      colour
//  12  Unity 2019 bundles no longer split (see ConvertThroughParsedForm).
//      Version 10 and 11 renamed the stereo keyword only in the program
//      entries, which Unity does not select variants by; the eye cameras got
//      the single-view programs and notes and most visuals were invisible
//  13  no stereo split at all: every converted map, 2019 and 2021, gets its
//      stereo twin's multiview code in its plain variants, the layout that
//      has worked on the headset since version 9. The headset never picked a
//      variant renamed to STEREO_MULTIVIEW_ON (versions 10-12 in 2021
//      bundles, 0.14.8 in 2019 ones), so split shaders drew nothing there;
//      0.14.8's merged Hold My Hand kaleidoscope was one. Replay render mode
//      converts single-view instead, into a cache of its own
//  14  a geometry stage that cannot run (multiview forbids one) is dropped and
//      the variant's vertex and fragment linked without it, with the object-
//      to-clip transform added when the geometry stage was the one doing it.
//      Version 13 left such variants on DirectX: grey stand-ins, or nothing
//  15  a shader's own depth output (SV_Depth) is mapped from OpenGL's -1..1
//      clip depth to the 0..1 window depth. Version 14 wrote it unmapped, and
//      raymarchers that write depth drew in front of the whole scene
//  16  back to how 0.14.7 (version 12) converted, which looked best on the
//      headset: 2021 bundles split into single-view and STEREO_MULTIVIEW_ON
//      variants when the game uses that keyword, 2019 bundles not split, no
//      geometry-stage fallback, depth written as it was. Versions 13-15 drew
//      converted maps worse and started songs with longer freezes
//  17  variants a Quest never selects (GPU instancing, which converted
//      materials have turned off, and unsplit single-pass stereo) are left
//      untranslated: in 743Aether 573 of 774 program references, 336 linked
//      variants down to 90. Far less for Unity to load and the driver to
//      compile when a converted map starts
//  18  translated programs keep integers in integer variables (temps are
//      ivec4 bit registers) and copy integer literals exactly. Up to 17 they
//      sat in floats as bit patterns, and the integers 1, 2, 3 are denormals
//      there, which Adreno flushes to zero: loop counters never advanced, the
//      shader looped forever and the GPU hung on a converted map's first
//      frame. -1 (DXBC's "true") was also written 0.0, breaking conditions
//      and loop bounds
//  19  no change to the output: a fresh start for crash-guard strikes. A
//      freeze caused by another mod (Adaptive Audio Latency and others) during
//      a converted map's load counted against the map, and two put it into the
//      grey untranslated fallback for good -- 0.14.23's Yoi Okashi, whose
//      translation compiles and links cleanly
//  20  a pixel program's depth or coverage output (register 0xFFFFFFFF, its
//      system-value type sometimes left undefined) is no longer declared as a
//      colour output at layout(location = 4294967295), which no GLSL ES
//      compiler accepts: Through The Screen's depth-only AreaLit shader drew
//      nothing (0.15.0). Also picks up 0.14.27's geometry pass-through renames,
//      which went out without a version bump
//  21  single-pass instanced stereo through a geometry stage (0.15.1). The
//      vertex stage of such a variant takes the eye from SV_InstanceID even
//      though it writes no layer itself, so its instance ID now carries the
//      view as it does for a layer-writing one; the geometry stage's layer
//      write lands in a dummy under multiview instead of gl_Layer, which sent
//      every primitive to the left eye (grass in one eye, objects doubled and
//      offset between the eyes); and a geometry stage that reads the layer
//      back is translated, with the eye handed over from the vertex stage
//      (Through The Screen's ParticleScreen and Visualizer, 743 Aether)
constexpr int kBundleConversionVersion = BundleConvert::kShaderConversionVersion;

// Whether Beat Saber's own shaders use STEREO_MULTIVIEW_ON: -1 not looked yet,
// 0 no, 1 yes. Unity registers every keyword a loaded shader declares, so the
// game's shaders having been compiled with multiview variants shows up in
// Shader.GetAllGlobalKeywords(). Read on the main thread (DetectMultiviewKeyword)
// and used by conversions on worker threads.
// Which conversion a path or a conversion run is for: the normal one, or Replay
// Render Mode's single-view one. Follows the setting (GetReplayRenderMode),
// unless a thread pins it with ReplayVariantScope -- which lets a worker build
// the replay variant ahead of a render while play keeps using the normal one
// (0.14.29).
thread_local int tReplayVariantOverride = -1;

bool ReplayVariantWanted() {
  return tReplayVariantOverride >= 0 ? tReplayVariantOverride == 1 : GetReplayRenderMode();
}

struct ReplayVariantScope {
  int saved;
  explicit ReplayVariantScope(bool replay) : saved(tReplayVariantOverride) { tReplayVariantOverride = replay ? 1 : 0; }
  ~ReplayVariantScope() { tReplayVariantOverride = saved; }
  ReplayVariantScope(ReplayVariantScope const&) = delete;
  ReplayVariantScope& operator=(ReplayVariantScope const&) = delete;
};

std::atomic<int> gMultiviewKeyword{-1};

void DetectMultiviewKeyword() {
  if (gMultiviewKeyword.load() >= 0) return;
  try {
    auto keywords = UnityEngine::Shader::GetAllGlobalKeywords();
    if (!keywords || keywords.size() == 0) return;  // too early; look again later
    bool found = false;
    for (auto const& keyword : keywords) {
      if (keyword.m_Name && std::string(keyword.m_Name) == "STEREO_MULTIVIEW_ON") found = true;
    }
    gMultiviewKeyword.store(found ? 1 : 0);
    (void)0;
  } catch (...) {
    (void)0;
    gMultiviewKeyword.store(0);
  }
}

// Whether 2021 bundles are split into single-view and multiview variants: when
// the game uses STEREO_MULTIVIEW_ON, as 0.14.7 did.
bool SplitStereoVariants() {
  return gMultiviewKeyword.load() == 1;
}

// What the cache marker records about how a bundle's programs were built:
// 0 = multiview in the plain variants, 1 = 2021 bundles split,
// 4 = single-view only (replay render mode).
bool EyeCache(std::string const& dest) {
  return std::filesystem::path(dest).filename().string().ends_with("_eyes.vivify");
}
bool ReplayCache(std::string const& dest) {
  return std::filesystem::path(dest).filename().string().ends_with("_replay.vivify");
}
int ConversionSplitMode(std::string const& dest) {
  // +8: geometry-shader effects drawn without their geometry stage (setting).
  int const geometry = (GetDrawGeometryShaderEffects() ? 8 : 0) + (GetGeometryEffectsBothEyes() ? 16 : 0) + (GetGeometryRightEyeCopy() ? 32 : 0) + (EyeCache(dest) ? 64 : 0);
  int const instanceProfile = InstancingR121::Enabled() ? 256 : 0;
  if (ReplayCache(dest)) return 4 + geometry + instanceProfile;
  return (SplitStereoVariants() ? 1 : 0) + geometry + instanceProfile;
}

std::string ConversionMarkerPath(std::string const& destPath) {
  return destPath + ".version";
}

// A cached conversion counts only if it was produced by this converter, the
// same way this session would produce it. A bundle with no marker beside it
// came from a build that predates them.
bool CachedConversionIsCurrent(std::string const& destPath) {
  std::error_code ec;
  if (!PackedCache::Exists(destPath, ec) || ec) return false;
  auto marker=PackedCache::ReadText(ConversionMarkerPath(destPath));
  int version = 0;
  if (!(marker >> version)) return false;
  int split = 0;
  if (!(marker >> split)) split = 0;
  return version == kBundleConversionVersion && split == ConversionSplitMode(destPath) &&
      BundleIntegrity::Usable(BundleIntegrity::Verify(destPath).status);
}

void MarkConversionCurrent(std::string const& destPath) {
  if (!BundleIntegrity::RecordFile(destPath)) return;
  PackedCache::WriteText(ConversionMarkerPath(destPath),std::to_string(kBundleConversionVersion)+" "+std::to_string(ConversionSplitMode(destPath))+"\n");
}

// CRASH GUARD FOR CONVERTED BUNDLES
//
// A translated shader that Unity or the GPU driver cannot cope with does not
// fail politely: the process dies, with nothing in the log after "bundle
// preloaded". Left alone that repeats on every launch the moment the level is
// selected, and the only way out was deleting files by hand.
//
// So a converted bundle is loaded behind a marker file. <bundle>.loading is
// written before Unity touches the bundle and removed once loading, and the
// first seconds of play, are over. Finding it still there on the next selection
// means that load never finished. The bundle is then redone without shader
// translation (the retarget-only conversion, which loads with stand-in shading)
// and <bundle>.crashed records which converter version crashed, so a later
// version with a fix gets to try translation again.
std::string LoadingMarkerPath(std::string const& destPath) {
  return destPath + ".loading";
}

std::string CrashedMarkerPath(std::string const& destPath) {
  return destPath + ".crashed";
}

bool FileExists(std::string const& path) {
  std::error_code ec;
  return PackedCache::Exists(path, ec) && !ec;
}

// True when this converter version's translated output for destPath has already
// taken the game down once.
bool TranslationCrashedBefore(std::string const& destPath) {
  if (!GetCrashGuard()) return false;
  auto marker=PackedCache::ReadText(CrashedMarkerPath(destPath));
  int version = 0;
  if (!(marker >> version)) return false;
  int strikes = 2;  // markers from before 0.14.15 carry no count; they meant it
  marker >> strikes;
  return version == kBundleConversionVersion && strikes >= 2;
}

// Turns a leftover .loading marker into a strike in the .crashed one. The
// first strike only keeps the record: a load that never finished is as often
// the game closed during a long first shader compile, or by hand, as a real
// crash, and giving up on translation at once left maps grey for good. The
// second strike in a row throws the bundle away, so the next conversion of it
// is retarget-only. Returns true when that happened.
bool RecordInterruptedLoad(std::string const& destPath) {
  if (destPath.empty() || !FileExists(LoadingMarkerPath(destPath))) return false;
  std::error_code ec;
  PackedCache::Remove(LoadingMarkerPath(destPath), ec);
  // Crash Guard off (0.14.24): an interrupted load is not held against the
  // bundle, and it is never reconverted without translation.
  if (!GetCrashGuard()) return false;
  int strikes = 0;
  {
    auto marker=PackedCache::ReadText(CrashedMarkerPath(destPath));
    int version = 0;
    if (marker >> version && version == kBundleConversionVersion && !(marker >> strikes)) strikes = 0;
    if (version != kBundleConversionVersion) strikes = 0;
  }
  strikes++;
  {
    PackedCache::WriteText(CrashedMarkerPath(destPath),std::to_string(kBundleConversionVersion)+" "+std::to_string(strikes)+"\n");
  }
  if (strikes < 2) {
    (void)0;
    return false;
  }
  (void)0;
  PackedCache::Remove(destPath, ec);
  PackedCache::Remove(ConversionMarkerPath(destPath), ec);
  return true;
}

// True for a shader whose job is to cover the view rather than to shade a
// surface: a full-screen blit, a skybox, a stencil mask, a fog volume.
//
// The distinction matters only when nothing of the original look can be carried
// across. A stand-in on a piece of scenery is a worse-looking mesh; a stand-in
// on one of these is an opaque quad between the player and everything else.
bool IsScreenSpaceEffectShader(std::string_view shaderName) {
  std::string lowered(shaderName);
  std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  // Every word here has to name the shader's *job*, not merely appear in its
  // name, because a false positive deletes real scenery.
  //
  // "fog" was on this list and matched Swifter/SimpleTerrainFog -- the shader
  // 743Aether puts on its terrain -- so the ground, the spikes and the terrain
  // notes were all silently dropped and the map rendered as a few white shapes
  // over black. "screen" and "mask" were the same kind of mistake waiting to
  // happen; a real stencil mask is caught by "stencil" without them.
  static constexpr std::string_view screenEffects[] = {
      "blit"sv, "skybox"sv, "stencil"sv, "postpro"sv, "bokeh"sv,
      "shadowcaster"sv, "depthonly"sv, "cleardepth"sv, "vignette"sv,
  };
  for (auto effect : screenEffects) {
    if (lowered.find(effect) != std::string_view::npos) return true;
  }
  return false;
}

// Runs whichever conversion the settings ask for and flattens the two result
// shapes into one.
//
// The shader-translating path is the full conversion: it cross-compiles each
// DirectX program to GLSL ES and rebuilds the archive around the shaders that
// changed size. The retarget-only path is what this mod did before, kept as the
// setting's off position so a translation that turns out worse than an unshaded
// mesh can be backed out by reconverting rather than by waiting for a build.
struct BundleConversionOutcome {
  BundleConvert::Status status = BundleConvert::Status::Corrupt;
  std::string message;
};

// Converted bundles being written right now. Two conversions of the same
// source -- the background pass and a level selection -- both write dest
// through the same .part file, and interleaved they leave a corrupt bundle.
// The second one waits for the first, then uses its result.
std::mutex gConvertingMutex;
std::condition_variable gConvertingDone;
std::set<std::string> gConvertingDests;

struct DestClaim {
  std::string dest;
  explicit DestClaim(std::string d) : dest(std::move(d)) {
    std::unique_lock lock(gConvertingMutex);
    gConvertingDone.wait(lock, [this] { return !gConvertingDests.contains(dest); });
    gConvertingDests.insert(dest);
  }
  ~DestClaim() {
    {
      std::lock_guard lock(gConvertingMutex);
      gConvertingDests.erase(dest);
    }
    gConvertingDone.notify_all();
  }
};

using ConversionProgressCallback=std::function<void(size_t,size_t,size_t,size_t)>;
BundleConversionOutcome RunBundleConversionUnclaimed(std::string const& source, std::string const& dest, ConversionProgressCallback const& progress);

BundleConversionOutcome RunBundleConversion(std::string const& source, std::string const& dest, ConversionProgressCallback const& progress={}) {
  DestClaim const claim(dest);
  // Another conversion may have just written it.
  if (CachedConversionIsCurrent(dest)) {
    return {BundleConvert::Status::Success, "converted by another pass moments ago"};
  }
  return RunBundleConversionUnclaimed(source, dest, progress);
}

BundleConversionOutcome RunBundleConversionUnclaimed(std::string const& source, std::string const& dest, ConversionProgressCallback const& progress) {
  if (GetTranslateShadersOnConversion() && TranslationCrashedBefore(dest)) {
    auto const result = BundleConvert::ConvertToAndroid(source, dest);
    // Marked current, unlike the setting's retarget-only path: this is the
    // version's answer for this bundle until a newer converter retries it.
    if (result.status == BundleConvert::Status::Success) MarkConversionCurrent(dest);
    (void)0;
    return {result.status, result.message};
  }
  if (!GetTranslateShadersOnConversion()) {
    auto const result = BundleConvert::ConvertToAndroid(source, dest);
    // Deliberately not marked current: a retarget-only bundle is what the
    // marker exists to invalidate, so turning the setting back on has to
    // reconvert rather than reuse this.
    return {result.status, result.message};
  }
  BundleConvert::ShaderConversionOptions options;
  options.progress=progress;
  // As 0.14.7 did (version 16 above): 2021 bundles split, 2019 not.
  options.separateStereoVariants = SplitStereoVariants();
  options.splitUnity2019 = false;
  // Opt-in (setting): links a variant whose geometry stage cannot run without
  // it, instead of leaving it to a grey stand-in. Off by default since 0.14.13.
  options.dropUntranslatableGeometry = GetDrawGeometryShaderEffects();
  options.dropGeometryStages = GetGeometryEffectsBothEyes();
  options.geometryRightEyeCopy = GetGeometryRightEyeCopy();
  options.exposeRenderDependencies = EyeCache(dest);
  // See version 17 above. Converted maps only: a donor build for a Quest
  // map's empty shaders keeps everything, since Quest materials keep their
  // instancing.
  options.skipQuestUnusedVariants = !kLiteBuild;
  options.preserveInstancingVariants = InstancingR121::Enabled() && !kLiteBuild;
  options.preserveProceduralVariants = options.preserveInstancingVariants;
  options.singleViewOnly = ReplayCache(dest);
  options.ttsMobileTargets = LegacyMaps::Key(std::filesystem::path(source).parent_path().string())=="bs:43a5d";
  auto const conversion = BundleConvert::ConvertShadersToGles(source, dest, options);
  if (conversion.status == BundleConvert::Status::Success) MarkConversionCurrent(dest);
  return {conversion.status, conversion.message};
}

std::string ConvertedBundlePath(std::string const& sourceBundlePath, bool allowEyeProfile = true);

// Builds a PC bundle's single-view (Replay Render Mode) conversion in the
// background while the setting is on and the Replay mod is installed, so it is
// on disk when a render starts. Replay decides to render only when Render is
// pressed, after the map was selected and its normal conversion loaded; with
// nothing prepared, LoadMainBundle had no single-view build to switch to and
// the render drew nothing (0.14.29). Waits for the normal conversion of the
// same bundle first, so the two do not compete for memory.
void PrepareReplayVariantInBackground(std::string const& pcBundlePath) {
  if (pcBundlePath.empty() || !GetReplayRenderModeSetting() || !GetReplayModInstalled() ||
      !GetConvertPcBundlesOnDevice() || GetReplayRenderMode()) {
    return;
  }
  std::thread([pcBundlePath]() {
    try {
      std::string normal;
      {
        ReplayVariantScope const pin(false);
        normal = ConvertedBundlePath(pcBundlePath);
      }
      { DestClaim const wait(normal); }
      ReplayVariantScope const pin(true);
      std::string const dest = ConvertedBundlePath(pcBundlePath);
      if (CachedConversionIsCurrent(dest)) return;
      (void)0;
      auto const outcome = RunBundleConversion(pcBundlePath, dest);
      if (outcome.status == BundleConvert::Status::Success) {
        (void)0;
      } else {
        (void)0;
      }
    } catch (std::exception const& e) {
      (void)0;
    } catch (...) {
      (void)0;
    }
  }).detach();
}

// The single-view conversion to play instead of `bundlePath` while Replay
// renders, or empty when `bundlePath` is not a normal PC conversion or its
// single-view build is not ready.
std::string ReplayVariantFor(std::string const& bundlePath, std::string const& pcBundlePath) {
  if (pcBundlePath.empty()) return {};
  std::string normal;
  {
    ReplayVariantScope const pin(false);
    normal = ConvertedBundlePath(pcBundlePath);
  }
  if (std::filesystem::path(normal) != std::filesystem::path(bundlePath)) return {};
  ReplayVariantScope const pin(true);
  std::string const replay = ConvertedBundlePath(pcBundlePath);
  return CachedConversionIsCurrent(replay) ? replay : std::string();
}

std::string ResolveBundlePath(std::string const& levelPath) {
  std::string bundlePath = JoinPath(levelPath, kBundleFile);
  if (PackedCache::Exists(bundlePath)) {
    return bundlePath;
  }
  std::error_code ec;
  for (auto const& entry : std::filesystem::directory_iterator(levelPath, ec)) {
    if (ec) break;
    auto const& p = entry.path();
    if (p.extension() == ".vivify") {
      return p.string();
    }
  }
  return {};
}

// Finds a PC-built Vivify AssetBundle in a song folder, by content.
//
// Upstream Vivify names its bundle from VivifyController.BUNDLE_FILE,
// $"bundle{BUNDLE_SUFFIX}.vivify" where BUNDLE_SUFFIX is "Windows2021" (or
// "Windows2019" on 1.29.1), so a PC map normally ships bundleWindows2021.vivify
// -- extension included. This port's own download path writes
// bundleAndroid2021.vivify, and ResolveBundlePath already finds either by
// extension.
//
// The reason this scan is content-based rather than name-based anyway is that
// the name is only a convention: re-zipped map downloads, hand-built bundles
// and the Unity exporter's own output all turn up under other names, and a
// bundle this function fails to find is a map that can never be converted and
// so can never be played. Every candidate is checked for the UnityFS signature
// instead. Names are used only to rank equally-valid candidates: a "windows"
// name wins over a generic "bundle" name, which wins over anything else that
// happens to be a Unity archive. Prefer the 2021 Windows build for this
// Unity 2021 game: the 2019 build may use double-wide sampler2D screen
// textures rather than the array textures used by Quest multiview.
std::string ResolvePcBundlePath(std::string const& levelPath) {
  std::error_code ec;
  std::string best;
  int bestScore = -1;
  for (auto const& entry : std::filesystem::directory_iterator(levelPath, ec)) {
    if (ec) break;
    if (!entry.is_regular_file(ec) || ec) {
      ec.clear();
      continue;
    }
    auto const& path = entry.path();
    std::string lower = path.filename().string();
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    // Skip the file types a song folder is otherwise made of, then content-check
    // whatever is left. Being permissive here is the point: over-restrictive
    // name matching is what hid these bundles in the first place.
    static constexpr std::string_view kNonBundleExtensions[] = {
        ".dat", ".json", ".ogg", ".egg", ".wav", ".mp3", ".jpg", ".jpeg", ".png", ".bmp", ".txt", ".md",
    };
    std::string const extension = path.extension().string();
    std::string lowerExtension = extension;
    std::transform(lowerExtension.begin(), lowerExtension.end(), lowerExtension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (std::find(std::begin(kNonBundleExtensions), std::end(kNonBundleExtensions), lowerExtension) !=
        std::end(kNonBundleExtensions)) {
      continue;
    }

    int score = 1;
    if (lower == "bundlewindows2021.vivify") score = 5;
    else if (lower.find("windows2021") != std::string::npos) score = 4;
    else if (lower.find("windows") != std::string::npos) score = 3;
    else if (lower.find("bundle") != std::string::npos || path.extension() == ".vivify") score = 2;
    // Same-priority candidates are also deterministic. Preserve permissive
    // discovery, and never prefer a renamed/corrupt non-UnityFS file.
    std::string const candidate = path.string();
    if (score < bestScore || (score == bestScore && candidate >= best)) continue;
    if (!BundleConvert::IsUnityBundleFile(candidate)) continue;
    best = candidate;
    bestScore = score;
  }
  return best;
}

// HDR content can differ between a map's Unity 2019 and Unity 2021 Windows
// exports. Keep ResolvePcBundlePath as the preferred donor for all existing
// call sites, but let the HDR scanner inspect additional explicitly named PC
// bundles too. The primary donor is always first; at most four candidates are
// considered so a folder full of old backups cannot turn one map load into an
// unbounded bundle scan.
std::vector<std::string> ResolvePcBundleCandidates(std::string const& levelPath,
                                                   std::string const& primary) {
  std::vector<std::pair<int, std::string>> alternatives;
  std::error_code ec;
  for (auto const& entry : std::filesystem::directory_iterator(levelPath, ec)) {
    if (ec) break;
    if (!entry.is_regular_file(ec) || ec) { ec.clear(); continue; }
    auto const candidate = entry.path().string();
    if (candidate == primary || !BundleConvert::IsUnityBundleFile(candidate)) continue;
    std::string lower = entry.path().filename().string();
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.find("windows") == std::string::npos && lower.find("pc") == std::string::npos) continue;
    int score = 1;
    if (lower == "bundlewindows2021.vivify") score = 5;
    else if (lower.find("windows2021") != std::string::npos) score = 4;
    else if (lower.find("windows2019") != std::string::npos) score = 3;
    else if (lower.find("windows") != std::string::npos) score = 2;
    alternatives.emplace_back(score, candidate);
  }
  std::sort(alternatives.begin(), alternatives.end(), [](auto const& a, auto const& b) {
    if (a.first != b.first) return a.first > b.first;
    return a.second < b.second;
  });
  std::vector<std::string> result;
  if (!primary.empty()) result.push_back(primary);
  for (auto const& [score, candidate] : alternatives) {
    (void)score;
    if (result.size() >= 4) break;
    result.push_back(candidate);
  }
  return result;
}

// Where on-device-converted bundles are cached. Kept out of the song folder so
// syncing or re-downloading a map never trips over a file Vivify generated, and
// so a converted bundle is never mistaken for one the mapper shipped.
std::string const& ConvertedBundleCacheDir() {
  static std::string const path = "/sdcard/ModData/com.beatgames.beatsaber/Mods/Vivify/ConvertedBundles";
  return path;
}

// Persistent HDR repairs live beside the other generated map fixes, not in
// ConvertedBundles. One file per map is atomically replaced when either source
// bundle changes. This means a repeat visit only reads the recovered payload;
// it never has to unpack and compare both Unity bundles again.
std::string HdrFixCachePath(std::string const& levelPath) {
  static std::string const root =
      (std::filesystem::path(ConvertedBundleCacheDir()).parent_path() / "Fixes" / "HDR Fix").string();
  auto const folder = std::filesystem::path(levelPath).filename().string();
  std::string identity = LegacyMaps::Key(levelPath);
  if (identity.empty()) identity = folder;
  uint64_t hash = 1469598103934665603ull;
  for (unsigned char c : identity) { hash ^= c; hash *= 1099511628211ull; }
  std::string prefix;
  for (unsigned char c : folder) {
    if (prefix.size() >= 48) break;
    prefix.push_back((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                     (c >= 'a' && c <= 'z') || c == '-' || c == '_' ? char(c) : '_');
  }
  if (prefix.empty()) prefix = "map";
  char suffix[24];
  std::snprintf(suffix, sizeof(suffix), "_%016llx", static_cast<unsigned long long>(hash));
  return (std::filesystem::path(root) / (prefix + suffix) / "hdr-textures-v2.bin").string();
}

// Precision compatibility decisions are persistent because reading program
// stores from every bundle is expensive. The key includes both source bundle
// identities and the converter/policy versions, so a new donor or parser
// invalidates the decision automatically.
constexpr int kShaderPrecisionPolicyVersion = 1;

std::string ShaderPrecisionFixCachePath(std::string const& levelPath) {
  static std::string const root =
      (std::filesystem::path(ConvertedBundleCacheDir()).parent_path() / "Fixes" / "Shader Precision").string();
  auto const folder = std::filesystem::path(levelPath).filename().string();
  std::string identity = LegacyMaps::Key(levelPath);
  if (identity.empty()) identity = folder;
  uint64_t hash = 1469598103934665603ull;
  for (unsigned char c : identity) { hash ^= c; hash *= 1099511628211ull; }
  std::string prefix;
  for (unsigned char c : folder) {
    if (prefix.size() >= 48) break;
    prefix.push_back((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                     (c >= 'a' && c <= 'z') || c == '-' || c == '_' ? char(c) : '_');
  }
  if (prefix.empty()) prefix = "map";
  char suffix[24];
  std::snprintf(suffix, sizeof(suffix), "_%016llx", static_cast<unsigned long long>(hash));
  return (std::filesystem::path(root) / (prefix + suffix) / "shader-precision-v1.txt").string();
}

std::string ShaderPrecisionBundleStamp(std::string const& path) {
  auto const view = PackedCache::Get(BundleConvert::Utf8Path(path));
  if (view) {
    std::error_code ec;
    auto const stamp = std::filesystem::last_write_time(view->path, ec);
    if (ec) return {};
    return view->path + "|" + std::to_string(view->offset) + "|" + std::to_string(view->size) + "|" +
           std::to_string(static_cast<long long>(stamp.time_since_epoch().count()));
  }
  std::error_code ec;
  auto const size = std::filesystem::file_size(BundleConvert::Utf8Path(path), ec);
  if (ec) return {};
  auto const stamp = std::filesystem::last_write_time(BundleConvert::Utf8Path(path), ec);
  if (ec) return {};
  return std::filesystem::path(path).filename().string() + "|" + std::to_string(size) + "|" +
         std::to_string(static_cast<long long>(stamp.time_since_epoch().count()));
}

std::string ShaderPrecisionDecisionKey(std::string const& androidPath, std::string const& donorPath) {
  auto const androidStamp = ShaderPrecisionBundleStamp(androidPath);
  auto const donorStamp = ShaderPrecisionBundleStamp(donorPath);
  if (androidStamp.empty() || donorStamp.empty()) return {};
  std::string material = "VIVSHPR1|" + std::to_string(kShaderPrecisionPolicyVersion) + "|" +
      std::to_string(kBundleConversionVersion) + "|" + androidStamp + "|" + donorStamp;
  uint64_t hash = 14695981039346656037ull;
  for (unsigned char c : material) { hash ^= c; hash *= 1099511628211ull; }
  char key[24];
  std::snprintf(key, sizeof(key), "%016llx", static_cast<unsigned long long>(hash));
  return key;
}

bool ReadShaderPrecisionDecision(std::string const& path, std::string const& key, bool& useTranslatedDonor) {
  if (key.empty()) return false;
  auto input = PackedCache::ReadText(path);
  std::string magic, storedKey, decision;
  if (!(input >> magic >> storedKey >> decision) || magic != "VIVSHPR1" || storedKey != key) return false;
  if (decision == "translated") useTranslatedDonor = true;
  else if (decision == "native") useTranslatedDonor = false;
  else return false;
  return true;
}

void WriteShaderPrecisionDecision(std::string const& path, std::string const& key,
                                  bool useTranslatedDonor,
                                  std::vector<ShaderPrecisionPolicy::Mismatch> const& mismatches = {}) {
  if (key.empty()) return;
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
  if (ec) return;
  std::string record = "VIVSHPR1 " + key + " " + (useTranslatedDonor ? "translated" : "native") + "\n";
  for (auto const& mismatch : mismatches) {
    record += mismatch.shaderName + "\n";
  }
  PackedCache::WriteText(path, record);
}

constexpr std::string_view kHdrFixMagic = "VIVHDRFX";
constexpr uint32_t kHdrFixVersion = 2;
constexpr uint64_t kHdrFixMaxPayloadBytes = 64ull * 1024ull * 1024ull;
constexpr uint64_t kHdrFixMaxFileBytes = 84ull * 1024ull * 1024ull;

bool WriteHdrFixU32(std::ostream& out, uint32_t value) {
  char bytes[4];
  for (int i = 0; i < 4; ++i) bytes[i] = static_cast<char>(value >> (i * 8));
  return bool(out.write(bytes, sizeof(bytes)));
}
bool WriteHdrFixU64(std::ostream& out, uint64_t value) {
  char bytes[8];
  for (int i = 0; i < 8; ++i) bytes[i] = static_cast<char>(value >> (i * 8));
  return bool(out.write(bytes, sizeof(bytes)));
}
bool ReadHdrFixU32(std::istream& in, uint32_t& value) {
  unsigned char bytes[4];
  if (!in.read(reinterpret_cast<char*>(bytes), sizeof(bytes))) return false;
  value = 0;
  for (int i = 0; i < 4; ++i) value |= uint32_t(bytes[i]) << (i * 8);
  return true;
}
bool ReadHdrFixU64(std::istream& in, uint64_t& value) {
  unsigned char bytes[8];
  if (!in.read(reinterpret_cast<char*>(bytes), sizeof(bytes))) return false;
  value = 0;
  for (int i = 0; i < 8; ++i) value |= uint64_t(bytes[i]) << (i * 8);
  return true;
}

bool LoadHdrFixCache(std::string const& path, std::string const& expectedScanKey,
                     std::vector<BundleConvert::HdrTextureRecovery>& recoveries) {
  recoveries.clear();
  std::error_code ec;
  auto const fileBytes = std::filesystem::file_size(path, ec);
  if (ec || fileBytes < 20 || fileBytes > kHdrFixMaxFileBytes) return false;
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  char magic[8];
  if (!in.read(magic, sizeof(magic)) ||
      !std::equal(std::begin(magic), std::end(magic), kHdrFixMagic.begin())) return false;
  uint32_t version = 0, keyBytes = 0, count = 0;
  if (!ReadHdrFixU32(in, version) || version != kHdrFixVersion ||
      !ReadHdrFixU32(in, keyBytes) || keyBytes == 0 || keyBytes > 1024 * 1024 ||
      !ReadHdrFixU32(in, count) || count > 4096) return false;
  std::string scanKey(keyBytes, '\0');
  if (!in.read(scanKey.data(), static_cast<std::streamsize>(scanKey.size())) || scanKey != expectedScanKey) return false;

  uint64_t totalPayload = 0;
  std::vector<BundleConvert::HdrTextureRecovery> loaded;
  loaded.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t nameBytes = 0, width = 0, height = 0, mipCount = 0, sourceFormat = 0, sourceColorSpace = 0;
    uint64_t rgbaBytes = 0, compressedBytes = 0;
    if (!ReadHdrFixU32(in, nameBytes) || nameBytes == 0 || nameBytes > 4096 ||
        !ReadHdrFixU32(in, width) || !ReadHdrFixU32(in, height) ||
        !ReadHdrFixU32(in, mipCount) || !ReadHdrFixU32(in, sourceFormat) ||
        !ReadHdrFixU32(in, sourceColorSpace) ||
        !ReadHdrFixU64(in, rgbaBytes) || !ReadHdrFixU64(in, compressedBytes)) return false;
    if (width == 0 || width > 32768 || height == 0 || height > 32768 ||
        mipCount == 0 || mipCount > 32 || (rgbaBytes == 0) == (compressedBytes == 0)) return false;
    if (rgbaBytes > kHdrFixMaxPayloadBytes || compressedBytes > kHdrFixMaxPayloadBytes ||
        rgbaBytes > kHdrFixMaxPayloadBytes - totalPayload ||
        compressedBytes > kHdrFixMaxPayloadBytes - totalPayload - rgbaBytes) return false;
    totalPayload += rgbaBytes + compressedBytes;

    BundleConvert::HdrTextureRecovery recovery;
    recovery.name.resize(nameBytes);
    if (!in.read(recovery.name.data(), static_cast<std::streamsize>(nameBytes))) return false;
    recovery.width = static_cast<int>(width);
    recovery.height = static_cast<int>(height);
    recovery.mipCount = static_cast<int>(mipCount);
    recovery.sourceFormat = static_cast<int>(sourceFormat);
    if (sourceColorSpace > 2) return false;
    recovery.sourceColorSpace = static_cast<int32_t>(sourceColorSpace) - 1;
    if (rgbaBytes) {
      recovery.rgbaHalf.resize(static_cast<size_t>(rgbaBytes));
      if (!in.read(reinterpret_cast<char*>(recovery.rgbaHalf.data()), static_cast<std::streamsize>(rgbaBytes))) return false;
    }
    if (compressedBytes) {
      recovery.compressedData.resize(static_cast<size_t>(compressedBytes));
      if (!in.read(reinterpret_cast<char*>(recovery.compressedData.data()), static_cast<std::streamsize>(compressedBytes))) return false;
    }
    loaded.push_back(std::move(recovery));
  }
  if (in.peek() != std::char_traits<char>::eof()) return false;
  recoveries = std::move(loaded);
  return true; // An empty, valid record is a cached negative scan.
}

bool SaveHdrFixCache(std::string const& path, std::string const& scanKey,
                     std::vector<BundleConvert::HdrTextureRecovery> const& recoveries, int generation) {
  if (scanKey.empty() || scanKey.size() > 1024 * 1024 || recoveries.size() > 4096) return false;
  uint64_t totalPayload = 0;
  for (auto const& recovery : recoveries) {
    if (recovery.name.empty() || recovery.name.size() > 4096 || recovery.width <= 0 || recovery.height <= 0 ||
        recovery.mipCount <= 0 || recovery.mipCount > 32 ||
        recovery.sourceColorSpace < -1 || recovery.sourceColorSpace > 1 ||
        (recovery.rgbaHalf.empty() == recovery.compressedData.empty())) return false;
    uint64_t const rgbaBytes = recovery.rgbaHalf.size();
    uint64_t const compressedBytes = recovery.compressedData.size();
    if (rgbaBytes > kHdrFixMaxPayloadBytes || compressedBytes > kHdrFixMaxPayloadBytes ||
        rgbaBytes > kHdrFixMaxPayloadBytes - totalPayload ||
        compressedBytes > kHdrFixMaxPayloadBytes - totalPayload - rgbaBytes) return false;
    totalPayload += rgbaBytes + compressedBytes;
  }

  std::error_code ec;
  std::filesystem::path const destination(path);
  std::filesystem::create_directories(destination.parent_path(), ec);
  if (ec) return false;
  auto temporary = destination;
  temporary += ".tmp-" + std::to_string(generation);
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(kHdrFixMagic.data(), static_cast<std::streamsize>(kHdrFixMagic.size()));
    bool ok = WriteHdrFixU32(out, kHdrFixVersion) &&
              WriteHdrFixU32(out, static_cast<uint32_t>(scanKey.size())) &&
              WriteHdrFixU32(out, static_cast<uint32_t>(recoveries.size())) &&
              bool(out.write(scanKey.data(), static_cast<std::streamsize>(scanKey.size())));
    for (auto const& recovery : recoveries) {
      if (!ok) break;
      ok = WriteHdrFixU32(out, static_cast<uint32_t>(recovery.name.size())) &&
           WriteHdrFixU32(out, static_cast<uint32_t>(recovery.width)) &&
           WriteHdrFixU32(out, static_cast<uint32_t>(recovery.height)) &&
           WriteHdrFixU32(out, static_cast<uint32_t>(recovery.mipCount)) &&
           WriteHdrFixU32(out, static_cast<uint32_t>(recovery.sourceFormat)) &&
           WriteHdrFixU32(out, static_cast<uint32_t>(recovery.sourceColorSpace + 1)) &&
           WriteHdrFixU64(out, recovery.rgbaHalf.size()) &&
           WriteHdrFixU64(out, recovery.compressedData.size()) &&
           bool(out.write(recovery.name.data(), static_cast<std::streamsize>(recovery.name.size())));
      if (ok && !recovery.rgbaHalf.empty())
        ok = bool(out.write(reinterpret_cast<char const*>(recovery.rgbaHalf.data()),
                            static_cast<std::streamsize>(recovery.rgbaHalf.size())));
      if (ok && !recovery.compressedData.empty())
        ok = bool(out.write(reinterpret_cast<char const*>(recovery.compressedData.data()),
                            static_cast<std::streamsize>(recovery.compressedData.size())));
    }
    out.flush();
    if (!ok || !out.good()) {
      out.close();
      std::filesystem::remove(temporary, ec);
      return false;
    }
  }
  // POSIX rename replaces the previous cache atomically on Quest. A crash can
  // leave the old good fix intact, or the new complete one, never a partial file.
  if (std::rename(temporary.c_str(), destination.c_str()) != 0) {
    std::filesystem::remove(temporary, ec);
    return false;
  }
  return true;
}

// Cache key for a converted bundle.
//
// Deliberately built from the song folder name, the bundle file name, and the
// bundle's size and mtime -- NOT from its absolute path. The bulk pass walks
// SongCore's level roots while level selection uses
// CustomBeatmapLevel::customLevelPath, and on Android the same directory is
// reachable as /sdcard/..., /storage/emulated/0/... and
// /storage/self/primary/... . Keying on the absolute path meant those two
// routes could hash the same file differently, so a bundle converted by the
// bulk pass was not found again at level selection and the map stayed
// unplayable as though nothing had been converted.
//
// Size and mtime still invalidate the entry when the source bundle changes,
// without having to hash hundreds of megabytes.
std::string ConvertedBundlePath(std::string const& sourceBundlePath, bool allowEyeProfile) {
  std::filesystem::path const source(sourceBundlePath);
  std::string const fileName = source.filename().string();
  std::string const folderName = source.parent_path().filename().string();

  std::error_code ec;
  uint64_t size = std::filesystem::file_size(source, ec);
  if (ec) size = 0;
  ec.clear();
  auto const writeTime = std::filesystem::last_write_time(source, ec);
  uint64_t stamp = 0;
  if (!ec) stamp = static_cast<uint64_t>(writeTime.time_since_epoch().count());

  uint64_t hash = 1469598103934665603ull;
  auto mix = [&hash](std::string_view bytes) {
    for (char c : bytes) {
      hash ^= static_cast<uint8_t>(c);
      hash *= 1099511628211ull;
    }
  };
  mix(folderName);
  mix("\x1f");
  mix(fileName);
  mix("\x1f");
  mix(std::to_string(size));
  mix("\x1f");
  mix(std::to_string(stamp));
  auto const mapKey=LegacyMaps::Key(source.parent_path().string());
  // Avoid reusing later adaptive/depth bundles for these known affected maps.
  // Separate cache namespace for the diagnostic, never reuse an old Aether donor.
  // Authored glass capture is now selected by the shader scan; cache version handles migration.
  if(mapKey=="bs:43a5d")mix("\x1f" "final-depth-repair-v1");
  if(mapKey=="bs:43a5d")mix("\x1f" "arealit-original-quad-v1");
  if(mapKey=="bs:43a5d")mix("\x1f" "arealit-signed-quad-r106f");
  if(mapKey=="bs:43a5d")mix("\x1f" "tts-authored-mobile-targets-r113f");
  // Converter version globally invalidates the packed-system-value repair.

  // Keep a readable prefix so the cache directory can be eyeballed against the
  // song list when something looks wrong.
  std::string prefix;
  for (char c : folderName) {
    if (prefix.size() >= 48) break;
    bool const safe = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      c == '-' || c == '_';
    prefix.push_back(safe ? c : '_');
  }

  // Replay render mode's single-view conversions live beside the normal ones
  // rather than replacing them, so switching modes does not reconvert.
  char suffix[40];
  bool const replay=ReplayVariantWanted();
  bool const eyes=allowEyeProfile && !replay && GetSeparateEyeForMap(source.parent_path().string());
  std::snprintf(suffix, sizeof(suffix), replay ? "_%016llx_replay.vivify" : eyes ? "_%016llx_eyes.vivify" : "_%016llx.vivify",
                static_cast<unsigned long long>(hash));
  return (PackedCache::Group(ConvertedBundleCacheDir(),source.parent_path())/(prefix+suffix)).string();
}

// Info.dat's assetBundle checksum for one build ("android2021", "windows2021",
// "windows2019"), under either the v2 (_underscored) or v4 spelling. 0 when absent.
uint32_t ReadBundleChecksumFromInfoDat(std::string const& levelPath, std::string const& build) {
  std::string infoPath = JoinPath(levelPath, "Info.dat");
  if (!PackedCache::Exists(infoPath)) infoPath = JoinPath(levelPath, "info.dat");
  if (!PackedCache::Exists(infoPath)) return 0;
  std::ifstream ifs(infoPath);
  if (!ifs.is_open()) return 0;
  std::string str((std::istreambuf_iterator<char>(ifs)), (std::istreambuf_iterator<char>()));
  rapidjson::Document doc;
  doc.Parse(str.c_str());
  if (doc.HasParseError() || !doc.IsObject()) return 0;
  rapidjson::Value const* customData = nullptr;
  if (doc.HasMember("_customData")) customData = &doc["_customData"];
  else if (doc.HasMember("customData")) customData = &doc["customData"];
  if (customData == nullptr || !customData->IsObject()) return 0;
  rapidjson::Value const* assetBundle = nullptr;
  if (customData->HasMember("_assetBundle")) assetBundle = &(*customData)["_assetBundle"];
  else if (customData->HasMember("assetBundle")) assetBundle = &(*customData)["assetBundle"];
  if (assetBundle == nullptr || !assetBundle->IsObject()) return 0;
  for (std::string const key : {"_" + build, build}) {
    auto it = assetBundle->FindMember(key.c_str());
    if (it != assetBundle->MemberEnd() && it->value.IsUint()) return it->value.GetUint();
  }
  return 0;
}

uint32_t ReadAndroidChecksumFromInfoDat(std::string const& levelPath) {
  std::string infoPath = JoinPath(levelPath, "Info.dat");
  if (!PackedCache::Exists(infoPath)) infoPath = JoinPath(levelPath, "info.dat");
  if (!PackedCache::Exists(infoPath)) return 0;
  std::ifstream ifs(infoPath);
  if (!ifs.is_open()) return 0;
  std::string str((std::istreambuf_iterator<char>(ifs)), (std::istreambuf_iterator<char>()));
  rapidjson::Document doc;
  doc.Parse(str.c_str());
  if (doc.HasParseError()) return 0;
  rapidjson::Value const* customData = nullptr;
  if (doc.HasMember("_customData")) customData = &doc["_customData"];
  else if (doc.HasMember("customData")) customData = &doc["customData"];
  if (customData == nullptr || !customData->IsObject()) return 0;
  rapidjson::Value const* assetBundle = nullptr;
  if (customData->HasMember("_assetBundle")) assetBundle = &(*customData)["_assetBundle"];
  else if (customData->HasMember("assetBundle")) assetBundle = &(*customData)["assetBundle"];
  if (assetBundle == nullptr || !assetBundle->IsObject()) return 0;
  if (assetBundle->HasMember("_android2021") && (*assetBundle)["_android2021"].IsUint()) {
    return (*assetBundle)["_android2021"].GetUint();
  }
  if (assetBundle->HasMember("android2021") && (*assetBundle)["android2021"].IsUint()) {
    return (*assetBundle)["android2021"].GetUint();
  }
  return 0;
}

struct MaterialFallbackState {
  std::optional<UnityEngine::Color> color;
  UnityEngine::Texture* mainTexture = nullptr;
  int renderQueue = -1;
};

// True for a colour that would leave the mesh looking blank.
bool IsUninformativeColor(UnityEngine::Color const& color) {
  bool const nearWhite = color.r > 0.97f && color.g > 0.97f && color.b > 0.97f;
  bool const invisible = color.a <= 0.01f;
  return nearWhite || invisible;
}

// Emission is additive: black emission means "no glow", not "this object is
// black". Every Standard-shader material carries `_EmissionColor` at its
// default of (0, 0, 0, 1), and when this list checked emission before
// `_Color` that default counted as the material's real colour -- so any
// converted Standard material came out black whatever its albedo was.
bool IsBlankEmission(UnityEngine::Color const& color) {
  return color.r < 0.02f && color.g < 0.02f && color.b < 0.02f;
}

// Names that are colour-shaped but describe something other than the
// surface: a rim, an outline, a shadow tint, a specular highlight, fog. Taking
// one of those as the albedo tints the whole mesh the colour of its edge.
bool IsSecondaryColorName(std::string const& key) {
  static constexpr std::string_view secondary[] = {
      "shadow"sv, "spec"sv,   "rim"sv,   "outline"sv, "fog"sv,   "reflect"sv,
      "fresnel"sv, "edge"sv,  "ambient"sv, "sss"sv,   "subsurface"sv, "highlight"sv,
  };
  for (auto word : secondary) {
    if (key.find(word) != std::string::npos) return true;
  }
  return false;
}

// Recovers the colour a material was actually tinted with.
//
// This used to return the first property that *existed*, which is almost always
// `_Color` -- a property nearly every shader declares and nearly every material
// leaves at its default of white. So the stand-in faithfully carried white
// across and every converted asset came out flat white, even though the
// material's real colour was sitting in `_BaseColor`, `_EmissionColor` or one of
// the map's own named properties. Material property *values* are stored in the
// SerializedFile and are entirely platform-independent, so that colour survives
// conversion perfectly -- it was only ever being looked up wrong.
//
// Three refinements on top of "first informative colour wins":
//   - the albedo names come first and emission last, and a black emission is
//     never taken (see IsBlankEmission);
//   - when the material has an albedo texture, its primary colour is kept even
//     at white, because then the texture carries the look and white is the
//     correct multiplier -- hunting on for "something more colourful" is how a
//     rim or outline colour ended up painted over a whole textured mesh;
//   - HDR colours are brought back into range keeping their hue (see
//     NormalizeHdrColor), since the Quest has no bloom to spend the overflow on
//     and an unscaled (6, 0.8, 0.3) clamps to near-white.
std::optional<UnityEngine::Color> ReadMaterialFallbackColor(UnityEngine::Material* material,
                                                            bool hasAlbedoTexture = false) {
  if (!IsManagedAlive(material)) return std::nullopt;
  static int const primaryIds[] = {
      UnityEngine::Shader::PropertyToID(u"_BaseColor"),
      UnityEngine::Shader::PropertyToID(u"_Color"),
      UnityEngine::Shader::PropertyToID(u"_MainColor"),
      UnityEngine::Shader::PropertyToID(u"_TintColor"),
      UnityEngine::Shader::PropertyToID(u"_Tint"),
  };
  static int const secondaryIds[] = {
      UnityEngine::Shader::PropertyToID(u"_HorizonCol"),
      UnityEngine::Shader::PropertyToID(u"_SkyCol"),
  };
  static int const emissionIds[] = {
      UnityEngine::Shader::PropertyToID(u"_EmissionColor"),
      UnityEngine::Shader::PropertyToID(u"_Emission"),
  };

  std::optional<UnityEngine::Color> firstFound;
  auto consider = [&firstFound](UnityEngine::Color color) {
    color = NormalizeHdrColor(color);
    if (!firstFound.has_value()) firstFound = color;
    return !IsUninformativeColor(color);
  };

  // With a texture, a primary colour is the answer even at white -- but a
  // shader declaring both `_BaseColor` and `_Color` usually sets only one of
  // them, so a non-white primary still beats a white one.
  std::optional<UnityEngine::Color> texturedPrimary;
  for (int id : primaryIds) {
    if (!material->HasProperty(id)) continue;
    auto color = NormalizeHdrColor(material->GetColor(id));
    if (consider(color)) return color;
    if (hasAlbedoTexture && color.a > 0.01f && !texturedPrimary.has_value()) texturedPrimary = color;
  }
  if (texturedPrimary.has_value()) return texturedPrimary;
  for (int id : secondaryIds) {
    if (!material->HasProperty(id)) continue;
    auto color = material->GetColor(id);
    if (consider(color)) return NormalizeHdrColor(color);
  }

  // Then anything colour-shaped the material declares itself. Colours live in
  // the Vector bucket -- MaterialPropertyType has no separate Color member.
  auto names = material->GetPropertyNames(UnityEngine::MaterialPropertyType::Vector);
  if (names) {
    for (auto name : names) {
      if (!name) continue;
      std::string key = NormalizeAssetKey(ToStdString(name));
      if (key.find("color") == std::string::npos && key.find("colour") == std::string::npos &&
          key.find("col") == std::string::npos && key.find("tint") == std::string::npos) {
        continue;
      }
      if (IsSecondaryColorName(key) || key.find("emis") != std::string::npos) continue;
      auto color = material->GetColor(name);
      if (consider(color)) return NormalizeHdrColor(color);
    }
  }

  // Emission last, and only when it is actually glowing. For an emissive-only
  // material -- common in Vivify maps, whose look is all glow -- this is the
  // colour that matters.
  for (int id : emissionIds) {
    if (!material->HasProperty(id)) continue;
    auto color = material->GetColor(id);
    if (IsBlankEmission(color)) continue;
    color.a = 1.0f;
    if (consider(color)) return NormalizeHdrColor(color);
  }
  return firstFound;
}

// Recovers a texture to hand to the stand-in shader.
//
// Material.mainTexture only ever resolves `_MainTex`. Custom shaders routinely
// name their albedo something else (`_BaseMap`, `_Albedo`, `_Tex`), so any
// material not using the conventional name came through untextured.
//
// A texture this GPU cannot sample is not worth carrying. The decode pass runs
// before shader repair and swaps every texture it can rescue for an RGBA32
// copy, so anything still in a block-compressed format by now has no pixels
// available (see ResolveUsableTexture). Handed to a stand-in it samples as flat
// white, and -- worse -- its presence tells ReadMaterialFallbackColor that the
// texture carries the look, so a white `_Color` would be kept as-is. Treating it
// as absent lets the colour search find the material's real tint instead.
bool IsSampleableTexture(UnityEngine::Texture* texture) {
  if (!IsManagedAlive(texture)) return false;
  auto* texture2d = il2cpp_utils::try_cast<UnityEngine::Texture2D>(texture).value_or(nullptr);
  if (!IsManagedAlive(texture2d)) return true;
  return UnityEngine::SystemInfo::SupportsTextureFormat(texture2d->get_format());
}

UnityEngine::Texture* ReadMaterialFallbackTexture(UnityEngine::Material* material) {
  if (!IsManagedAlive(material)) return nullptr;
  if (auto* mainTexture = material->get_mainTexture().unsafePtr(); IsSampleableTexture(mainTexture)) {
    return mainTexture;
  }
  auto names = material->GetPropertyNames(UnityEngine::MaterialPropertyType::Texture);
  if (!names) return nullptr;
  for (auto name : names) {
    if (!name) continue;
    std::string key = NormalizeAssetKey(ToStdString(name));
    // Skip the maps that would look wrong as an albedo.
    if (key.find("bump") != std::string::npos || key.find("normal") != std::string::npos ||
        key.find("mask") != std::string::npos || key.find("metallic") != std::string::npos ||
        key.find("occlusion") != std::string::npos || key.find("smoothness") != std::string::npos ||
        key.find("height") != std::string::npos || key.find("detail") != std::string::npos) {
      continue;
    }
    if (auto* texture = material->GetTexture(name).unsafePtr(); IsSampleableTexture(texture)) {
      return texture;
    }
  }
  return nullptr;
}

MaterialFallbackState CaptureMaterialFallbackState(UnityEngine::Material* material) {
  MaterialFallbackState state;
  if (!IsManagedAlive(material)) return state;
  state.mainTexture = ReadMaterialFallbackTexture(material);
  state.color = ReadMaterialFallbackColor(material, IsManagedAlive(state.mainTexture));
  state.renderQueue = material->get_renderQueue();
  return state;
}

void RestoreMaterialFallbackState(UnityEngine::Material* material, MaterialFallbackState const& state) {
  if (!IsManagedAlive(material)) return;
  if (state.color.has_value()) {
    static int const fallbackColorIds[] = {
        UnityEngine::Shader::PropertyToID(u"_Color"),
        UnityEngine::Shader::PropertyToID(u"_BaseColor"),
        UnityEngine::Shader::PropertyToID(u"_TintColor"),
   };
    for (int id : fallbackColorIds) {
      if (material->HasProperty(id)) {
        material->SetColor(id, state.color.value());
      }
    }
  }
  if (IsManagedAlive(state.mainTexture)) {
    // set_mainTexture only writes _MainTex; a stand-in using URP-style naming
    // wants _BaseMap instead, so write whichever the shader actually declares.
    static int const textureIds[] = {
        UnityEngine::Shader::PropertyToID(u"_MainTex"),
        UnityEngine::Shader::PropertyToID(u"_BaseMap"),
    };
    for (int id : textureIds) {
      if (material->HasProperty(id)) {
        material->SetTexture(id, state.mainTexture);
      }
    }
  }
  if (state.renderQueue >= 0) {
    material->set_renderQueue(state.renderQueue);
  }
}
}

// Full donor converter supports optional immutable-feature specialization, but enabling it
// without the donor's full chart/material validator is unsafe. Do not authorize it here.
bool MapAllowsImmutableMaterialFeatures(std::string const&) { return false; }
bool Runtime::UsingPcConversion() const {
  return !_preloadedBundlePath.empty() &&
      _preloadedBundlePath.rfind(ConvertedBundleCacheDir(), 0) == 0;
}
void Runtime::HandleLevelSelected(SongCore::API::LevelSelect::LevelWasSelectedEventArgs const& event) {
  if(!MapSettings::PreserveClosingPrompt(event.levelID))MapSettings::CancelPrompt();
  FinishRsihPreparation();FinishPersonalPreparationGate();
  // Getting back to level selection means whatever was loading last is done.
  DisarmLoadGuard();
  bool const interruptedPlay=static_cast<bool>(_queuedPlayResume);
  CancelQueuedPlay();
  _selectedLevelId.clear();
  _warmupQueue.clear(); _warmupIndex=0;
  SongCore::API::PlayButton::EnablePlayButton("Vivify");
  SongCore::API::PlayButton::EnablePlayButton("VivifyRenderer");

  std::string incomingLevelPath;
  if (event.isCustom && event.customBeatmapLevel != nullptr) {
    incomingLevelPath = std::string(event.customBeatmapLevel->customLevelPath);
  }
  if (incomingLevelPath != _selectedLevelPath || _playPreparationStarted) { FinishCameraCompanionGate(); SeparateEye::Reset(true); _companionPcBundlePath.clear(); }
  _playPreparationStarted=false;
  if (!incomingLevelPath.empty() && (incomingLevelPath != _selectedLevelPath || interruptedPlay)) {
    if (_mainBundle != nullptr && UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
      _mainBundle->Unload(true);
    LoweredGeometry::ReleaseGrassMeshes();
      _mainBundle = nullptr;
    }
    _preloadedBundlePath.clear();
    ClearBlitCompanion();
  }
  if (incomingLevelPath != _selectedLevelPath) ClearHdrTextureRecovery(true);
  ResetRuntime(ResetMode::LateSceneTransition);
  if(!_isResetting && _lifecycle.RenderDepth()==0) {
    for(auto& material:_r104RetiredGroundMaterials)if(material && IsAlive(material.ptr()))UnityEngine::Object::Destroy(material.ptr());
    _r104RetiredGroundMaterials.clear();
  }
  // A borrowed kit must never leak into an ordinary song when selection changes.
  if(Models::IsRsihRequest(_personalRequested)){ReleasePersonalModels();_personalRequested={};_personalPrepared.clear();}

  if(incomingLevelPath!=_selectedLevelPath)ClearHoldMyHandGraft();
  _activeSabers.clear();
  _selectedLevelPath.clear();
  _selectedBundlePath.clear();
  _selectedMapHasVivifyRequirement = false;
  _selectedMapHasNoodleRequirement=false;_stockNoodleMirrorSession=false;
  CancelPendingDownload();
  if (!event.isCustom || event.customBeatmapLevel == nullptr) {
    (void)0;
    SongCore::API::PlayButton::EnablePlayButton("Vivify");
    return;
  }
  _selectedLevelPath = std::string(event.customBeatmapLevel->customLevelPath);
  _selectedLevelId=event.levelID;
  (void)0;
  // Always logged and flushed (0.15.0): returning from a level re-selects it,
  // and a crash on the way back to the menu should show how far that got.
  (void)0;
  (void)0;
  if (event.customLevelDetails) {
    auto const& requirements = event.customLevelDetails->difficultyDetails.requirements;
    _selectedMapHasNoodleRequirement=std::any_of(requirements.begin(),requirements.end(),[](std::string const& requirement){return requirement=="Noodle Extensions";});
    _selectedMapHasVivifyRequirement = std::any_of(requirements.begin(), requirements.end(), [](std::string const& requirement) {
      return requirement == kCapability;
    });
  }
  (void)0;
  auto nextModels=EffectivePersonalModelSelections();
  if(!kLiteBuild && std::any_of(nextModels.begin(),nextModels.end(),[](auto const& x){return !x.empty();}) &&
      (nextModels!=_personalRequested||_personalReloadAfterScene||!_personalLoadAttempted))BeginPersonalPreparationGate();
  if (!_selectedMapHasVivifyRequirement) {
    MetaCore::Game::SetScoreSubmission("Vivify", true);
    SongCore::API::PlayButton::EnablePlayButton("Vivify");
    return;
  }

  // Vivify changes how a map looks, not how it plays: no note timing, no
  // scoring, nothing a leaderboard measures. Disabling submission for every
  // Vivify map -- which is what this did unconditionally -- also stopped
  // BeatLeader and ScoreSaber recording a replay, which is why Vivify maps had
  // no replays to watch or render. Submission is on by default now, with a
  // setting for anyone who wants the old behaviour.
  // No archive scan, conversion, download or Unity bundle preload on selection.
}

bool Runtime::QueueSelectedPlay(std::string const& levelId, std::function<bool()> valid, std::function<void()> resume) {
  if (levelId!=_selectedLevelId || _selectedLevelPath.empty()) return false;
  if (_queuedPlayResume) return true;
  _queuedPlayValid=std::move(valid); _queuedPlayResume=std::move(resume);
  _queuedPlayDeadline=std::chrono::steady_clock::now()+std::chrono::minutes(5);
  _queuedPlayFailureDeadline={};_queuedPlayRecoveryDeadline={};_queuedPlayPreloadRetried=false;
  MapSettings::BeginPreparation();
  SongCore::API::PlayButton::DisablePlayButton("VivifyLaunch", "Preparing map assets...");
  return true;
}

void Runtime::CancelQueuedPlay() {
  if (!_queuedPlayResume) return;
  _queuedPlayResume={}; _queuedPlayValid={};
  _queuedPlayFailureDeadline={};_queuedPlayRecoveryDeadline={};_queuedPlayPreloadRetried=false;
  _launchConversionProgress.reset();
  MapSettings::EndPreparation();
  _mainPreloadWanted.clear();++_mainPreloadEpoch;
  _playPreparationStarted=false;
  _warmupQueue.clear();_warmupIndex=0;
  DisarmLoadGuard();
  CancelPendingDownload();
  FinishRsihPreparation();FinishPersonalPreparationGate();FinishCameraCompanionGate();
  SongCore::API::PlayButton::EnablePlayButton("Vivify");
  SongCore::API::PlayButton::EnablePlayButton("VivifyRenderer");
  SongCore::API::PlayButton::EnablePlayButton("VivifyLaunch");
}

void Runtime::PollQueuedPlay() {
  if (!_queuedPlayResume) return;
  if (std::chrono::steady_clock::now()>=_queuedPlayDeadline || !_queuedPlayValid) {
    CancelQueuedPlay(); return;
  }
  try { if (!_queuedPlayValid()) { CancelQueuedPlay(); return; } }
  catch (...) { CancelQueuedPlay(); return; }
  if(!_selectedMapHasVivifyRequirement){
    // Settings-only launch (NE/Chroma/other custom maps). No Vivify bundle scan.
    if(!MapSettings::PreparationReady())return;
    for(auto const& gate:SongCore::API::PlayButton::GetPlayButtonDisablingModInfos()){
      if(gate.modID=="VivifyLaunch")continue;
      MapSettings::PreparationStatus(0,gate.reason.empty()?"Waiting for map requirements...":gate.reason);return;
    }
    if(!MapSettings::PreparationComplete())return;
    auto resume=std::move(_queuedPlayResume);_queuedPlayResume={};_queuedPlayValid={};
    SongCore::API::PlayButton::EnablePlayButton("VivifyLaunch");
    try{resume();}catch(...){MapSettings::EndPreparation();throw;}
    return;
  }
  if (!_playPreparationStarted) {
    if(!MapSettings::PreparationReady())return;
    MapSettings::PreparationStatus(0,"Checking bundle compatibility and cache...");
    _playPreparationStarted=true;
    try {
      DetectMultiviewKeyword();
      if(!kLiteBuild&&Models::RsihTransmissionTarget(_selectedLevelPath)){
        _rsihPlayBlocked=true;_rsihPreparationDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(45);
        SongCore::API::PlayButton::DisablePlayButton("VivifyRSIH", "Preparing shared RSIH saber...");
      }
      SelectBundleForLevel();
    } catch (...) {
      _playPreparationStarted=false; CancelQueuedPlay();
      return;
    }
    return; // Give the existing asynchronous services a tick before considering launch.
  }
  // Report actual pipeline state, not a timer. The percentages are stage
  // completion, not an estimate of remaining wall-clock time. Unknown-length
  // conversions stay at the prior milestone until the bundle is ready.
  std::string gateReason;bool blocked=false,failed=false;
  for(auto const& gate:SongCore::API::PlayButton::GetPlayButtonDisablingModInfos()){
    if(gate.modID=="VivifyLaunch")continue;
    blocked=true;if(gateReason.empty()&&!gate.reason.empty())gateReason=gate.reason;
    if(gate.modID.starts_with("Vivify") && (gate.reason.starts_with("Convert failed:") ||
      gate.reason.starts_with("No Vivify assets found") || gate.reason.starts_with("PC asset download failed") ||
      gate.reason.starts_with("Failed to download assets") || gate.reason.starts_with("Asset download timed out") ||
      gate.reason.starts_with("Asset bundle damaged") || gate.reason.starts_with("Map effects could not be prepared") ||
      gate.reason.starts_with("PC bundle found; enable"))){failed=true;gateReason=gate.reason;break;}
  }
  if(failed){
    MapSettings::PreparationStatus(0,gateReason);
    auto now=std::chrono::steady_clock::now();
    if(_queuedPlayFailureDeadline==std::chrono::steady_clock::time_point{})_queuedPlayFailureDeadline=now+std::chrono::seconds(3);
    if(now>=_queuedPlayFailureDeadline)CancelQueuedPlay();
    return;
  }
  _queuedPlayFailureDeadline={};
  auto show=[&](int percent,std::string status){MapSettings::PreparationStatus(percent,status);};
  if(_selectedBundlePath.empty()){
    if(_launchConversionProgress && !_bundleConversionSource.empty()){
      size_t node,nodes,done,total;
      {std::lock_guard lock(_launchConversionProgress->mutex);node=_launchConversionProgress->node;nodes=_launchConversionProgress->nodes;done=_launchConversionProgress->done;total=_launchConversionProgress->total;}
      if(nodes && node>=nodes){show(24,"Writing converted bundle...");return;}
      if(nodes && total){
        int pct=std::min(24,static_cast<int>(25.0*(static_cast<double>(node)+static_cast<double>(done)/total)/nodes));
        show(pct,"Translating shaders "+std::to_string(done)+" / "+std::to_string(total));return;
      }
    }
    if(!gateReason.empty())show(0,gateReason);
    else if(!_bundleConversionSource.empty())show(0,"Translating PC shaders...");
    else show(0,"Checking compatibility and cached assets...");
    return;
  }
  if(_mainPreloadCreate){show(25+static_cast<int>(15*std::clamp(_mainPreloadCreate->get_progress(),0.f,1.f)),"Opening asset bundle...");return;}
  if(_mainPreloadAssets){show(40+static_cast<int>(25*std::clamp(_mainPreloadAssets->get_progress(),0.f,1.f)),"Loading assets...");return;}
  if(!_mainPreloadNames.empty()){
    show(65+static_cast<int>(15*_mainPreloadIndex/_mainPreloadNames.size()),"Indexing assets "+std::to_string(_mainPreloadIndex)+" / "+std::to_string(_mainPreloadNames.size()));return;
  }
  if (!IsAlive(_mainBundle) || !_bundleAssetCacheReady || _preloadedBundlePath!=_selectedBundlePath){
    // A cached native bundle can survive selection/reset with its asset index
    // cleared. Never wait for work that was not actually queued. Do not steal
    // an active download, conversion, native repair or asynchronous preload.
    if(_mainPreloadWanted.empty() && _pendingDownloadLevelPath.empty() && _bundleConversionSource.empty() && !blocked){
      if(!_queuedPlayPreloadRetried){
        _queuedPlayPreloadRetried=true;
        show(25,"Recovering bundle asset preparation...");
        try{PreloadBundle(_selectedBundlePath);}catch(...){}
        return;
      }
      if(_queuedPlayRecoveryDeadline==std::chrono::steady_clock::time_point{})
        _queuedPlayRecoveryDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
      show(25,"Bundle preparation failed; returning to song selection...");
      if(std::chrono::steady_clock::now()>=_queuedPlayRecoveryDeadline)CancelQueuedPlay();
      return;
    }
    show(25,gateReason.empty()?"Applying compatibility repairs and loading assets...":gateReason);return;
  }
  if(!_warmupQueue.empty()){
    show(80+static_cast<int>(15*_warmupIndex/_warmupQueue.size()),"Preparing shaders "+std::to_string(_warmupIndex)+" / "+std::to_string(_warmupQueue.size()));return;
  }
  if(blocked){show(95,gateReason.empty()?"Waiting for map effects and compatibility...":gateReason);return;}
  if(!MapSettings::PreparationComplete())return;
  auto resume=std::move(_queuedPlayResume); _queuedPlayResume={}; _queuedPlayValid={};
  SongCore::API::PlayButton::EnablePlayButton("VivifyLaunch");
  try{resume();}catch(...){MapSettings::EndPreparation();throw;}
}

// Everything after the level and its Vivify requirement are known: which
// bundle to play, from member state alone, so ReselectCurrentLevel can run it
// again after the map's Windows-bundle choice changes (0.14.29).
void Runtime::SelectBundleForLevel() {
  MetaCore::Game::SetScoreSubmission("Vivify", false);
  (void)0;
  // The settings that decide whether a map renders at all, recorded once per
  // level. Chasing "geometry stopped being repaired halfway through a session"
  // took a guess at which toggle had moved, because nothing in the log said
  // what any of them were set to at the time.
  (void)0;

  std::string const androidBundlePath = JoinPath(_selectedLevelPath, std::string(kBundleFile));
  bool const androidExists = PackedCache::Exists(androidBundlePath);
  // "Use Windows Bundle For This Map" (0.14.29): the map's PC build is
  // converted and played even though it ships a Quest one -- for a Quest build
  // that draws less than its PC build does on this headset.
  bool const preferWindows = GetWindowsBundleForMap(_selectedLevelPath) && GetConvertPcBundlesOnDevice();
  if (preferWindows || !androidExists) ClearHdrTextureRecovery(true);

  (void)0;
  if (androidExists && !preferWindows) {
    (void)0;
    BeginAndroidBundleLoad(_selectedLevelPath, androidBundlePath);
    return;
  }

  // No Android bundle in the song folder. Work out what else is available
  // before deciding, and log the whole picture unconditionally -- when a map
  // will not start, this one line says exactly which branch was taken and why.
  std::string const pcBundleFallback = ResolvePcBundlePath(_selectedLevelPath);
  uint32_t const androidChecksum = ReadAndroidChecksumFromInfoDat(_selectedLevelPath);
  std::string const cachedConversion =
      pcBundleFallback.empty() ? std::string() : ConvertedBundlePath(pcBundleFallback);
  RecordInterruptedLoad(cachedConversion);
  bool const haveCachedConversion =
      !cachedConversion.empty() && CachedConversionIsCurrent(cachedConversion);

  (void)0;

  // An already-converted bundle is on disk and ready, so use it now instead of
  // going to the network.
  //
  // Checking the download first was wrong: a map that ships a PC bundle
  // usually has no Android build in the bundle repo to download -- that is why
  // it only ships a PC bundle -- so the request fails, or worse hangs, and the
  // play button sits on "Downloading assets..." while a perfectly good
  // converted bundle is sitting in the cache unused. That is what made
  // already-converted levels stay unplayable.
  if (haveCachedConversion) {
    _selectedBundlePath = cachedConversion;
    SongCore::API::PlayButton::EnablePlayButton("Vivify");
    PreloadBundle(cachedConversion);
    PrepareBlitCompanion(_selectedLevelPath, pcBundleFallback);
    PrepareReplayVariantInBackground(pcBundleFallback);
    return;
  }

  if (preferWindows) {
    if (!pcBundleFallback.empty()) {
      ConvertPcBundleAsync(_selectedLevelPath, pcBundleFallback);
      return;
    }
    if (TryDownloadPcBundle(_selectedLevelPath)) return;
    (void)0;
    if (androidExists) {
      BeginAndroidBundleLoad(_selectedLevelPath, androidBundlePath);
      return;
    }
  }
  // Convert a local Windows bundle before attempting a CDN lookup.
  if (!pcBundleFallback.empty() && GetConvertPcBundlesOnDevice()) {
    ConvertPcBundleAsync(_selectedLevelPath, pcBundleFallback);
    return;
  }
  if (androidChecksum != 0) {
    BeginBundleDownload(androidChecksum, _selectedLevelPath, pcBundleFallback);
    return;
  }
  if (!pcBundleFallback.empty()) {
    ConvertPcBundleAsync(_selectedLevelPath, pcBundleFallback);
    return;
  }
  if (TryDownloadPcBundle(_selectedLevelPath)) return;
  (void)0;
  SongCore::API::PlayButton::DisablePlayButton("Vivify", "No Vivify assets found for this map.");
}

void Runtime::ReselectCurrentLevel() {
  if (_selectedLevelPath.empty() || !_selectedMapHasVivifyRequirement || _currentBeatmapData != nullptr) return;
  if (LegacyMaps::Key(_selectedLevelPath)=="bs:43999") {
    // Retire handles from the old replay ABI before unloading the bundle.
    SeparateEye::Reset(true);
    ClearBlitCompanion();
    _warmupQueue.clear(); _warmupIndex=0;
    _assets.clear(); _assetsByName.clear(); _ambiguousAssetAliases.clear();
    _supportedShadersByName.clear(); _bundleAssetCacheReady=false;
    _repairedMaterials.clear(); _genericFallbackMaterials.clear();
    LoweredGeometry::ClearShaderNames();
  }
  if (_mainBundle != nullptr && UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
    _mainBundle->Unload(true);
    LoweredGeometry::ReleaseGrassMeshes();
    _mainBundle = nullptr;
  }
  _preloadedBundlePath.clear();
  _selectedBundlePath.clear();
  ClearBlitCompanion();
  CancelPendingDownload();
  CancelQueuedPlay();
  _playPreparationStarted=false;
  SongCore::API::PlayButton::EnablePlayButton("Vivify");
  (void)0;
}

// A Vivify map with no Quest assets at all: download its PC bundle by the
// windows checksum in Info.dat (from the same repository the Quest bundles
// come from) into the song folder, then convert it as usual. Next time the
// song folder has it, and the conversion is cached. False when Info.dat names
// no PC bundle.
bool Runtime::TryDownloadPcBundle(std::string const& levelPath) {
  if (!GetConvertPcBundlesOnDevice()) return false;
  uint32_t checksum = ReadBundleChecksumFromInfoDat(levelPath, "windows2021");
  std::string destName = "bundleWindows2021.vivify";
  if (checksum == 0) {
    checksum = ReadBundleChecksumFromInfoDat(levelPath, "windows2019");
    destName = "bundleWindows2019.vivify";
  }
  if (checksum == 0) return false;
  std::string const dest = JoinPath(levelPath, destName);
  (void)0;
  SongCore::API::PlayButton::DisablePlayButton("Vivify", "Downloading PC assets...");
  DownloadBundleTo(checksum, dest, [this, levelPath, dest](bool ok) {
    if (levelPath != _selectedLevelPath) return;
    if (!ok) {
      SongCore::API::PlayButton::DisablePlayButton("Vivify", "PC asset download failed.");
      return;
    }
    ConvertPcBundleAsync(levelPath, dest);
  });
  return true;
}

void Runtime::CancelPendingDownload() {
  _downloadGeneration++;
  _downloadDeadline = -1.0f;
  _pendingDownloadLevelPath.clear();
  _pendingDownloadPcFallback.clear();
  _pendingNativeRepairOriginal.clear();
}

// WebUtils does not promise a callback on every failure mode (a dropped
// connection or a stalled request can simply never resolve), and a level whose
// play button is waiting on one would stay unplayable for the rest of the
// session. Time it out and take the conversion path instead.
void Runtime::CheckDownloadTimeout() {
  if (_downloadDeadline < 0.0f) return;
  if (UnityEngine::Time::get_realtimeSinceStartup() < _downloadDeadline) return;

  std::string const levelPath = _pendingDownloadLevelPath;
  std::string const pcBundleFallback = _pendingDownloadPcFallback;
  std::string const nativeOriginal = _pendingNativeRepairOriginal;
  CancelPendingDownload();
  (void)0;
  if (levelPath != _selectedLevelPath) return;
  if (!nativeOriginal.empty()) { BeginAndroidBundleLoad(levelPath, nativeOriginal, false); return; }
  if (!pcBundleFallback.empty()) {
    ConvertPcBundleAsync(levelPath, pcBundleFallback);
    return;
  }
  if (TryDownloadPcBundle(levelPath)) return;
  SongCore::API::PlayButton::DisablePlayButton("Vivify", "Asset download timed out.");
}

void Runtime::BeginBundleDownload(uint32_t checksum, std::string const& levelPath,
                                  std::string const& pcBundleFallback) {
  SongCore::API::PlayButton::DisablePlayButton("Vivify", "Downloading assets...");
  CancelPendingDownload();
  int const generation = _downloadGeneration;
  _downloadDeadline = UnityEngine::Time::get_realtimeSinceStartup() + kAssetDownloadTimeoutSeconds;
  _pendingDownloadLevelPath = levelPath;
  _pendingDownloadPcFallback = pcBundleFallback;

  DownloadBundle(checksum, levelPath, [this, generation, levelPath, pcBundleFallback](bool success) {
    // A newer selection (or the timeout) already moved on from this download.
    if (generation != _downloadGeneration) return;
    CancelPendingDownload();
    if (levelPath != _selectedLevelPath) return;
    if (success) {
      std::string downloaded = ResolveBundlePath(levelPath);
      if (!downloaded.empty()) {
        BeginAndroidBundleLoad(levelPath, downloaded);
        return;
      }
      SongCore::API::PlayButton::EnablePlayButton("Vivify");
      return;
    }
    // The download is the preferred path, but a map that ships a PC bundle is
    // still recoverable without it.
    if (!pcBundleFallback.empty()) {
      (void)0;
      ConvertPcBundleAsync(levelPath, pcBundleFallback);
      return;
    }
    if (TryDownloadPcBundle(levelPath)) return;
    SongCore::API::PlayButton::DisablePlayButton("Vivify", "Failed to download assets.");
  });
}

// Converts a PC-built AssetBundle into an Android-loadable one on the device.
//
// This replaces the old "Allow Unsafe Windows Bundle Fallback" toggle, which
// handed the Windows bundle straight to UnityEngine.AssetBundle.LoadFromFile.
// Unity does not reject that outright -- it returns a bundle object whose
// GetAllAssetNames() is empty, which is exactly the reported "the experimental
// Windows bundle doesn't have any assets" behaviour. Retargeting the archive
// first is what actually makes Unity enumerate and load its contents.
void Runtime::ConvertPcBundleAsync(std::string const& levelPath, std::string const& sourceBundlePath) {
  if (!GetConvertPcBundlesOnDevice()) {
    (void)0;
    SongCore::API::PlayButton::DisablePlayButton("Vivify",
                                                 "PC bundle found; enable Convert PC Bundles On Device in settings.");
    return;
  }

  std::string const destPath = ConvertedBundlePath(sourceBundlePath);
  if (_bundleConversionSource == destPath) {
    // Already running for this bundle; its completion handler will re-enable
    // the play button.
    SongCore::API::PlayButton::DisablePlayButton("Vivify", "Converting PC assets...");
    return;
  }

  RecordInterruptedLoad(destPath);
  if (CachedConversionIsCurrent(destPath)) {
    (void)0;
    _selectedBundlePath = destPath;
    SongCore::API::PlayButton::EnablePlayButton("Vivify");
    PreloadBundle(destPath);
    PrepareBlitCompanion(levelPath, sourceBundlePath);
    PrepareReplayVariantInBackground(sourceBundlePath);
    return;
  }

  SongCore::API::PlayButton::DisablePlayButton("Vivify", "Converting PC assets...");
  (void)0;
  _bundleConversionSource = destPath;
  auto launchProgress=std::make_shared<LaunchConversionProgress>();
  _launchConversionProgress=launchProgress;

  // Conversion decompresses the whole archive, so it must not run on the main
  // thread. Results are handed back the same way the download path does it.
  std::thread([this, levelPath, sourceBundlePath, destPath,launchProgress]() {
    BundleConversionOutcome const result = RunBundleConversion(sourceBundlePath, destPath,[launchProgress](size_t node,size_t nodes,size_t done,size_t total){
      std::lock_guard lock(launchProgress->mutex);launchProgress->node=node;launchProgress->nodes=nodes;launchProgress->done=done;launchProgress->total=total;
    });
    // A bundle that was already Android-targeted needs no rewrite; load it as-is.
    std::string loadPath = result.status == BundleConvert::Status::AlreadyAndroid ? sourceBundlePath : destPath;
    bool const usable = result.status == BundleConvert::Status::Success ||
                        result.status == BundleConvert::Status::AlreadyAndroid;
    std::string const statusText{BundleConvert::StatusText(result.status)};

    BSML::MainThreadScheduler::Schedule([this, levelPath, sourceBundlePath, destPath, loadPath, usable, statusText,launchProgress]() {
      if(_launchConversionProgress==launchProgress)_launchConversionProgress.reset();
      // Only clear the in-flight marker if a newer conversion has not claimed it.
      if (_bundleConversionSource == destPath) _bundleConversionSource.clear();
      if (usable) {
        (void)0;
      } else {
        (void)0;
      }
      if (!_playPreparationStarted || levelPath != _selectedLevelPath || destPath != ConvertedBundlePath(sourceBundlePath)) return;
      if (!usable) {
        SongCore::API::PlayButton::DisablePlayButton("Vivify", "Convert failed: " + statusText);
        return;
      }
      _selectedBundlePath = loadPath;
      SongCore::API::PlayButton::EnablePlayButton("Vivify");
      PreloadBundle(loadPath);
      if (loadPath != sourceBundlePath) {
        PrepareBlitCompanion(levelPath, sourceBundlePath);
        PrepareReplayVariantInBackground(sourceBundlePath);
      }
    });
  }).detach();
}

// ---------------------------------------------------------------------------
// Blit companion
//
// A converted map's shaders hold multiview programs, which is what the eye
// cameras need, and they cannot hold a single-view program beside them that
// the headset would pick (the stereo keyword split never worked there; see
// kBundleConversionVersion 13). But a blit into a single texture -- a screen
// texture, a temporary -- is single-view, and a multiview program draws
// nothing into it: those effects went missing.
//
// So a map that uses blits also gets a second, single-view conversion of its
// PC bundle, with its internal files renamed so it loads beside the main one.
// Its shaders, by name, are what BlitMaterialFor (VivifyPostProcessing.cpp)
// swaps in for blits into single textures.
// ---------------------------------------------------------------------------

namespace {

bool IsThroughScreenCameraCompanion(std::string const& levelPath) {
  return LegacyMaps::Key(levelPath)=="bs:43a5d";
}
std::string BlitCompanionPath(std::string const& pcBundlePath, bool isolated=false) {
  std::string path = ConvertedBundlePath(pcBundlePath, false);
  size_t const dot = path.rfind(".vivify");
  if (dot != std::string::npos) path.insert(dot, isolated ? "_blit_camera_v2" : "_blit");
  return path;
}
std::string CompanionShaderKey(UnityEngine::Shader* shader) {
  auto name=ShaderNameForLog(shader);
  constexpr std::string_view prefix="__VivifyMono__/";
  if(name.starts_with(prefix))name.erase(0,prefix.size());
  return name;
}

// Whether any difficulty of the level has a Blit event (or a legacy alias).
// A plain text search: false positives only cost a conversion.
bool LevelUsesEvents(std::string const& levelPath, std::initializer_list<char const*> types) {
  std::error_code ec;
  for (auto const& entry : std::filesystem::directory_iterator(levelPath, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    std::string lowered = entry.path().filename().string();
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lowered.size() < 4 || lowered.substr(lowered.size() - 4) != ".dat" || lowered == "info.dat") continue;
    std::ifstream in(entry.path(), std::ios::binary);
    std::string const text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (char const* type : types) {
      if (text.find(type) != std::string::npos) return true;
    }
  }
  return false;
}

bool LevelUsesBlits(std::string const& levelPath) {
  std::error_code ec;
  for (auto const& entry : std::filesystem::directory_iterator(levelPath, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    std::string const name = entry.path().filename().string();
    if (name.size() < 4 || name.substr(name.size() - 4) != ".dat") continue;
    std::string lowered = name;
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lowered == "info.dat") continue;
    std::ifstream in(entry.path(), std::ios::binary);
    std::string const text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (char const* type : {"\"Blit\"", "\"PostProcess\"", "\"PostProcessing\"", "\"ScreenEffect\""}) {
      if (text.find(type) != std::string::npos) return true;
    }
  }
  return false;
}

}  // namespace

// Left beside a converted map once its prefabs turned out to bring cameras that
// render into textures (0.15.3): from then on the map's single-view companion
// is prepared at selection, prefabs included, for those cameras.
std::string TextureCameraMarkerPath(std::string const& pcBundlePath) {
  return ConvertedBundlePath(pcBundlePath, false) + ".cameras";
}

void Runtime::PrepareBlitCompanion(std::string const& levelPath, std::string const& pcBundlePath) {
  _companionPcBundlePath = pcBundlePath;
  (void)0;
  BundleConvert::ShaderScan sceneScan;
  if (!pcBundlePath.empty() && !ReplayVariantWanted()) {
    sceneScan=BundleConvert::ScanShaders(pcBundlePath);
    // Keep the already-selected main conversion's eye profile unchanged here.
    // Native geometry donors have their own automatic authorization in BeginAndroidBundleLoad.
    SeparateEye::Prepare(levelPath, pcBundlePath, ConvertedBundlePath(pcBundlePath));
  }
  // Blits: opt-in (0.14.11) until seen working on a headset. Texture cameras:
  // on by default (0.15.3), for maps known to have them. Replay render mode's
  // main conversion is single-view already.
  std::error_code ec;
  bool const forBlits = GetBlitScreenTextureFix();
  bool const forCameras = GetSingleViewMapCameras() && !pcBundlePath.empty() &&
      (PackedCache::Exists(TextureCameraMarkerPath(pcBundlePath), ec) ||
       LevelUsesEvents(levelPath, {"\"CreateScreenTexture\"", "\"DeclareRenderTexture\"", "\"CreateCamera\"", "\"DeclareCullingTexture\""}) ||
       sceneScan.hasAuthoredCameraOrProbe);
  if ((!forBlits && !forCameras) || ReplayVariantWanted() || !GetTranslateShadersOnConversion() ||
      pcBundlePath.empty()) {
    return;
  }
  if (_blitCompanionLevel == levelPath && !_singleViewShaders.empty()) return;
  bool const isolated = forCameras && (IsThroughScreenCameraCompanion(levelPath) ||
      (sceneScan.sceneStageInfoComplete && CompatibilityR132::AreaLighting(sceneScan.shaderNames)));
  std::string const companion = BlitCompanionPath(pcBundlePath,isolated);
  if(isolated){
    if(_cameraCompanionGateLevel!=levelPath){
      FinishCameraCompanionGate();_cameraCompanionGateLevel=levelPath;
      _cameraCompanionDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(45);
      SongCore::API::PlayButton::DisablePlayButton("VivifyCameraCompanion","Preparing map lighting cameras...");
    }
    if((_blitCompanionLoadingLevel==levelPath&&(_blitCompanionCreate||_blitCompanionAssets||_blitCompanionPrefabs))||
       !_cameraCompanionConversions.insert(companion).second)return;
  }
  std::thread([this, levelPath, pcBundlePath, companion, forBlits, forCameras, isolated]() {
    if (!forCameras && !(forBlits && LevelUsesBlits(levelPath))) return;
    if (!CachedConversionIsCurrent(companion)) {
      BundleConvert::ShaderConversionOptions options;
      options.singleViewOnly = true;
      options.renameArchiveFiles = true;
      options.namespaceSingleViewShaders = isolated;
      options.skipQuestUnusedVariants = !kLiteBuild;  // same materials as the main conversion
      auto const result = BundleConvert::ConvertShadersToGles(pcBundlePath, companion, options);
      if (result.status != BundleConvert::Status::Success) {
        (void)0;
        if(isolated)BSML::MainThreadScheduler::Schedule([this,levelPath,companion](){
          _cameraCompanionConversions.erase(companion);
          if(_cameraCompanionGateLevel==levelPath)FinishCameraCompanionGate();
        });
        return;
      }
      MarkConversionCurrent(companion);
    }
    BSML::MainThreadScheduler::Schedule([this, levelPath, pcBundlePath, companion, forCameras,isolated]() {
      if(isolated)_cameraCompanionConversions.erase(companion);
      if (levelPath != _selectedLevelPath || companion != BlitCompanionPath(pcBundlePath,isolated)) return;
      if(isolated&&(_blitCompanionCreate||_blitCompanionAssets||_blitCompanionPrefabs)){
        _queuedCameraCompanionLevel=levelPath;_queuedCameraCompanionPath=companion;_queuedCameraCompanionPrefabs=forCameras;return;
      }
      LoadBlitCompanion(levelPath, companion, forCameras);
    });
  }).detach();
}

void Runtime::LoadBlitCompanion(std::string const& levelPath, std::string const& companionPath,
                                bool wantsPrefabs) {
  // One load at a time: a second copy of the same companion would clash with
  // the one in flight. The one in flight checks the level when it lands.
  if (_blitCompanionCreate || _blitCompanionAssets || _blitCompanionPrefabs) return;
  _blitCompanionLoadingWantsPrefabs = wantsPrefabs;
  ClearBlitCompanion();
  // Asynchronous, advanced by PollBlitCompanion. 0.14.10 loaded the bundle and
  // every material in it (and so their textures) on the main thread in one
  // call, which froze the game on converted maps.
  auto* request = PackedUnity::LoadAsync(companionPath);
  if (request == nullptr) {
    (void)0;
    if(_cameraCompanionGateLevel==levelPath)FinishCameraCompanionGate();
    return;
  }
  _blitCompanionCreate = request;
  _blitCompanionLoadingLevel = levelPath;
  _blitCompanionLoadingPath = companionPath;
}

void Runtime::FinishCameraCompanionGate(){
  if(_cameraCompanionGateLevel.empty())return;
  _cameraCompanionGateLevel.clear();SongCore::API::PlayButton::EnablePlayButton("VivifyCameraCompanion");
}
void Runtime::PollBlitCompanion() {
  if(!_cameraCompanionGateLevel.empty()&&(_cameraCompanionGateLevel!=_selectedLevelPath||std::chrono::steady_clock::now()>=_cameraCompanionDeadline))FinishCameraCompanionGate();
  if(!_queuedCameraCompanionPath.empty()&&!_blitCompanionCreate&&!_blitCompanionAssets&&!_blitCompanionPrefabs){
    auto level=std::move(_queuedCameraCompanionLevel);auto path=std::move(_queuedCameraCompanionPath);
    _queuedCameraCompanionLevel.clear();_queuedCameraCompanionPath.clear();
    if(level==_selectedLevelPath)LoadBlitCompanion(level,path,_queuedCameraCompanionPrefabs);
  }
  if (_blitCompanionCreate) {
    if (!_blitCompanionCreate->get_isDone()) return;
    auto bundle = _blitCompanionCreate->get_assetBundle();
    _blitCompanionCreate = nullptr;
    if (!IsAlive(bundle.unsafePtr())) {
      (void)0;
      if(_cameraCompanionGateLevel==_blitCompanionLoadingLevel)FinishCameraCompanionGate();
      return;
    }
    if (_blitCompanionLoadingLevel != _selectedLevelPath) {
      bundle->Unload(false);
      return;
    }
    _blitCompanionBundle = bundle.unsafePtr();
    // Blit materials are always assets of their own (a Blit event names one),
    // so the materials reach every shader a blit can use.
    _blitCompanionAssets = _blitCompanionBundle->LoadAllAssetsAsync<UnityEngine::Material*>();
    return;
  }
  if (!_blitCompanionAssets) return;
  if (!_blitCompanionAssets->get_isDone()) return;
  auto all = _blitCompanionAssets->get_allAssets();
  _blitCompanionAssets = nullptr;
  bool const current = _blitCompanionLoadingLevel == _selectedLevelPath;
  if (current && all) {
    for (auto object : all) {
      auto* material = il2cpp_utils::try_cast<UnityEngine::Material>(object.unsafePtr()).value_or(nullptr);
      if (!IsAlive(material)) continue;
      auto* shader = material->get_shader().unsafePtr();
      if (!IsAlive(shader) || !shader->get_isSupported()) continue;
      shader->set_hideFlags(UnityEngine::HideFlags::DontUnloadUnusedAsset);
      _singleViewShaders.emplace(CompanionShaderKey(shader), shader);
    }
  }
  // For a map with texture cameras, its prefabs too: the bundle lists only
  // the materials events name, and the shaders every other object uses are
  // reached through the prefabs. Loaded here, in the menu, and let go again
  // straight after (only the shaders are kept).
  if (current && _blitCompanionLoadingWantsPrefabs && IsAlive(_blitCompanionBundle)) {
    _blitCompanionPrefabs = _blitCompanionBundle->LoadAllAssetsAsync<UnityEngine::GameObject*>();
    if (_blitCompanionPrefabs) return;
  }
  FinishBlitCompanion(current);
}

void Runtime::FinishBlitCompanion(bool current) {
  if (IsAlive(_blitCompanionBundle)) _blitCompanionBundle->Unload(false);
  _blitCompanionBundle = nullptr;
  if (!current) return;
  _blitCompanionLevel = _blitCompanionLoadingLevel;
  _blitCompanionWantsPrefabs = _blitCompanionLoadingWantsPrefabs;
  if(_cameraCompanionGateLevel==_blitCompanionLevel)FinishCameraCompanionGate();
  if (UsingPcConversion() && _blitCompanionWantsPrefabs) {
    for (auto const& [_, prefab] : _livePrefabs) RegisterSingleViewMaterials(prefab.gameObject);
    for (auto const& [_, replacement] : _saberReplacements) for(auto* followed:replacement.mapAuthoredTrails) {
      if(!IsAlive(followed)) continue;
      auto* trail=followed->____trailRenderer.unsafePtr();
      if(IsAlive(trail)&&trail->____meshRenderer) RegisterSingleViewMaterials(trail->____meshRenderer->get_gameObject().unsafePtr());
    }
    for (auto const& [_, asset] : _assets) {
      if (!IsAlive(asset)) continue;
      auto* root = il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr);
      if (IsAlive(root)) RegisterSingleViewMaterials(root);
    }
  }
  (void)0;
}

void Runtime::PollBlitCompanionPrefabs() {
  if (!_blitCompanionPrefabs || !_blitCompanionPrefabs->get_isDone()) return;
  auto all = _blitCompanionPrefabs->get_allAssets();
  _blitCompanionPrefabs = nullptr;
  bool const current = _blitCompanionLoadingLevel == _selectedLevelPath;
  int added = 0;
  if (current && all) {
    for (auto object : all) {
      auto* prefab = il2cpp_utils::try_cast<UnityEngine::GameObject>(object.unsafePtr()).value_or(nullptr);
      if (!IsAlive(prefab)) continue;
      auto renderers = prefab->GetComponentsInChildren<UnityEngine::Renderer*>(true);
      for (auto* renderer : renderers) {
        if (!IsAlive(renderer)) continue;
        auto materials = renderer->get_sharedMaterials();
        for (auto material : materials) {
          if (!IsAlive(material.unsafePtr())) continue;
          auto* shader = material->get_shader().unsafePtr();
          if (!IsAlive(shader) || !shader->get_isSupported()) continue;
          if (_singleViewShaders.emplace(CompanionShaderKey(shader), shader).second) {
            shader->set_hideFlags(UnityEngine::HideFlags::DontUnloadUnusedAsset);
            added++;
          }
        }
      }
      for(auto* projector:Projectors::InChildren(prefab)){
        auto* mat=Projectors::GetMaterial(projector);if(!IsAlive(mat))continue;
        auto* shader=mat->get_shader().unsafePtr();if(!IsAlive(shader)||!shader->get_isSupported())continue;
        if(_singleViewShaders.emplace(CompanionShaderKey(shader),shader).second){shader->set_hideFlags(UnityEngine::HideFlags::DontUnloadUnusedAsset);added++;}
      }
    }
  }
  FinishBlitCompanion(current);
  // The prefabs' meshes and textures were only needed to reach the shaders.
  UnityEngine::Resources::UnloadUnusedAssets();
  if (current) (void)0;
}

void Runtime::NoteTextureCameras(int count) {
  if (count <= 0 || _companionPcBundlePath.empty()) return;
  std::error_code ec;
  std::string const marker = TextureCameraMarkerPath(_companionPcBundlePath);
  if (PackedCache::Exists(marker, ec)) return;
  PackedCache::WriteText(marker,std::to_string(count)+"\n");
  (void)0;
}

void Runtime::RegisterSingleViewMaterials(UnityEngine::GameObject* root) {
  if (_singleViewSwapDepth || !_blitCompanionWantsPrefabs || _singleViewShaders.empty() || !IsAlive(root)) return;
  auto renderers = root->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  for (auto* renderer : renderers) {
    if (!IsAlive(renderer)) continue;
    auto materials = renderer->get_sharedMaterials();
    for (auto material : materials) {
      auto* mat = material.unsafePtr();
      if (!IsAlive(mat) || _singleViewSwaps.contains(mat)) continue;
      auto* shader = mat->get_shader().unsafePtr();
      if (!IsAlive(shader)) continue;
      auto single = _singleViewShaders.find(ShaderNameForLog(shader));
      if (single == _singleViewShaders.end() || !IsAlive(single->second) || single->second == shader) continue;
      _singleViewSwaps.emplace(mat, std::make_pair(shader, single->second));
    }
  }
  for(auto* projector:Projectors::InChildren(root)){
    auto* mat=Projectors::GetMaterial(projector);
    if(!IsAlive(mat)||_singleViewSwaps.contains(mat))continue;
    auto* shader=mat->get_shader().unsafePtr();if(!IsAlive(shader))continue;
    auto single=_singleViewShaders.find(ShaderNameForLog(shader));
    if(single!=_singleViewShaders.end()&&IsAlive(single->second)&&single->second!=shader)_singleViewSwaps.emplace(mat,std::make_pair(shader,single->second));
  }
}

// A texture camera is about to render: every registered material draws with
// its single-view twin until it has. Converted programs are multiview, and a
// multiview program draws nothing into a single texture: Through The Screen's
// TV showed no sabers, its floor's area light (drawn by such a camera) left
// the floor flat white, and its finale screen stayed black (#102).
bool Runtime::BeginSingleViewCamera() {
  if (_singleViewSwaps.empty()) return false;
  if (_singleViewSwapDepth++) return true;
  for (auto& [material, shaders] : _singleViewSwaps) {
    try { if (IsAlive(material) && IsAlive(shaders.second)) material->set_shader(shaders.second); }
    catch (...) {} // One stripped material must not strand the other materials in mono.
  }
  return true;
}

void Runtime::EndSingleViewCamera() {
  if (!_singleViewSwapDepth || --_singleViewSwapDepth) return;
  for (auto& [material, shaders] : _singleViewSwaps) {
    try { if (IsAlive(material) && IsAlive(shaders.first)) material->set_shader(shaders.first); }
    catch (...) {}
  }
}

void Runtime::RestoreMainViewMaterials() {
  if (_singleViewSwapDepth) { _singleViewSwapDepth = 1; EndSingleViewCamera(); }
  _importProbeCameraScopes.clear();
}

void Runtime::ClearBlitCompanion() {
  RestoreMainViewMaterials();
  _singleViewSwaps.clear();
  _blitCompanionWantsPrefabs = false;
  for (auto const& [original, copy] : _singleViewBlitMaterials) {
    if (IsAlive(copy)) UnityEngine::Object::Destroy(copy);
  }
  _singleViewBlitMaterials.clear();
  // Let the next UnloadUnusedAssets take them.
  for (auto const& [name, shader] : _singleViewShaders) {
    if (IsAlive(shader)) shader->set_hideFlags(UnityEngine::HideFlags::None);
  }
  _singleViewShaders.clear();
  _blitCompanionLevel.clear();
}

// R111: native assets remain authoritative. Restore the removed raymarch donor
// recovery only for Hold My Hand; no global PC substitution or instancing.
void Runtime::ClearHoldMyHandGraft() {
  for (auto const& [name, shader] : _holdMyHandShaders)
    if (IsAlive(shader)) shader->set_hideFlags(UnityEngine::HideFlags::None);
  _holdMyHandShaders.clear();
  _holdMyHandDonor.clear();
}

bool Runtime::TryAndroidShaderPrecisionRepair(std::string const& levelPath, std::string const& androidBundlePath) {
  if (levelPath != _selectedLevelPath || !GetConvertPcBundlesOnDevice() || !GetTranslateShadersOnConversion()) return false;
  if (std::filesystem::path(androidBundlePath).parent_path().lexically_normal() !=
      std::filesystem::path(levelPath).lexically_normal()) return false;

  std::string const donorPath = ResolvePcBundlePath(levelPath);
  if (donorPath.empty() || donorPath == androidBundlePath || !FileExists(donorPath)) return false;
  std::string donorName = std::filesystem::path(donorPath).filename().string();
  std::transform(donorName.begin(), donorName.end(), donorName.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (donorName.find("windows") == std::string::npos && donorName.find("pc") == std::string::npos) return false;

  ReplayVariantScope const normal(false);
  std::string const convertedPath = ConvertedBundlePath(donorPath);
  std::string const decisionPath = ShaderPrecisionFixCachePath(levelPath);
  std::string const decisionKey = ShaderPrecisionDecisionKey(androidBundlePath, donorPath);
  if (convertedPath.empty() || decisionKey.empty()) return false;

  auto useTranslatedDonor = [&]() {
    CancelPendingDownload();
    _selectedBundlePath = convertedPath;
    SongCore::API::PlayButton::EnablePlayButton("Vivify");
    PreloadBundle(convertedPath);
    PrepareBlitCompanion(levelPath, donorPath);
    PrepareReplayVariantInBackground(donorPath);
  };

  bool cachedDecision = false;
  bool cachedUseWindows = false;
  cachedDecision = ReadShaderPrecisionDecision(decisionPath, decisionKey, cachedUseWindows);
  if (cachedDecision && !cachedUseWindows) return false;
  if (cachedDecision && cachedUseWindows && CachedConversionIsCurrent(convertedPath)) {
    useTranslatedDonor();
    return true;
  }

  // Do not unpack a full Android bundle on every selection when a matching
  // persistent decision already exists. Positive decisions only become stale
  // when the translated donor cache is invalidated; negative ones return above.
  auto androidScan = BundleConvert::ScanShaders(androidBundlePath);
  if (!androidScan.parsed || androidScan.typeTreeStripped || androidScan.undecodableShaders != 0) return false;
  bool potentialRegression = false;
  for (auto const& [_, profile] : androidScan.precisionProfilesByShader)
    potentialRegression |= ShaderPrecisionPolicy::HasPotentialRegression(profile);
  if (!potentialRegression) {
    WriteShaderPrecisionDecision(decisionPath, decisionKey, false);
    return false;
  }

  auto compareConvertedDonor = [&]() {
    auto donorScan = BundleConvert::ScanShaders(convertedPath);
    if (!donorScan.parsed || donorScan.typeTreeStripped || donorScan.undecodableShaders != 0) return std::vector<ShaderPrecisionPolicy::Mismatch>{};
    return BundleConvert::FindShaderPrecisionMismatches(androidScan, donorScan);
  };

  if (CachedConversionIsCurrent(convertedPath)) {
    auto mismatches = compareConvertedDonor();
    bool const useWindows = !mismatches.empty();
    WriteShaderPrecisionDecision(decisionPath, decisionKey, useWindows, mismatches);
    if (useWindows) { useTranslatedDonor(); return true; }
    return false;
  }

  // Convert the Windows donor once in the background, then compare the actual
  // translated GLSL output with the native Android programs. Never copy a
  // Unity 2019 Shader object into a Unity 2021 SerializedFile: that cross-version
  // merge fails type-tree validation and can corrupt the bundle.
  CancelPendingDownload();
  int const generation = _downloadGeneration;
  _pendingDownloadLevelPath = levelPath;
  _pendingNativeRepairOriginal = androidBundlePath;
  _downloadDeadline = UnityEngine::Time::get_realtimeSinceStartup() + 180.0f;
  SongCore::API::PlayButton::DisablePlayButton("Vivify", "Checking native shader precision against Windows build...");
  std::thread([this, generation, levelPath, androidBundlePath, donorPath, convertedPath,
               decisionPath, decisionKey, androidScan=std::move(androidScan)]() mutable {
    bool converted = false;
    std::vector<ShaderPrecisionPolicy::Mismatch> mismatches;
    try {
      auto const outcome = RunBundleConversion(donorPath, convertedPath);
      converted = outcome.status == BundleConvert::Status::Success && CachedConversionIsCurrent(convertedPath);
      if (converted) {
        auto donorScan = BundleConvert::ScanShaders(convertedPath);
        if (!donorScan.parsed || donorScan.typeTreeStripped || donorScan.undecodableShaders != 0) converted = false;
        else mismatches = BundleConvert::FindShaderPrecisionMismatches(androidScan, donorScan);
      }
    } catch (...) { converted = false; }
    bool const useWindows = converted && !mismatches.empty();
    if (converted) WriteShaderPrecisionDecision(decisionPath, decisionKey, useWindows, mismatches);
    BSML::MainThreadScheduler::Schedule([this, generation, levelPath, androidBundlePath, donorPath,
                                         convertedPath, converted, useWindows]() {
      if (generation != _downloadGeneration || levelPath != _selectedLevelPath) return;
      CancelPendingDownload();
      if (converted && useWindows && CachedConversionIsCurrent(convertedPath)) {
        _selectedBundlePath = convertedPath;
        SongCore::API::PlayButton::EnablePlayButton("Vivify");
        PreloadBundle(convertedPath);
        PrepareBlitCompanion(levelPath, donorPath);
        PrepareReplayVariantInBackground(donorPath);
        return;
      }
      BeginAndroidBundleLoad(levelPath, androidBundlePath, false);
    });
  }).detach();
  return true;
}

bool Runtime::TryHoldMyHandRepair(std::string const& levelPath, std::string const& original) {
  if (LegacyMaps::Key(levelPath)!="bs:512ae" || !GetTranslateShadersOnConversion()) return false;
  auto scan=BundleConvert::ScanShaders(original);
  if (!scan.parsed || scan.emptyShaderNames.empty()) return false;
  bool const old=scan.unityVersion.starts_with("2019");
  auto preferred=JoinPath(levelPath,old?"bundleWindows2019.vivify":"bundleWindows2021.vivify");
  auto alternate=JoinPath(levelPath,old?"bundleWindows2021.vivify":"bundleWindows2019.vivify");
  if (FileExists(preferred)) { ConvertHoldMyHandDonor(levelPath,original,preferred,scan.emptyShaderNames); return true; }
  auto checksum=ReadBundleChecksumFromInfoDat(levelPath,old?"windows2019":"windows2021");
  if (!checksum && FileExists(alternate)) { ConvertHoldMyHandDonor(levelPath,original,alternate,scan.emptyShaderNames); return true; }
  if (!checksum) { preferred=alternate; checksum=ReadBundleChecksumFromInfoDat(levelPath,old?"windows2021":"windows2019"); }
  if (!checksum) return false;
  CancelPendingDownload();
  int const generation=_downloadGeneration;
  _pendingDownloadLevelPath=levelPath; _pendingNativeRepairOriginal=original;
  _downloadDeadline=UnityEngine::Time::get_realtimeSinceStartup()+180.0f;
  SongCore::API::PlayButton::DisablePlayButton("Vivify","Downloading raymarch shaders...");
  DownloadBundleTo(checksum,preferred,[this,generation,levelPath,original,preferred,alternate,names=scan.emptyShaderNames](bool ok){
    if(generation!=_downloadGeneration || levelPath!=_selectedLevelPath)return;
    CancelPendingDownload();
    if(ok && FileExists(preferred)) ConvertHoldMyHandDonor(levelPath,original,preferred,names);
    else if(FileExists(alternate)) ConvertHoldMyHandDonor(levelPath,original,alternate,names);
    else BeginAndroidBundleLoad(levelPath,original,false);
  });
  return true;
}

void Runtime::ConvertHoldMyHandDonor(std::string const& levelPath,std::string const& original,std::string const& pc,std::vector<std::string> const& names) {
  CancelPendingDownload();
  int const generation=_downloadGeneration;
  _pendingDownloadLevelPath=levelPath; _pendingNativeRepairOriginal=original;
  _downloadDeadline=UnityEngine::Time::get_realtimeSinceStartup()+180.0f;
  SongCore::API::PlayButton::DisablePlayButton("Vivify","Repairing raymarch shaders...");
  std::thread([this,generation,levelPath,original,pc,names]{
    std::string donor,merged; bool ready=false,complete=false;
    try {
      uint64_t hash=14695981039346656037ull;
      for(auto const& path:{original,pc}) {
        std::ifstream in(path,std::ios::binary); std::array<char,8192> bytes{};
        while(in.read(bytes.data(),bytes.size())||in.gcount()>0)for(std::streamsize i=0;i<in.gcount();++i){hash^=static_cast<unsigned char>(bytes[static_cast<size_t>(i)]);hash*=1099511628211ull;}
        if(!in.eof()||in.bad())throw std::runtime_error("Unable to read shader source");
      }
      auto root=PackedCache::Group(std::filesystem::path(ConvertedBundleCacheDir()).parent_path()/"NativeRepairs",levelPath);
      auto prefix=(root/("holdmyhand-r111-"+std::to_string(hash))).string();
      donor=prefix+".donor.vivify"; merged=prefix+".merged.vivify";
      DestClaim claim(donor);
      if(!FileExists(LoadingMarkerPath(donor))&&!FileExists(LoadingMarkerPath(merged))) {
        if(FileExists(merged)) { auto scan=BundleConvert::ScanShaders(merged); complete=scan.parsed&&scan.emptyShaderNames.empty()&&!scan.unityVersion.empty(); }
        if(!complete) {
          BundleConvert::ShaderConversionOptions options; options.separateStereoVariants=false; options.renameArchiveFiles=true;
          ready=FileExists(donor)||BundleConvert::ConvertShadersToGles(pc,donor,options).ok();
          if(ready){auto result=BundleConvert::MergeShadersInto(original,donor,names,merged);complete=result.status==BundleConvert::Status::Success&&result.mergedNames.size()==names.size();
            if(!complete){std::error_code ec;PackedCache::Remove(merged,ec);}}
        }
      }
    } catch(...) { ready=false;complete=false; }
    BSML::MainThreadScheduler::Schedule([this,generation,levelPath,original,donor,merged,names,ready,complete]{
      if(generation!=_downloadGeneration||levelPath!=_selectedLevelPath)return;
      CancelPendingDownload();
      if(complete){BeginAndroidBundleLoad(levelPath,merged,false);if(_mainBundle!=nullptr)return;}
      if(ready){try{GraftHoldMyHandShaders(donor,names);}catch(...){ClearHoldMyHandGraft();DisarmLoadGuard();}}
      BeginAndroidBundleLoad(levelPath,original,false);
    });
  }).detach();
}

void Runtime::GraftHoldMyHandShaders(std::string const& donor,std::vector<std::string> const& names) {
  if(LegacyMaps::Key(_selectedLevelPath)!="bs:512ae")return;
  if(_mainBundle!=nullptr&&UnityEngine::Object::op_Implicit_bool(_mainBundle)){_mainBundle->Unload(true);LoweredGeometry::ReleaseGrassMeshes();_mainBundle=nullptr;}
  _preloadedBundlePath.clear(); ClearHoldMyHandGraft();
  ArmLoadGuard(donor);
  auto bundle=PackedUnity::Load(donor);
  if(!IsAlive(bundle.unsafePtr())){DisarmLoadGuard();return;}
  std::set<std::string> wanted(names.begin(),names.end());
  auto consider=[&](UnityEngine::Shader* shader){if(!IsAlive(shader)||!shader->get_isSupported())return;auto name=ShaderNameForLog(shader);if(!wanted.contains(name)||_holdMyHandShaders.contains(name))return;shader->set_hideFlags(UnityEngine::HideFlags::DontUnloadUnusedAsset);_holdMyHandShaders.emplace(name,shader);};
  auto material=[&](UnityEngine::Material* m){if(IsAlive(m))consider(m->get_shader().unsafePtr());};
  auto* request=bundle->LoadAllAssetsAsync();
  auto all=request!=nullptr?request->get_allAssets():decltype(request->get_allAssets())(nullptr);
  if(all)for(auto object:all){auto* ptr=object.unsafePtr();if(!IsAlive(ptr))continue;
    if(auto* shader=il2cpp_utils::try_cast<UnityEngine::Shader>(ptr).value_or(nullptr))consider(shader);
    else if(auto* m=il2cpp_utils::try_cast<UnityEngine::Material>(ptr).value_or(nullptr))material(m);
    else if(auto* go=il2cpp_utils::try_cast<UnityEngine::GameObject>(ptr).value_or(nullptr)){
      auto renderers=go->GetComponentsInChildren<UnityEngine::Renderer*>(true);
      for(int i=0;i<renderers.size();++i){if(!IsAlive(renderers[i]))continue;auto mats=renderers[i]->get_sharedMaterials();if(mats)for(int j=0;j<mats.size();++j)material(mats[j].unsafePtr());}
    }
  }
  bundle->Unload(false);DisarmLoadGuard();
  if(!_holdMyHandShaders.empty()){_holdMyHandDonor=donor;ScanBundleForSceneDepth(donor);}
}

bool Runtime::IsHdrTextureRecoveryActive() const {
  if (_hdrTextureRecoveryBundle.empty() || _preloadedBundlePath.empty()) return false;
  if (_hdrTextureRecoveryBundle == _preloadedBundlePath) return true;
  // Hold My Hand may wrap its Android texture assets in a verified merged
  // shader-repair bundle. The map-local scan remains valid for that derivative.
  return LegacyMaps::Key(_selectedLevelPath) == "bs:512ae" &&
      _preloadedBundlePath.find("NativeRepairs") != std::string::npos &&
      std::filesystem::path(_hdrTextureRecoveryBundle).parent_path().lexically_normal() ==
          std::filesystem::path(_selectedLevelPath).lexically_normal();
}

void Runtime::ClearHdrTextureRecovery(bool clearScanHistory) {
  ++_hdrTextureRecoveryGeneration;
  _hdrTextureScanPendingKey.clear();
  if (clearScanHistory) {
    _hdrTextureScanAttemptedKey.clear();
    _hdrTextureScanPreparedKey.clear();
  }
  _hdrTextureRecoveryBundle.clear();
  _hdrTextureRecoveryData.clear();
  _hdrTextureReplacementByKey.clear();
  _decodedTextures.clear();
  _texturesScannedMaterials.clear();
  for (auto* texture : _hdrTextureReplacementRoots) {
    if (!IsAlive(texture)) continue;
    texture->set_hideFlags(UnityEngine::HideFlags::None);
    UnityEngine::Object::Destroy(texture);
  }
  _hdrTextureReplacementRoots.clear();
}

bool Runtime::BeginHdrTextureRecoveryScan(std::string const& levelPath, std::string const& androidBundlePath, bool allowLegacyRepair) {
  if (levelPath != _selectedLevelPath || androidBundlePath.empty() || !FileExists(androidBundlePath)) return false;

  // Normally the input is the Android bundle in the map folder. Hold My Hand
  // can instead arrive here as a merged shader-repair derivative after its
  // Windows donor was downloaded. In that one case, scan the original Android
  // file but resume loading the merged bundle after the scan completes.
  auto const levelFolder = std::filesystem::path(levelPath).lexically_normal();
  auto const inputPath = std::filesystem::path(androidBundlePath).lexically_normal();
  std::string scanAndroidPath = androidBundlePath;
  if (inputPath.parent_path() != levelFolder) {
    bool const holdMyHandMerged = LegacyMaps::Key(levelPath) == "bs:512ae" &&
        androidBundlePath.find("NativeRepairs") != std::string::npos;
    if (!holdMyHandMerged) return false;
    scanAndroidPath = ResolveBundlePath(levelPath);
    if (scanAndroidPath.empty() || !FileExists(scanAndroidPath)) return false;
  }
  auto const androidPath = std::filesystem::path(scanAndroidPath).lexically_normal();
  if (androidPath.parent_path() != levelFolder) return false;

  std::string const donorPath = ResolvePcBundlePath(levelPath);
  if (donorPath.empty() || donorPath == scanAndroidPath || !FileExists(donorPath)) return false;
  std::string donorName = std::filesystem::path(donorPath).filename().string();
  std::transform(donorName.begin(), donorName.end(), donorName.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  // ResolvePcBundlePath ranks Unity bundles by build name. Keep this final
  // guard so an Android-only folder, or an unrelated bundle with a stronger
  // generic filename, cannot accidentally become the HDR donor.
  if (donorName.find("windows") == std::string::npos && donorName.find("pc") == std::string::npos) return false;
  std::vector<std::string> const donorPaths = ResolvePcBundleCandidates(levelPath, donorPath);

  // A converted cache normally preserves texture payloads, but check it as a
  // fallback when the raw Windows bundle has no matching HDR textures. A
  // normal (non-Replay) cache path is required because the current render mode
  // must not change which donor participates in this scan.
  std::string convertedDonorPath;
  {
    ReplayVariantScope const normal(false);
    convertedDonorPath = ConvertedBundlePath(donorPath, false);
  }
  bool const hasConvertedDonor = !convertedDonorPath.empty() && convertedDonorPath != donorPath &&
      FileExists(convertedDonorPath) && BundleConvert::IsUnityBundleFile(convertedDonorPath);

  auto fileStamp = [](std::string const& path) {
    // Packed converted bundles are logical paths inside a .vvc archive, not
    // ordinary files. Fingerprint the visible record and its backing archive
    // so a refreshed cache entry invalidates the scan just like a raw file.
    auto const view = PackedCache::Get(std::filesystem::path(path));
    if (!view) return std::string("missing");
    std::error_code ec;
    auto const archiveSize = std::filesystem::file_size(view->path, ec);
    if (ec) return std::to_string(view->offset) + ":" + std::to_string(view->size);
    auto const modified = std::filesystem::last_write_time(view->path, ec);
    if (ec) return std::to_string(archiveSize) + ":" + std::to_string(view->offset) + ":" + std::to_string(view->size);
    return std::to_string(archiveSize) + ":" +
        std::to_string(static_cast<long long>(modified.time_since_epoch().count())) + ":" +
        std::to_string(view->offset) + ":" + std::to_string(view->size);
  };
  std::string donorFingerprint;
  for (auto const& candidate : donorPaths)
    donorFingerprint += candidate + "|" + fileStamp(candidate) + "|";
  std::string const scanKey = scanAndroidPath + "|" + fileStamp(scanAndroidPath) + "|" +
                              donorFingerprint + convertedDonorPath + "|" +
                              (hasConvertedDonor ? fileStamp(convertedDonorPath) : "missing");
  if (_hdrTextureScanPendingKey == scanKey) return true;
  if (_hdrTextureScanPreparedKey == scanKey || _hdrTextureScanAttemptedKey == scanKey) return false;

  // Invalidate any previous scan for this level before starting the new one.
  // Bundle parsing and BC6H decoding are deliberately off the Unity thread.
  ClearHdrTextureRecovery(false);
  int const generation = _hdrTextureRecoveryGeneration;
  _hdrTextureScanAttemptedKey = scanKey;
  _hdrTextureScanPendingKey = scanKey;
  std::string const hdrFixCachePath = HdrFixCachePath(levelPath);
  std::error_code hdrCacheEc;
  bool const hasHdrFixCache = std::filesystem::is_regular_file(hdrFixCachePath, hdrCacheEc) && !hdrCacheEc;
  SongCore::API::PlayButton::DisablePlayButton("VivifyHdrTextureRecovery",
      hasHdrFixCache ? "Loading cached HDR fixes..." : "Scanning HDR textures...");

  try {
    std::thread([this, generation, levelPath, androidBundlePath, scanAndroidPath, donorPaths,
                 convertedDonorPath, hasConvertedDonor, scanKey, allowLegacyRepair, hdrFixCachePath] {
    std::vector<BundleConvert::HdrTextureRecovery> recoveries;
    try {
      // The persistent Fixes/HDR Fix entry is checked before opening either
      // Unity bundle. It also stores empty scans, so unaffected maps do not
      // repeat the inventory pass on every selection.
      if (!LoadHdrFixCache(hdrFixCachePath, scanKey, recoveries)) {
        auto scan = BundleConvert::ScanHdrTextureRecovery(scanAndroidPath, donorPaths);
        // The converted primary donor remains a last-resort fallback when no
        // raw platform export produced usable HDR content.
        if (scan.recoveries.empty() && hasConvertedDonor) {
          auto convertedScan = BundleConvert::ScanHdrTextureRecovery(scanAndroidPath, convertedDonorPath);
          if (convertedScan.recoveries.size() > scan.recoveries.size() || !scan.donorParsed)
            scan = std::move(convertedScan);
        }
        // Persist only after the Android inventory and at least one donor
        // inventory parsed. An empty recovery list is still a useful negative cache.
        if (scan.androidParsed && scan.donorParsed)
          SaveHdrFixCache(hdrFixCachePath, scanKey, scan.recoveries, generation);
        recoveries = std::move(scan.recoveries);
      }
    } catch (...) {
      recoveries.clear();
    }
    BSML::MainThreadScheduler::Schedule([this, generation, levelPath, androidBundlePath, scanAndroidPath, scanKey,
                                         allowLegacyRepair, recoveries = std::move(recoveries)]() mutable {
      if (generation != _hdrTextureRecoveryGeneration || levelPath != _selectedLevelPath ||
          _hdrTextureScanPendingKey != scanKey) return;
      _hdrTextureScanPendingKey.clear();
      _hdrTextureScanPreparedKey = scanKey;
      _hdrTextureRecoveryBundle = scanAndroidPath;
      _hdrTextureRecoveryData = std::move(recoveries);
      SongCore::API::PlayButton::EnablePlayButton("VivifyHdrTextureRecovery");
      BeginAndroidBundleLoad(levelPath, androidBundlePath, allowLegacyRepair);
    });
    }).detach();
  } catch (...) {
    _hdrTextureScanPendingKey.clear();
    SongCore::API::PlayButton::EnablePlayButton("VivifyHdrTextureRecovery");
    return false;
  }
  return true;
}

void Runtime::BeginAndroidBundleLoad(std::string const& levelPath, std::string const& androidBundlePath, bool allowLegacyRepair) {
  if (levelPath != _selectedLevelPath) return;
  if (BeginHdrTextureRecoveryScan(levelPath, androidBundlePath, allowLegacyRepair)) return;
  if (allowLegacyRepair && TryAndroidShaderPrecisionRepair(levelPath, androidBundlePath)) return;
  (void)0;
  (void)0;
  if (allowLegacyRepair) {
    if(LegacyMaps::Key(levelPath)=="bs:512ae" && _preloadedBundlePath==androidBundlePath && IsAlive(_mainBundle) && !_holdMyHandShaders.empty()) {
      _selectedBundlePath=androidBundlePath;PreloadBundle(androidBundlePath);SongCore::API::PlayButton::EnablePlayButton("Vivify");return;
    }
    ClearHoldMyHandGraft();
    if(TryHoldMyHandRepair(levelPath,androidBundlePath))return;

  }
  SeparateEye::Reset(true);
  _companionPcBundlePath.clear();
  _selectedBundlePath = androidBundlePath;
  (void)0;
  SongCore::API::PlayButton::EnablePlayButton("Vivify");
  LoweredGeometry::NoteNativeShaders({});
  _r99FullNativeRepair=false; _r105GroundMask=false; _r99FluxMode.clear(); _r99BloomXR={}; _r99CompositorXR={};
  bool const fluxNative=LegacyMaps::Key(levelPath)=="bs:43999";
  std::string geometryPc;
  std::set<std::string> geometryNames, nativeEdgeNames;
  bool nativeSceneryContracts=false;
  SetAutomaticGeometryDonorMap(levelPath,false);
  if (GetDrawGeometryShaderEffects() && GetTranslateShadersOnConversion() && !GetReplayRenderMode()) {
    try {
      auto native=BundleConvert::ScanShaders(androidBundlePath);
      if(native.parsed && !native.typeTreeStripped) {
        nativeSceneryContracts=CompatibilityR132::NativeSceneryContracts(native.shaderNames);
        for(auto const& name:native.shaderNames)if(WireframePolicy::Shader(name)&&GeometryDonorR131::Unique(native.shaderNames,name))nativeEdgeNames.insert(name);
        auto candidates=GeometryDonorR131::NativeCandidates(native.shaderNames,native.geometryShaderNames,native.emptyShaderNames,fluxNative);
        if(allowLegacyRepair && !candidates.empty()) {
          geometryPc=ResolvePcBundlePath(levelPath);
          if(!geometryPc.empty() && geometryPc!=androidBundlePath && FileExists(geometryPc)) {
            auto windows=BundleConvert::ScanShaders(geometryPc);
            if(windows.parsed && !windows.typeTreeStripped) {
              geometryNames=GeometryDonorR131::Match(candidates,windows.shaderNames,windows.geometryShaderNames);
              GeometryDonorR131::AddResolvedGrabs(geometryNames,native.shaderNames,native.resolvedGrabShaderNames,windows.shaderNames,windows.resolvedGrabShaderNames);
            }
          } else if(std::any_of(candidates.begin(),candidates.end(),[&](auto const& n){return native.geometryShaderNames.contains(n)||WireframePolicy::Shader(n);})) {
            auto preferred=JoinPath(levelPath,"bundleWindows2021.vivify");
            auto checksum=ReadBundleChecksumFromInfoDat(levelPath,"windows2021");
            if(!checksum){preferred=JoinPath(levelPath,"bundleWindows2019.vivify");checksum=ReadBundleChecksumFromInfoDat(levelPath,"windows2019");}
            if(checksum) {
              CancelPendingDownload();int const generation=_downloadGeneration;
              _pendingDownloadLevelPath=levelPath;_pendingNativeRepairOriginal=androidBundlePath;
              _downloadDeadline=UnityEngine::Time::get_realtimeSinceStartup()+180.0f;
              SongCore::API::PlayButton::DisablePlayButton("Vivify","Preparing Windows geometry shaders...");
              DownloadBundleTo(checksum,preferred,[this,generation,levelPath,androidBundlePath,preferred](bool ok){
                if(generation!=_downloadGeneration||levelPath!=_selectedLevelPath)return;
                CancelPendingDownload();BeginAndroidBundleLoad(levelPath,androidBundlePath,ok&&FileExists(preferred));
              });return;
            }
          }
        }
      }
    } catch(...) {geometryNames.clear();}
  }
  auto prepareGeometry=[&](){
    SetAutomaticGeometryDonorMap(levelPath,!geometryNames.empty()&&IsAlive(_mainBundle));
    if(!geometryNames.empty()&&IsAlive(_mainBundle))
      SeparateEye::Prepare(levelPath,geometryPc,ConvertedBundlePath(geometryPc)+".native-geometry-r131",true,geometryNames);
  };
  if(LegacyMaps::Key(levelPath)=="bs:43999")
    std::ifstream("/sdcard/ModData/com.beatgames.beatsaber/Mods/Vivify/FluxR99.txt")>>_r99FluxMode;
  // Map-independent, GLES-only native triangle replay. Cached copies use a
  // separate namespace; unsupported geometry and failed packet preparation
  // fall back to the exact original/native-repaired bundle.
  auto preloadNative=[&](std::string const& base){
    LoweredGeometry::NoteNativeShaders({});
    bool const wireframe=!nativeEdgeNames.empty();
    bool const sweet=nativeEdgeNames.size()==3; // actual three audited edge families, not map ID
    bool const fullFluxNotes=fluxNative && geometryNames.empty();
    if(geometryNames.empty() && GetDrawGeometryShaderEffects()&&UnityEngine::SystemInfo::get_graphicsDeviceType().value__==11&&(fullFluxNotes||wireframe)){
      try{
        auto baseView=PackedCache::Get(base);uint64_t hash=baseView?PackedCache::Fingerprint(*baseView):0;
        if(hash){
          auto root=PackedCache::Group(std::filesystem::path(ConvertedBundleCacheDir()).parent_path()/"NativeRepairs",levelPath);
          // R137F: Flux always uses the existing full-quality R136 replay.
          // Retain the unrelated wireframe preparation fallbacks.
          for(int attempt=0;attempt<(sweet?3:1);++attempt){
          try {
          bool const sweetCorners=sweet&&attempt==0;
          bool const sweetFocused=sweet&&attempt<2;
          auto dest=(root/(std::string(fullFluxNotes?"triangle-r133-full-r136-":sweetCorners?"triangle-r119-sweet-corners-":sweetFocused?"triangle-r118-sweet-wireframe-":"triangle-r117-wireframe-")+std::to_string(hash)+".r94f.vivify")).string();
          if(!FileExists(LoadingMarkerPath(dest))&&!FileExists(dest+".none")){
            if(!FileExists(dest)){
              // Distinct internal CAB/resource identities, not just filenames.
              // Keep original shader names, path IDs, textures and material bindings.
              auto staged=fullFluxNotes?dest+".stage":dest;
              auto result=BundleConvert::LowerNativeTriangleShaders(base,staged);
              if(fullFluxNotes && result.ok()) {
                result=BundleConvert::IsolateModelBundle(staged,dest);
              }
              if(fullFluxNotes){std::error_code ec;PackedCache::Remove(staged,ec);}
              if(result.status==BundleConvert::Status::AlreadyAndroid){PackedCache::WriteText(dest+".none",result.message);}
            }
            if(FileExists(dest)){
              auto scan=BundleConvert::ScanShaders(dest);
              bool const wireComplete=scan.nativeTriangleShaderNames.size()==(sweetFocused?1u:nativeEdgeNames.size())&&std::all_of(scan.nativeTriangleShaderNames.begin(),scan.nativeTriangleShaderNames.end(),[&](auto const& name){return nativeEdgeNames.contains(name);});
              bool const fluxComplete=scan.nativeTriangleShaderNames.size()==2 && std::all_of(scan.nativeTriangleShaderNames.begin(),scan.nativeTriangleShaderNames.end(),FluxR100Policy::CompactShader);
              if((fullFluxNotes?fluxComplete:wireComplete) && !scan.nativeTriangleShaderNames.empty()){
                LoweredGeometry::NoteNativeShaders(scan.nativeTriangleShaderNames,!fullFluxNotes,!fullFluxNotes,sweetCorners);_selectedBundlePath=dest;PreloadBundle(dest);
                bool valid=_mainBundle!=nullptr&&UnityEngine::Object::op_Implicit_bool(_mainBundle);int prepared=0;
                if(valid){ArmLoadGuard(dest);for(auto const& [path,asset]:_assets){if(!IsAlive(asset))continue;if(auto* obj=il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr);IsAlive(obj)&&!LoweredGeometry::PrepareNative(obj,&prepared)){valid=false;(void)0;break;}}}
                
                if(valid&&prepared>0){DisarmLoadGuard();return;}
                (void)0;DisarmLoadGuard();
              }
            }
          }
          } catch(std::exception const& ex) { (void)0; DisarmLoadGuard(); }
            catch(...) { (void)0; DisarmLoadGuard(); }
          }
        }
      }catch(std::exception const& ex){(void)0;DisarmLoadGuard();}catch(...){(void)0;DisarmLoadGuard();}
    }
    (void)0;
    LoweredGeometry::NoteNativeShaders({});_selectedBundlePath=base;PreloadBundle(base);
  };
  if(LegacyMaps::Key(levelPath)=="bs:43999" && UnityEngine::SystemInfo::get_graphicsDeviceType().value__==11) {
    using namespace NativeFluxRepair;
    (void)0;
    std::string mode;
    std::ifstream("/sdcard/ModData/com.beatgames.beatsaber/Mods/Vivify/FluxNativeRepair.txt")>>mode;
    unsigned flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable|BlackHoleStereo|OutlineGuard|OutlineFast|PortalHighlight|OutroFast|LibraryFloorStereo|GroundOutlineMask;
    if(!FluxR99Policy::GroundMask(_r99FluxMode) || mode=="r104")flags&=~GroundOutlineMask;
    if(mode=="r102" || _r99FluxMode=="oldfloor")flags&=~(LibraryFloorStereo|GroundOutlineMask);
    if(mode=="r103")flags=(flags&~(LibraryFloorStereo|GroundOutlineMask))|OutlinePlanarGuard;
    // Keep native scenery repairs; the old note mutation is retired.
    if(mode=="off")flags=0;
    else if(mode=="r97")flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable|BlackHoleStereo|OutlineGuard;
    else if(mode=="portal-only")flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable|BlackHoleStereo|OutlineGuard|PortalHighlight;
    else if(mode=="library-fast")flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable|BlackHoleStereo|OutlineGuard|OutlineFast;
    else if(mode=="outro-fast")flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable|BlackHoleStereo|OutlineGuard|OutroFast;
    else if(mode=="shadow")flags=Shadow;
    else if(mode=="ripple")flags=Ripple|RippleExact;
    else if(mode=="r96")flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable;
    else if(mode=="blackhole")flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable|BlackHoleStereo;
    else if(mode=="outline-guard")flags=Shadow|Ripple|RippleExact|OutlineStereo|RippleStable|OutlineGuard;
    else if(mode=="r94")flags=Shadow|Ripple|RippleExact;
    else if(mode=="outline")flags=Shadow|Ripple|RippleExact|OutlineStereo;
    else if(mode=="ripple-stable")flags=Shadow|Ripple|RippleExact|RippleStable;
    else if(mode=="ripple-view-stable")flags=Shadow|Ripple|RippleExact|RippleStable|RippleView;
    else if(mode=="ripple-legacy"||mode=="base")flags=Shadow|Ripple;
    else if(mode=="ripple-view")flags=Shadow|Ripple|RippleExact|RippleView;
    else if(mode=="geometry")flags=0; // retired native-note shader mutation
    flags &= ~Geometry;
    // Native repaired copies live OUTSIDE ConvertedBundles. Never activate
    // converted-PC eye companions, texture conversion or instancing changes.
    auto root=PackedCache::Group(std::filesystem::path(ConvertedBundleCacheDir()).parent_path()/"NativeRepairs",levelPath);
    // Content-derived native cache identity, independent of PC converter options.
    auto source=PackedCache::Get(androidBundlePath);
    uint64_t hash=source?PackedCache::Fingerprint(*source):0;
    if(!hash) {preloadNative(androidBundlePath);prepareGeometry();return;}
    auto key=std::string("flux-r132-")+std::to_string(hash);
    auto tryFlags=[&](unsigned f){
      if(!f)return false;
      auto dest=(root/(key+((f&GroundOutlineMask)?".r105f-mask-":(f&LibraryFloorStereo)?".r104f-floor-":(f&OutlinePlanarGuard)?".r103f-planar-":(f&OutroFast)?".r98f-outro-":(f&(OutlineFast|PortalHighlight))?".r98f-":(f&(BlackHoleStereo|OutlineGuard))?".r97f-":(f&(OutlineStereo|RippleStable))?".r96f-":((f&RippleExact)?".r94f-wet-":((f&RippleView)?".r89f-":".r88f-")))+std::to_string(f)+".vivify")).string();
      // A stale load marker skips this candidate, preserving the original
      // Android bundle; the user may remove it after inspecting the log.
      if(FileExists(LoadingMarkerPath(dest))){(void)0;return false;}
      if(!FileExists(dest)) {
        auto result=BundleConvert::RepairFluxNativeShaders(androidBundlePath,dest,f);
        (void)0;
        if(!result.ok())return false;
      }
      preloadNative(dest);
      if(_mainBundle!=nullptr&&UnityEngine::Object::op_Implicit_bool(_mainBundle)){
        _r99FullNativeRepair=((f&~(OutlinePlanarGuard|LibraryFloorStereo|GroundOutlineMask))==4083u);
        _r105GroundMask=_r99FullNativeRepair && bool(f&GroundOutlineMask);
        (void)0;
        (void)0;
        (void)0;
        (void)0;
        prepareGeometry();return true;
      }
      _selectedBundlePath=androidBundlePath;return false;
    };
    (void)0;
    if(tryFlags(flags))return;
    if(flags&GroundOutlineMask){flags&=~GroundOutlineMask;if(tryFlags(flags))return;}
    if(flags&LibraryFloorStereo){flags&=~LibraryFloorStereo;if(tryFlags(flags))return;}
    if(flags&OutlinePlanarGuard){flags&=~OutlinePlanarGuard;if(tryFlags(flags))return;}
    if((flags&OutroFast)&&tryFlags(flags&~OutroFast))return;
    if((flags&PortalHighlight)&&tryFlags(flags&~PortalHighlight))return;
    if((flags&OutlineFast)&&tryFlags(flags&~OutlineFast))return;
    if(flags&(OutlineFast|PortalHighlight|OutroFast)){flags&=~(OutlineFast|PortalHighlight|OutroFast);if(tryFlags(flags))return;}
    if((flags&BlackHoleStereo)&&tryFlags(flags&~BlackHoleStereo))return;
    if((flags&OutlineGuard)&&tryFlags(flags&~OutlineGuard))return;
    if(flags&(BlackHoleStereo|OutlineGuard)){flags&=~(BlackHoleStereo|OutlineGuard);if(tryFlags(flags))return;}
    if((flags&Geometry)&&tryFlags(flags&~Geometry))return;
    if((flags&RippleView)&&tryFlags(flags&~RippleView))return;
    if((flags&RippleStable)&&tryFlags(flags&~(RippleStable|RippleView)))return;
    if((flags&OutlineStereo)&&tryFlags(flags&~OutlineStereo))return;
    if((flags&(OutlineStereo|RippleStable))&&tryFlags(flags&~(OutlineStereo|RippleStable|RippleView)))return;
    if((flags&RippleExact)&&tryFlags(flags&~(RippleExact|RippleView|RippleStable|OutlineStereo)))return;
    _selectedBundlePath=androidBundlePath;
  }
  // Shared native shader contracts only; never invoke Flux's chart-specific
  // depth, bloom, ground tagging, or note routes on an unrelated map.
  if(!fluxNative && nativeSceneryContracts && UnityEngine::SystemInfo::get_graphicsDeviceType().value__==11) try {
    auto input=PackedCache::Get(androidBundlePath);
    uint64_t hash=input?PackedCache::Fingerprint(*input):0;
    if(hash) {
      auto root=PackedCache::Group(std::filesystem::path(ConvertedBundleCacheDir()).parent_path()/"NativeRepairs",levelPath);
      auto dest=(root/("scenery-r132-"+std::to_string(hash)+".vivify")).string();
      if(!FileExists(LoadingMarkerPath(dest)) && (FileExists(dest)||BundleConvert::RepairFluxNativeShaders(androidBundlePath,dest,NativeFluxRepair::NativeContracts).ok())) {
        preloadNative(dest);
        if(IsAlive(_mainBundle)){prepareGeometry();return;}
      }
    }
  }catch(...) {DisarmLoadGuard();}
  preloadNative(androidBundlePath);
  prepareGeometry();
}

void Runtime::DownloadBundle(uint32_t checksum, std::string const& levelPath, std::function<void(bool)> callback) {
  DownloadBundleTo(checksum, JoinPath(levelPath, kBundleFile), std::move(callback));
}

void Runtime::DownloadBundleTo(uint32_t checksum, std::string const& destPath, std::function<void(bool)> callback) {
  std::string url = "https://repo.totalbs.dev/api/v1/bundles/" + std::to_string(checksum);
  std::string bundlePath = destPath;
  // Logged unconditionally: whether a bundle downloaded is the first thing
  // to know about a map that does not work.
  (void)0;
  WebUtils::GetAsync<WebUtils::StringResponse>(WebUtils::URLOptions(url), [bundlePath, callback, url](WebUtils::StringResponse res) {
    if (!res.IsSuccessful() || !res.responseData.has_value()) {
      (void)0;
      BSML::MainThreadScheduler::Schedule([callback] { callback(false); });
      return;
    }
    rapidjson::Document doc;
    doc.Parse<rapidjson::kParseIterativeFlag>(res.responseData->c_str());
    if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("downloadUrl") || !doc["downloadUrl"].IsString()) {
      (void)0;
      BSML::MainThreadScheduler::Schedule([callback] { callback(false); });
      return;
    }
    std::string downloadUrl(doc["downloadUrl"].GetString(),doc["downloadUrl"].GetStringLength());
    if (!NetPolicy::IsAllowedDownloadUrl(downloadUrl)) { BSML::MainThreadScheduler::Schedule([callback] { callback(false); }); return; }
    (void)0;
    WebUtils::GetAsync<WebUtils::DataResponse>(WebUtils::URLOptions(downloadUrl), [bundlePath, callback](WebUtils::DataResponse dataRes) {
      if (!dataRes.IsSuccessful() || !dataRes.responseData.has_value()) {
        (void)0;
        BSML::MainThreadScheduler::Schedule([callback] { callback(false); });
        return;
      }
      // Written beside the destination and renamed into place, and only if it
      // is an asset bundle at all: the destination is the song folder, which
      // outlives this mod's version. A download cut short by the game being
      // closed, or an error page served as a success, used to stay there as
      // the map's bundle -- and every version, older ones included, then
      // loaded it.
      auto const& bytes = *dataRes.responseData;
      static constexpr char kSignature[] = "UnityFS";
      bool const isBundle = bytes.size() <= NetPolicy::kMaxBundleDownloadBytes && bytes.size() > sizeof(kSignature) &&
                            std::memcmp(bytes.data(), kSignature, sizeof(kSignature) - 1) == 0;
      bool written = false;
      if (isBundle) {
        std::string const partPath = bundlePath + ".part";
        std::ofstream os(partPath, std::ios::binary | std::ios::trunc);
        if (os.is_open()) {
          os.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
          os.close();
          std::error_code ec;
          if (os.good()) std::filesystem::rename(partPath, bundlePath, ec);
          written = os.good() && !ec;
          if (!written) PackedCache::Remove(partPath, ec);
        }
      } else {
        (void)0;
      }
      (void)0;
      if (written && !BundleIntegrity::RecordWrittenFile(bundlePath,bytes.data(),bytes.size())) {
        std::error_code ec;PackedCache::Remove(bundlePath,ec);BundleIntegrity::Forget(bundlePath);written=false;
      }
      BSML::MainThreadScheduler::Schedule([callback, written] { callback(written); });
    });
  });
}


// Why a bundle shader cannot draw on this device.
//
// The port used to record a single bit per shader -- Shader.isSupported -- which
// collapses two completely different failures into one indistinguishable
// "unsupported", and every question about a broken map ("is this a geometry
// shader problem?") stalls on not being able to tell them apart:
//
//   NoProgram       the bundle carries no shader program for this platform at
//                   all. This is every shader in a converted PC bundle: the
//                   archive was built by Unity for Windows, so its programs are
//                   DirectX bytecode. Conversion rewrites the container's target
//                   platform so the assets, meshes and materials load, but it
//                   cannot invent GLES/Vulkan programs that were never compiled.
//                   No device could run these, and no setting changes that.
//
//   DeviceRejected  the bundle does carry programs -- so it was built for
//                   Android -- but this GPU accepts none of the subshaders.
//                   THIS is the bucket a geometry-shader shader lands in.
//                   Unity records each subshader's hardware requirements and
//                   refuses the ones the device cannot meet; a geometry stage is
//                   unavailable under Vulkan on Adreno (Qualcomm has never
//                   exposed VkPhysicalDeviceFeatures.geometryShader), though it
//                   is available under OpenGL ES 3.2 via GL_EXT_geometry_shader.
//
// Unity picks the highest-LOD subshader whose requirements the device meets, so
// a shader that ships a geometry-shader subshader *and* a plain one is already
// handled automatically and lands in Runnable. Only a shader whose every
// subshader needs a stage this device lacks reaches DeviceRejected.
namespace {
enum class ShaderVerdict { Runnable, NoProgram, DeviceRejected, Dead };

ShaderVerdict ClassifyBundleShader(UnityEngine::Shader* shader) {
  if (!IsManagedAlive(shader)) return ShaderVerdict::Dead;
  if (shader->get_isSupported()) return ShaderVerdict::Runnable;
  // subshaderCount counts the subshaders that survived compilation *for this
  // build target*. Zero means the serialised shader has no program for Android,
  // which is the converted-PC-bundle case; non-zero means programs exist and the
  // device turned every one of them down.
  return shader->get_subshaderCount() > 0 ? ShaderVerdict::DeviceRejected : ShaderVerdict::NoProgram;
}
}  // namespace

void Runtime::IndexBundleAsset(UnityEngine::Object* asset,std::string const& originalAssetPath) {
  if (!IsAlive(asset)) return;
  auto key=NormalizeAssetKey(originalAssetPath);
  if (UsingPcConversion()) SeparateEye::RememberAsset(asset,originalAssetPath);
  if(!key.empty())_assets[key]=asset;
  if(auto name=asset->get_name()){
    auto nameKey=NormalizeAssetKey(il2cpp_utils::detail::to_string(name));
    if(!nameKey.empty()&&!_assetsByName.contains(nameKey))_assetsByName[nameKey]=asset;
    if(auto* shader=il2cpp_utils::try_cast<UnityEngine::Shader>(asset).value_or(nullptr);IsAlive(shader)&&ClassifyBundleShader(shader)==ShaderVerdict::Runnable&&!nameKey.empty())_supportedShadersByName[nameKey]=shader;
  }
}
void Runtime::CacheBundleAssets() {
  _bundleAssetCacheReady=false;
  if (!IsAlive(_mainBundle)) return;
  auto assetNames=_mainBundle->GetAllAssetNames();if(!assetNames)return;
  _assets.clear();_assetsByName.clear();_ambiguousAssetAliases.clear();_supportedShadersByName.clear();
  for(auto assetName:assetNames){if(!assetName)continue;try{IndexBundleAsset(_mainBundle->LoadAsset(assetName).unsafePtr(),il2cpp_utils::detail::to_string(assetName));}catch(...){} }
  _bundleAssetCacheReady=true;
}
void Runtime::PollMainPreload(){
  auto current=[&]{return _mainPreloadJobEpoch==_mainPreloadEpoch && !_mainPreloadWanted.empty() && _mainPreloadWanted==_mainPreloadPath && _mainPreloadLevel==_selectedLevelPath && _queuedPlayResume && _playPreparationStarted;};
  auto retire=[&]{if(!_mainBundle){_assets.clear();_assetsByName.clear();_ambiguousAssetAliases.clear();_supportedShadersByName.clear();_bundleAssetCacheReady=false;}if(_mainPreloadBundle&&IsAlive(_mainPreloadBundle.ptr()))_mainPreloadBundle->Unload(true);_mainPreloadBundle=nullptr;_mainPreloadCreate=nullptr;_mainPreloadAssets=nullptr;_mainPreloadNames.clear();_mainPreloadIndex=0;_mainPreloadPath.clear();};
  auto failed=[&]{retire();_mainPreloadWanted.clear();CancelQueuedPlay();};
  if(_mainPreloadCreate){
    if(!_mainPreloadCreate->get_isDone())return;
    _mainPreloadBundle=_mainPreloadCreate->get_assetBundle().unsafePtr();_mainPreloadCreate=nullptr;
    if(!current()){retire();return;}
    if(!_mainPreloadBundle){failed();return;}
    try{_mainPreloadAssets=_mainPreloadBundle->LoadAllAssetsAsync<UnityEngine::Object*>();}catch(...){failed();return;}
    if(!_mainPreloadAssets){failed();return;}return;
  }
  if(_mainPreloadAssets){
    if(!_mainPreloadAssets->get_isDone())return;
    _mainPreloadAssets=nullptr;
    if(!current()){retire();return;}
    auto names=_mainPreloadBundle->GetAllAssetNames();if(!names){failed();return;}
    for(auto name:names)if(name)_mainPreloadNames.push_back(il2cpp_utils::detail::to_string(name));
    // Keep exact path lookup semantics, including private dependency aliases.
    _assets.clear();_assetsByName.clear();_ambiguousAssetAliases.clear();_supportedShadersByName.clear();
  }
  if(_mainPreloadBundle){
    if(!current()){retire();return;}
    auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2);
    for(unsigned n=0;n<16 && _mainPreloadIndex<_mainPreloadNames.size();++n){
      auto const& name=_mainPreloadNames[_mainPreloadIndex++];
      try{IndexBundleAsset(_mainPreloadBundle->LoadAsset(StringW(name)).unsafePtr(),name);}catch(...){}
      if(std::chrono::steady_clock::now()>=deadline)break;
    }
    if(_mainPreloadIndex<_mainPreloadNames.size())return;
    _mainBundle=_mainPreloadBundle.ptr();_mainPreloadBundle=nullptr;
    _bundleAssetCacheReady=true;_mainPreloadNames.clear();_mainPreloadIndex=0;
    auto completed=std::move(_mainPreloadPath);_mainPreloadPath.clear();_mainPreloadWanted.clear();
    DisarmLoadGuard();StartShaderWarmup(completed);ScanBundleForSceneDepth(completed);return;
  }
  if(_mainPreloadWanted.empty()||!_queuedPlayResume||!_playPreparationStarted)return;
  _mainPreloadPath=_mainPreloadWanted;_mainPreloadLevel=_selectedLevelPath;_mainPreloadJobEpoch=_mainPreloadEpoch;
  try{ArmLoadGuard(_mainPreloadPath);_mainPreloadCreate=PackedUnity::LoadAsync(_mainPreloadPath);}catch(...){failed();return;}
  if(!_mainPreloadCreate)failed();
}

// One unconditional verdict per bundle, so a report of "the map is invisible" or
// "geometry shaders don't work" can be answered from the log without a repro.


// Formats the on-device report for the current level.
//
// Written twice per level -- once at load, once at the end -- so that a level
// which never finishes still leaves the load block behind. Everything a
// "why is this map broken" question needs is here, because asking a player to
// retrieve paperlog output is not reasonable.


void Runtime::PreloadBundle(std::string const& bundlePath) {
  if (!BundleIntegrity::Usable(BundleIntegrity::Verify(bundlePath).status)) {
    if (_mainBundle != nullptr && UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
      _mainBundle->Unload(true);
      LoweredGeometry::ReleaseGrassMeshes();
    }
    _mainBundle = nullptr;
    _preloadedBundlePath.clear();
    SongCore::API::PlayButton::DisablePlayButton("Vivify", "Asset bundle damaged or unreadable");
    return;
  }
  (void)0;
  if (_preloadedBundlePath == bundlePath && _mainBundle != nullptr &&
      UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
    if(!_bundleAssetCacheReady){CacheBundleAssets();StartShaderWarmup(bundlePath);}
    return;
  }
  if (_mainBundle != nullptr && UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
    _mainBundle->Unload(true);
    LoweredGeometry::ReleaseGrassMeshes();
    _mainBundle = nullptr;
  }
  _bundleAssetCacheReady=false;
  _preloadedBundlePath = bundlePath;
  if(_queuedPlayResume && UsingPcConversion()){
    _mainPreloadWanted=bundlePath;
    return;
  }
  if (TranslationCrashedBefore(bundlePath)) {
    (void)0;
  }
  ArmLoadGuard(bundlePath);
  _mainBundle = PackedUnity::Load(bundlePath);
  if (_mainBundle == nullptr) {
    (void)0;
    _preloadedBundlePath.clear();
    DisarmLoadGuard();
    return;
  }
  (void)0;
  CacheBundleAssets();
  // Loaded and every asset realised. Play re-arms it, since that is when the
  // driver first compiles the programs.
  DisarmLoadGuard();
  StartShaderWarmup(bundlePath);
  ScanBundleForSceneDepth(bundlePath);
}

// ---------------------------------------------------------------------------
// Scene depth only for maps that read it (0.14.21)
//
// The main camera's depth texture costs a second pass over the whole scene
// every frame. Every Vivify map used to get it, on the belief that raymarchers
// such as Hold My Hand's needed it; a scan of Hold My Hand's bundles (its own
// Quest build and its converted PC build) found no shader that samples it.
// Shaders name it in their program text whatever the platform, so a scan of
// the map's bundles tells whether any shader can read it. Until a scan has
// answered, the depth texture stays on, as before.
// ---------------------------------------------------------------------------

namespace {
std::string DepthScanKey(std::string const& path) {
  std::error_code ec;
  if(auto v=PackedCache::Get(path);v && PackedCache::Logical(path))return path+"|"+std::to_string(v->offset)+"|"+std::to_string(v->size);
  auto const time = std::filesystem::last_write_time(path, ec);
  auto const size = std::filesystem::file_size(path, ec);
  return path + "|" + std::to_string(ec ? 0 : static_cast<long long>(time.time_since_epoch().count())) + "|" +
         std::to_string(ec ? 0 : size);
}
}

void Runtime::ScanBundleForSceneDepth(std::string const& bundlePath) {
  // Lite: no scan, so the depth texture stays on as it was in 0.14.7.
  if (kLiteBuild || bundlePath.empty()) return;
  std::string const key = DepthScanKey(bundlePath);
  {
    std::lock_guard lock(_depthScanMutex);
    if (_depthScanResults.contains(key) || !_depthScansRunning.insert(key).second) return;
  }
  std::thread([this, bundlePath, key]() {
    setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
    bool needed = true;
    bool known = false;
    std::string shaders;
    try {
      auto const scan = BundleConvert::ScanShaders(bundlePath);
      if (scan.parsed && scan.undecodableShaders == 0) {
        known = true;
        needed = scan.samplesCameraDepth;
        for (auto const& name : scan.cameraDepthShaderNames) shaders += (shaders.empty() ? "" : ", ") + name;
      }
    } catch (...) {
    }
    (void)0;
    std::lock_guard lock(_depthScanMutex);
    _depthScansRunning.erase(key);
    // An unreadable bundle is recorded as needing depth, so it is not
    // rescanned on every load.
    _depthScanResults[key] = needed;
  }).detach();
}

std::optional<bool> Runtime::MapShadersNeedSceneDepth() {
  if (_preloadedBundlePath != _depthSourcesFor || _holdMyHandDonor != _depthDonorFor) {
    _depthSourcesFor = _preloadedBundlePath;
    _depthDonorFor = _holdMyHandDonor;
    _depthDecision.reset();
    _depthSourceKeys.clear();
    if (!_preloadedBundlePath.empty()) _depthSourceKeys.push_back(DepthScanKey(_preloadedBundlePath));
    if (!_holdMyHandDonor.empty()) _depthSourceKeys.push_back(DepthScanKey(_holdMyHandDonor));
  }
  if (_depthDecision.has_value() || _depthSourceKeys.empty()) return _depthDecision;
  bool needed = false;
  std::lock_guard lock(_depthScanMutex);
  for (auto const& key : _depthSourceKeys) {
    auto found = _depthScanResults.find(key);
    if (found == _depthScanResults.end()) return std::nullopt;
    needed = needed || found->second;
  }
  _depthDecision = needed;
  return _depthDecision;
}

// ---------------------------------------------------------------------------
// Prepare Shaders Before Playing
//
// The GPU driver compiles a shader variant the first time something draws
// with it. A converted PC map has hundreds of translated variants, and all of
// that used to land on the first frames of the song: a 0.14.7 log shows the
// game stalled for 88 seconds at song start, long enough to be closed as hung
// (and the crash guard then made the map grey). Here the same compiling is
// done in the menu, after Play is requested and its bundle is loaded:
// every material the bundle holds is used once, a couple a frame, with and
// without the stereo keyword the eye cameras turn on. The play button says
// how far it has got.
// ---------------------------------------------------------------------------

void Runtime::StartShaderWarmup(std::string const& bundlePath) {
  _warmupQueue.clear();
  _warmupIndex = 0;
  if (!GetPrepareShadersBeforePlaying()) return;
  std::set<UnityEngine::Material*> seen;
  std::set<std::tuple<UnityEngine::Shader*,int,int,bool,std::vector<std::string>>> variants;
  auto add = [&](UnityEngine::Material* material) {
    if(!IsAlive(material)||!seen.insert(material).second)return;
    if(UsingPcConversion())try{
      auto* shader=material->get_shader().unsafePtr();
      if(IsAlive(shader)){
        std::vector<std::string> keywords;
        if(auto active=material->get_shaderKeywords())for(auto keyword:active)if(keyword)keywords.push_back(il2cpp_utils::detail::to_string(keyword));
        std::sort(keywords.begin(),keywords.end());
        if(!variants.emplace(shader,material->get_passCount(),material->get_renderQueue(),material->get_enableInstancing(),std::move(keywords)).second)return;
      }
    }catch(...){}
    _warmupQueue.push_back(material);
  };
  for (auto const& [path, asset] : _assets) {
    if (!IsAlive(asset)) continue;
    if (UsingPcConversion()) SeparateEye::RememberAsset(asset, path);
    if (auto* material = il2cpp_utils::try_cast<UnityEngine::Material>(asset).value_or(nullptr)) {
      add(material);
    } else if (auto* gameObject = il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr)) {
      auto renderers = gameObject->GetComponentsInChildren<UnityEngine::Renderer*>(true);
      for (int i = 0; i < renderers.size(); i++) {
        if (!IsAlive(renderers[i])) continue;
        auto materials = renderers[i]->get_sharedMaterials();
        if (!materials) continue;
        for (int j = 0; j < materials.size(); j++) add(materials[j].unsafePtr());
      }
      for (auto* projector : Projectors::InChildren(gameObject))
        if (IsAlive(projector)) add(Projectors::GetMaterial(projector));
    }
  }
  if (_warmupQueue.empty()) return;
  _warmupLevel = _selectedLevelPath;
  _warmupBundle = bundlePath;
  _warmupStarted = UnityEngine::Time::get_realtimeSinceStartup();
  // A driver crash while compiling counts against the bundle like one in play.
  ArmLoadGuard(bundlePath);
  SongCore::API::PlayButton::DisablePlayButton(
      "Vivify", "Preparing shaders 0/" + std::to_string(_warmupQueue.size()) + "...");
  (void)0;
}

void Runtime::PollShaderWarmup() {
  if (_warmupQueue.empty()) return;
  if (_warmupLevel != _selectedLevelPath) {
    // Another level was picked; its own load starts its own preparation.
    _warmupQueue.clear();
    _warmupIndex = 0;
    return;
  }
  // The stereo keyword the eye cameras turn on, so the variants they use are
  // compiled too (a split 2021 shader keeps its two-eye program under it).
  std::optional<UnityEngine::Rendering::GlobalKeyword> multiview;
  if (auto keywords = UnityEngine::Shader::GetAllGlobalKeywords()) {
    for (auto const& keyword : keywords) {
      if (keyword.m_Name && std::string(keyword.m_Name) == "STEREO_MULTIVIEW_ON") multiview = keyword;
    }
  }
  // Slowly: two materials a frame, so the menu keeps drawing.
  constexpr size_t kPerFrame = 2;
  for (size_t n = 0; n < kPerFrame && _warmupIndex < _warmupQueue.size(); n++) {
    auto* material = _warmupQueue[_warmupIndex++];
    if (!IsAlive(material)) continue;
    try {
      int const passes = material->get_passCount();
      for (int p = 0; p < passes; p++) material->SetPass(p);
      if (multiview.has_value()) {
        auto keyword = multiview.value();
        bool const was = UnityEngine::Shader::IsKeywordEnabled(::ByRef<UnityEngine::Rendering::GlobalKeyword>(keyword));
        if (!was) UnityEngine::Shader::EnableKeyword(::ByRef<UnityEngine::Rendering::GlobalKeyword>(keyword));
        try { for (int p = 0; p < passes; p++) material->SetPass(p); }
        catch (...) { if (!was) UnityEngine::Shader::DisableKeyword(::ByRef<UnityEngine::Rendering::GlobalKeyword>(keyword)); throw; }
        if (!was) UnityEngine::Shader::DisableKeyword(::ByRef<UnityEngine::Rendering::GlobalKeyword>(keyword));
      }
    } catch (...) {
      // One material that will not bind is no reason to stop.
    }
  }
  if (_warmupIndex < _warmupQueue.size()) {
    if (_warmupIndex % 10 == 0 || _warmupIndex < 3) {
      SongCore::API::PlayButton::DisablePlayButton("Vivify", "Preparing shaders " + std::to_string(_warmupIndex) +
                                                                 "/" + std::to_string(_warmupQueue.size()) + "...");
    }
    return;
  }
  float const seconds = UnityEngine::Time::get_realtimeSinceStartup() - _warmupStarted;
  (void)0;
  _warmupQueue.clear();
  _warmupIndex = 0;
  DisarmLoadGuard();
  SongCore::API::PlayButton::EnablePlayButton("Vivify");
}

void Runtime::ArmLoadGuard(std::string const& bundlePath) {
  DisarmLoadGuard();
  auto nativeRoot=(std::filesystem::path(ConvertedBundleCacheDir()).parent_path()/"NativeRepairs").string()+"/";
  if (bundlePath.rfind(ConvertedBundleCacheDir(), 0) != 0 && bundlePath.rfind(nativeRoot,0)!=0) return;
  if(!PackedCache::WriteText(LoadingMarkerPath(bundlePath),std::to_string(kBundleConversionVersion)+"\n"))return;
  _loadGuardPath = bundlePath;
}

void Runtime::DisarmLoadGuard() {
  if (_loadGuardPath.empty()) return;
  std::error_code ec;
  PackedCache::Remove(LoadingMarkerPath(_loadGuardPath), ec);
  // Loaded fine: a single earlier strike is forgiven, so two have to come in
  // a row. A bundle already reconverted without translation keeps its record.
  if (!TranslationCrashedBefore(_loadGuardPath)) PackedCache::Remove(CrashedMarkerPath(_loadGuardPath), ec);
  _loadGuardPath.clear();
}

void Runtime::LoadMainBundle() {
  (void)0;
  if (_selectedLevelPath.empty()) {
    (void)0;
    return;
  }
  // Level selection may have settled on a bundle outside the song folder (a
  // downloaded one, or one converted on device), so that choice wins over
  // re-scanning the folder.
  std::string bundlePath = _selectedBundlePath;
  if (bundlePath.empty() || !PackedCache::Exists(bundlePath)) {
    // Direct launchers can bypass the single-player menu hook. Reuse an
    // existing PC cache rather than handing a Windows archive to Unity.
    auto const native=JoinPath(_selectedLevelPath,kBundleFile);
    auto const pc=ResolvePcBundlePath(_selectedLevelPath);
    if(!pc.empty() && (!PackedCache::Exists(native)||GetWindowsBundleForMap(_selectedLevelPath))) {
      auto const cached=ConvertedBundlePath(pc);
      if(CachedConversionIsCurrent(cached))bundlePath=cached;
    }
    if(bundlePath.empty()||!PackedCache::Exists(bundlePath))bundlePath=ResolveBundlePath(_selectedLevelPath);
  }
  if (bundlePath.empty()) {
    (void)0;
    return;
  }
  (void)0;
  // Replay starts rendering only when Render is pressed, after this map was
  // selected and its normal conversion preloaded. The headset draws that
  // build, the render camera does not, so while Replay renders the
  // single-view build prepared at selection is played instead (0.14.29).
  if (GetReplayRenderMode()) {
    std::string const pcBundle = ResolvePcBundlePath(_selectedLevelPath);
    std::string const replay = ReplayVariantFor(bundlePath, pcBundle);
    if (!replay.empty()) {
      (void)0;
      if (_mainBundle != nullptr && UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
        _mainBundle->Unload(true);
    LoweredGeometry::ReleaseGrassMeshes();
        _mainBundle = nullptr;
      }
      _preloadedBundlePath.clear();
      bundlePath = replay;
      _selectedBundlePath = replay;
    } else if (bundlePath.rfind(ConvertedBundleCacheDir(), 0) == 0 &&
               bundlePath.find("_replay.vivify") == std::string::npos) {
      (void)0;
    }
  }

  if (!BundleIntegrity::Usable(BundleIntegrity::Verify(bundlePath).status)) return;
  // Held through the first seconds of play (Update disarms it), which is when
  // the GPU driver compiles the translated programs for the first time.
  ArmLoadGuard(bundlePath);
  if (!_preloadedBundlePath.empty() && _preloadedBundlePath == bundlePath &&
      _mainBundle != nullptr && UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
    (void)0;
    if(!_bundleAssetCacheReady)CacheBundleAssets();
    DecodeUnsupportedBundleTextures();
    RepairLoadedMaterialShaders();
    return;
  }
  (void)0;
  _mainBundle = PackedUnity::Load(bundlePath);
  if (_mainBundle == nullptr) {
    (void)0;
    return;
  }
  _preloadedBundlePath = bundlePath;

  CacheBundleAssets();
  DecodeUnsupportedBundleTextures();
  RepairLoadedMaterialShaders();

}

UnityEngine::Object* Runtime::LookUpAsset(std::string_view assetName) const {
  auto key = NormalizeAssetKey(assetName);
  if (auto it = _assets.find(key); it != _assets.end()) {
    return it->second;
  }
  if (auto nameIt = _assetsByName.find(key); nameIt != _assetsByName.end()) {
    return nameIt->second;
  }
  return nullptr;
}

UnityEngine::Object* Runtime::GetAssetObject(std::string_view assetName) const {
  if(assetName.starts_with("__vivify_personal/") && HasVisualSession()){
    auto it=_personalAssets.find(std::string(assetName));return it==_personalAssets.end()?nullptr:it->second;
  }
  auto* asset = LookUpAsset(assetName);
  (void)0;
  return asset;
}

// Names the graphics API, which decides whether a shader stage like a geometry
// shader can exist on this device at all.
//
// Adreno exposes GL_EXT_geometry_shader under OpenGL ES 3.2, but reports
// VkPhysicalDeviceFeatures.geometryShader as false under Vulkan -- Qualcomm has
// never supported geometry or tessellation stages in their Vulkan driver. So on
// Vulkan a geometry shader cannot run here no matter what the bundle contains,
// and no mod-side setting changes that: the graphics API is baked into the
// game's APK at build time.
std::string_view GraphicsApiName(int32_t graphicsDeviceType) {
  switch (graphicsDeviceType) {
    case 0x0b: return "OpenGLES3";
    case 0x10: return "Metal";
    case 0x11: return "OpenGLCore";
    case 0x15: return "Vulkan";
    default: return "other";
  }
}


UnityEngine::RenderTextureFormat Runtime::SupportedRenderTextureFormat(UnityEngine::RenderTextureFormat requested,
                                                                       std::string_view context) const {
  if (UnityEngine::SystemInfo::SupportsRenderTextureFormat(requested)) {
    return requested;
  }
  auto fallback = UnityEngine::RenderTextureFormat::ARGB32;
  (void)0;
  return fallback;
}


// Indexes every supported shader loaded in this process by name, once per level.
//
// This is what makes a map's own shader names mean something. A PC bundle does
// not only carry shaders the map author wrote: it carries a *copy* of every
// shader its materials referenced, including the game's own and Unity's
// built-ins, each compiled for DirectX and useless here. A real session log
// shows the result:
//
//   material='snail' shader='BeatSaber/Standard' supported=false
//   material='tube'  shader='BeatSaber/Tube_OptimizedNoise_FastMath' supported=false
//   material='Disco_Lights' shader='Legacy Shaders/Particles/Additive' supported=false
//
// Beat Saber has BeatSaber/Standard. Unity has Legacy Shaders/Particles/
// Additive. Both are sitting in the process, working, and the map wants exactly
// them -- but Shader.Find returns the bundle's broken copy of the same name, it
// fails the isSupported test, and the material was handed a generic stand-in
// instead of the shader it actually asked for.
//
// Scanning for a shader that both matches the name and runs finds the real one.
void Runtime::EnsureGameShaderIndex() {
  if (_gameShaderIndexBuilt) return;
  _gameShaderIndexBuilt = true;

  auto allShaders = UnityEngine::Resources::FindObjectsOfTypeAll<UnityEngine::Shader*>();
  if (!allShaders) return;
  for (int i = 0; i < allShaders.size(); i++) {
    auto* candidate = allShaders[i];
    // Only shaders that run are indexed, so a bundle's dead copy of a name can
    // never shadow the working one.
    if (!IsAlive(candidate) || !candidate->get_isSupported()) continue;
    auto name = candidate->get_name();
    if (!name) continue;
    std::string key = NormalizeAssetKey(ToStdString(name));
    if (key.empty()) continue;
    _gameShadersByName.emplace(std::move(key), candidate);
  }
  (void)0;
  // Which shaders a Quest build actually ships decides which stand-in Vivify can
  // pick, and that list is not knowable from a PC checkout -- it has to come off
  // a headset. Logging the names once per level costs one line and makes a
  // session log enough to tune the fallback ordering.
  if (!_gameShadersByName.empty()) {
    std::string names;
    for (auto const& entry : _gameShadersByName) {
      if (!names.empty()) names += ", ";
      names += entry.first;
      // One line, not a log flood: the tail is only ever more of the same.
      if (names.size() > 4000) {
        names += ", ...";
        break;
      }
    }
    (void)0;
  }
}

UnityEngine::Shader* Runtime::FindUsableShader(std::string const& shaderName) {
  if (shaderName.empty()) return nullptr;
  auto const key = NormalizeAssetKey(shaderName);
  if (auto it = _supportedShadersByName.find(key);
      it != _supportedShadersByName.end() && IsAlive(it->second) && it->second->get_isSupported()) {
    return it->second;
  }
  // The map asked for this shader by name and something in the process answers
  // to it. That is a far better answer than a generic stand-in: same name means
  // same properties, so the material's colours and textures land where they
  // were meant to.
  EnsureGameShaderIndex();
  if (auto it = _gameShadersByName.find(key);
      it != _gameShadersByName.end() && IsAlive(it->second) && it->second->get_isSupported()) {
    return it->second;
  }
  // Deliberately the quiet lookup: this searches by *shader* name
  // ("Swifter/VFX/Star"), and the asset maps are keyed by asset path and file
  // name, so a miss here is the normal case rather than a problem. Routing it
  // through GetAssetObject logged one "asset lookup miss" warning per attempt
  // -- 332 of them in a single session, one for every shader the repair pass
  // tried to find a supported twin for.
  auto* bundled = il2cpp_utils::try_cast<UnityEngine::Shader>(LookUpAsset(shaderName)).value_or(nullptr);
  if (IsAlive(bundled) && bundled->get_isSupported()) {
    return bundled;
  }
  auto found = UnityEngine::Shader::Find(StringW(shaderName));
  auto* foundShader = found.unsafePtr();
  if (IsAlive(foundShader) && foundShader->get_isSupported()) {
    return foundShader;
  }
  return nullptr;
}

// Picks a shader that can stand in for one the GPU cannot run.
//
// This used to ask Shader.Find for "Unlit/Texture", "Unlit/Color",
// "Sprites/Default" and "Standard". Shader.Find only resolves shaders that are
// actually included in the build (or already loaded from a bundle), and Unity
// strips built-in shaders nothing references -- so in Beat Saber's IL2CPP build
// every one of those lookups returns null, the repair silently gave up, and the
// material kept a shader that draws nothing. That is why converted bundles came
// up with no models: the meshes and renderers were all there, but every
// material was bound to a dead shader.
//
// Enumerating the shaders the process has actually loaded finds something real.
UnityEngine::Shader* Runtime::FindFallbackShader() {
  if (IsAlive(_fallbackShader) && _fallbackShader->get_isSupported()) {
    return _fallbackShader;
  }
  // A failed search has to be remembered too. This walks every shader object
  // loaded in the process -- thousands, in Beat Saber -- calling get_isSupported,
  // get_name and FindPropertyIndex on each. RepairMaterialShader calls it for
  // every material it cannot fix, and prefab instances bring fresh materials, so
  // without a negative cache one unfixable bundle turns into a full shader-database
  // scan per material per spawn. That is not a slow frame, it is a stopped game.
  if (_fallbackShaderSearchFailed) return nullptr;
  _fallbackShader = nullptr;
  EnsureGameShaderIndex();

  // Shader.Find only resolves shaders included in the build or already loaded
  // from a bundle, and on Quest almost none of Beat Saber's own shaders answer
  // to it -- which is why a by-name search kept falling through to Unity's
  // built-ins. The index built from Resources.FindObjectsOfTypeAll does answer,
  // so it is asked first.
  auto resolveByName = [this](std::string_view name) -> UnityEngine::Shader* {
    auto const key = NormalizeAssetKey(std::string(name));
    if (auto it = _gameShadersByName.find(key); it != _gameShadersByName.end()) {
      if (IsAlive(it->second) && it->second->get_isSupported()) return it->second;
    }
    auto* found = UnityEngine::Shader::Find(StringW(std::string(name))).unsafePtr();
    if (IsAlive(found) && found->get_isSupported()) return found;
    return nullptr;
  };

  // A stand-in that cannot be tinted is why notes came out white. Note and
  // saber replacements are coloured by writing _Color into a
  // MaterialPropertyBlock, so a shader is only fully acceptable here if the
  // colour can actually land on it.
  auto carriesColour = [](UnityEngine::Shader* shader) {
    return shader->FindPropertyIndex(StringW("_Color")) >= 0 ||
           shader->FindPropertyIndex(StringW("_BaseColor")) >= 0;
  };

  // Names worth trying directly, best first. Every entry here shades opaque 3D
  // geometry.
  //
  // Sprites/Default and UI/Default used to be on this list, and that is what
  // turned converted maps black: a sprite shader carries _Color, so requiring
  // _Color promoted it over Unlit/Texture, and then it was handed 3D meshes.
  // Sprites/Default multiplies by the vertex COLOR stream, blends against the
  // frame, and writes no depth -- a mesh with no vertex-colour channel (which
  // is most map geometry) reads whatever the driver leaves in that register,
  // and on the Quest's GLES driver that is zero. Black geometry, blended over
  // a black frame. Neither shader belongs anywhere near a mesh.
  // An explicit choice wins over every heuristic below.
  //
  // Which shader stands in acceptably depends on what a given Beat Saber build
  // ships and how the map lights its scene, and neither is knowable from
  // anywhere but a headset. Rather than another round of guessing, a name from
  // the shader index this logs at level start can be put in
  // standInShaderName in the mod's config and tried at once.
  std::string const requested = GetStandInShaderName();
  if (!requested.empty()) {
    auto* chosen = resolveByName(requested);
    if (chosen != nullptr) {
      _fallbackShader = chosen;
      (void)0;
      return _fallbackShader;
    }
    (void)0;
  }

  // Unlit first, lit last, and that order is the whole point.
  //
  // A Vivify map replaces the environment, and the environment is where Beat
  // Saber's lights live. A lit shader in a scene with no lights returns black
  // no matter what colour or texture is fed to it -- which is what a converted
  // level looked like for several builds while Custom/SimpleLit, a lit shader,
  // sat at the top of this list. The giveaway was that particles still showed:
  // particle materials are unlit and additive, so they were the only things a
  // missing light source could not switch off.
  //
  // The scored scan below has always ranked "unlit" above "simplelit"; this
  // list was overriding it before the scan ever ran.
  static constexpr std::string_view preferredNames[] = {
      "BeatSaber/Unlit Glow"sv,  "Custom/UnlitGlow"sv,     "Unlit/Texture"sv,
      "Unlit/Color"sv,           "Custom/Glowing"sv,       "Custom/GlowingInstancedHD"sv,
      "Custom/OpaqueNeonLight"sv,
      // Everything past here needs a light to show anything at all, and is only
      // reached when the device has none of the above.
      "Custom/SimpleLit"sv,      "Standard"sv,             "Mobile/Diffuse"sv,
      "Legacy Shaders/Diffuse"sv,
  };
  // A named 3D shader that cannot be tinted still beats a sprite shader, so a
  // colourless one is kept as a runner-up rather than discarded outright.
  UnityEngine::Shader* colourlessRunnerUp = nullptr;
  for (auto name : preferredNames) {
    auto* candidate = resolveByName(name);
    if (candidate == nullptr) continue;
    if (carriesColour(candidate)) {
      _fallbackShader = candidate;
      (void)0;
      return _fallbackShader;
    }
    if (colourlessRunnerUp == nullptr) colourlessRunnerUp = candidate;
  }

  // Nothing by name -- score every shader currently loaded and take the best.
  //
  // The category decides the winner and the property bonuses only break ties
  // within a category. They used to be worth 50 each against category scores
  // 10 apart, so "some sprite shader with a texture and a colour" outranked
  // every real lit shader in the process.
  auto scoreShader = [](std::string const& lowerName) -> int {
    // Shaders that exist but would draw nothing useful for arbitrary geometry.
    static constexpr std::string_view excluded[] = {
        "hidden/"sv,   "internal"sv, "text"sv,   "font"sv,    "skybox"sv,
        "shadow"sv,    "depth"sv,    "blit"sv,   "postpro"sv, "compositor"sv,
        "cursor"sv,    "mask"sv,     "stencil"sv, "occlusion"sv,
    };
    for (auto bad : excluded) {
      if (lowerName.find(bad) != std::string::npos) return -1;
    }
    // Sprite and UI shaders sort *below* an unrecognised shader, not above it:
    // they are 2D shaders and drawing a mesh with one is the failure this
    // ordering exists to avoid. They stay on the list only as a last resort.
    if (lowerName.find("sprite") != std::string::npos) return 5;
    if (lowerName.find("ui/") != std::string::npos) return 4;
    if (lowerName.find("unlit") != std::string::npos) return 100;
    if (lowerName.find("simplelit") != std::string::npos) return 90;
    if (lowerName.find("standard") != std::string::npos) return 80;
    if (lowerName.find("glow") != std::string::npos) return 70;
    if (lowerName.find("lit") != std::string::npos) return 60;
    if (lowerName.find("diffuse") != std::string::npos) return 50;
    if (lowerName.find("particle") != std::string::npos) return 15;
    return 10;
  };

  int bestScore = 0;
  auto allShaders = UnityEngine::Resources::FindObjectsOfTypeAll<UnityEngine::Shader*>();
  if (allShaders) {
    for (int i = 0; i < allShaders.size(); i++) {
      auto* candidate = allShaders[i];
      if (!IsAlive(candidate) || !candidate->get_isSupported()) continue;
      auto name = candidate->get_name();
      if (!name) continue;
      std::string lowerName = ToStdString(name);
      std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      int score = scoreShader(lowerName);
      if (score <= 0) continue;
      // A stand-in is only useful if the original material's look can be
      // carried across. One that exposes neither _MainTex nor a colour renders
      // everything flat white, which is what made converted maps come up
      // partially or fully white. These break ties inside a category; they
      // never promote one category over another.
      score *= 100;
      if (candidate->FindPropertyIndex(StringW("_MainTex")) >= 0) score += 30;
      if (carriesColour(candidate)) score += 40;
      if (score <= bestScore) continue;
      bestScore = score;
      _fallbackShader = candidate;
    }
  }

  if (IsAlive(_fallbackShader)) {
    (void)0;
    return _fallbackShader;
  }

  if (IsAlive(colourlessRunnerUp)) {
    _fallbackShader = colourlessRunnerUp;
    (void)0;
    return _fallbackShader;
  }

  _fallbackShaderSearchFailed = true;
  (void)0;
  return nullptr;
}

void Runtime::RepairMaterialShader(UnityEngine::Material* material, std::string_view context) {
  if (!IsAlive(material)) return;
  if (UsingPcConversion()) SeparateEye::RememberMaterial(material);
  ApplyHdrTextureRecovery(material);
  // Never invent an authored instance flag. The converted shader must have
  // passed the independent named-instance ABI/coverage audit first.
  if (UsingPcConversion() && material->get_enableInstancing()) {
    static bool const deviceSupportsInstancing=UnityEngine::SystemInfo::get_supportsInstancing();
    auto* instanceShader=material->get_shader().unsafePtr();
    bool const eligible=InstancingR121::Enabled() && IsAlive(instanceShader) && instanceShader->get_isSupported() &&
        deviceSupportsInstancing && _r121InstanceShaders.contains(ShaderNameForLog(instanceShader));
    if (!eligible) material->set_enableInstancing(false);
  }
  if (_repairedMaterials.contains(material)) return;
  auto shader = material->get_shader();
  auto* rawShader = shader.unsafePtr();
  auto originalShaderName = ShaderNameForLog(rawShader);

  if (originalShaderName=="nasafrasa/Stars" || originalShaderName=="Custom/Unlit") {
    int const queue=material->get_renderQueue();
    int const desired=CompatibilityR132::RenderQueue(originalShaderName,ToStdString(material->get_name()),queue,UsingPcConversion());
    if (desired!=queue) material->set_renderQueue(desired);
  }
  if(!UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43999" && GeometryDonorR131::NativeNoteShader(originalShaderName)) {
    _repairedMaterials.emplace(material);return; // exact authored native note shader, even if unsupported
  }
  if (SeparateEye::NativeDonorShader(originalShaderName)) {
    SeparateEye::RememberMaterial(material);
    // Keep source shader, native material, mesh and instancing flag. Only the
    // existing SeparateEye scoped material copy receives the translated shader.
    return;
  }
  if(LegacyMaps::Key(_selectedLevelPath)=="bs:512ae"&&!UsingPcConversion()){
    auto graft=_holdMyHandShaders.find(originalShaderName);
    if(graft!=_holdMyHandShaders.end()&&IsAlive(graft->second)){
      material->set_shader(graft->second);ApplyStereoKeywords(material);_repairedMaterials.emplace(material);return;
    }
  }
  // A shader is only left alone if the GPU says it can actually run it.
  //
  // The "|| originalPassCount > 0" escape hatch that used to be here made every
  // converted PC bundle render nothing: Material.passCount reports the passes
  // declared in the shader's subshaders, which a DirectX-only shader still has
  // on Android even though it carries no GLES program. So every broken shader
  // took this early return, was recorded as repaired, and kept a shader that
  // draws nothing.
  if (IsAlive(rawShader) && rawShader->get_isSupported() &&
      !IsInternalErrorShaderName(originalShaderName)) {
    ApplyStereoKeywords(material);
    _repairedMaterials.emplace(material);
    return;
  }

  auto fallbackState = CaptureMaterialFallbackState(material);
  UnityEngine::Shader* replacement = nullptr;
  if (IsAlive(rawShader)) {
    auto shaderName = rawShader->get_name();
    if (shaderName) {
      replacement = FindUsableShader(ToStdString(shaderName));
    }
  }
  if (!IsAlive(replacement)) {
    // Skybox materials must remain in Unity's Skybox/* shader family. An
    // ordinary object stand-in (Unlit/Color, Standard, etc.) is not a valid
    // RenderSettings.skybox shader and leaves the camera background black.
    if (context == "skybox") {
      std::array<std::string_view, 3> const skyFallbacks =
          IsManagedAlive(fallbackState.mainTexture)
              ? std::array<std::string_view, 3>{"Skybox/Panoramic"sv, "Skybox/Cubemap"sv, "Skybox/Procedural"sv}
              : std::array<std::string_view, 3>{"Skybox/Procedural"sv, "Skybox/Panoramic"sv, "Skybox/Cubemap"sv};
      for (auto name : skyFallbacks) {
        auto candidate = UnityEngine::Shader::Find(StringW(std::string(name)));
        auto* raw = candidate.unsafePtr();
        if (IsAlive(raw) && raw->get_isSupported()) { replacement = raw; break; }
      }
    } else {
      replacement = FindFallbackShader();
    }
  }
  // A material with nothing to carry over used to be left with its dead shader,
  // on the reasoning that a flat white mesh is worse than none. In practice it
  // is the other way round, and this is why models go missing on maps whose
  // shaders otherwise work: a material with no colour-shaped property and no
  // texture -- which is most of a raymarch or effect material, whose properties
  // are things like _Speed and _Iterations -- simply never drew. The 0.8.9 log
  // from a real session declined 299 of them in one sitting, and the issue
  // thread describes the result exactly: "blank for some of the intro, then it
  // has the graphics for some of the sections".
  //
  // The stand-in is taken now, tinted a dim neutral grey rather than left at
  // white. That keeps the original worry honest -- a large or full-screen mesh
  // no longer flashes blinding white -- while the geometry is at least present.
  // Anyone who prefers the old behaviour has the "Stand-In Shading" toggle,
  // which is the one case still declined here.
  bool const canCarryLook = fallbackState.color.has_value() || IsManagedAlive(fallbackState.mainTexture);
  bool const usingGenericStandIn = IsAlive(replacement) && replacement == _fallbackShader;
  if (usingGenericStandIn && !GetStandInShading()) {

    (void)0;
    _repairedMaterials.emplace(material);
    return;
  }
  if (usingGenericStandIn && !canCarryLook && IsScreenSpaceEffectShader(originalShaderName)) {
    // A grey stand-in is right for a mesh and wrong for a screen effect.
    //
    // A blit, a skybox, a stencil mask and a fog volume are all geometry that
    // covers the view: their own shader is what makes them subtle or invisible,
    // and none of that survives the substitution. Painting them opaque grey
    // does not approximate the effect, it hangs a wall in front of the map --
    // which is what a converted level looked like even after two hundred
    // materials were "repaired". These are left undrawn instead, which is what
    // they would have been before the stand-in existed.


    (void)0;
    _repairedMaterials.emplace(material);
    return;
  }
  if (usingGenericStandIn && !IsManagedAlive(fallbackState.mainTexture) && fallbackState.color.has_value() &&
      IsUninformativeColor(*fallbackState.color)) {
    // The only colour on offer is the default white every material starts at,
    // and there is no texture to multiply it by. On PC the map's own shader
    // turned that white into the intended look; the stand-in cannot, so the
    // mesh comes out as a flat, fully lit white shape -- and because a converted
    // level is mostly such meshes, the whole map reads as white. A soft grey
    // keeps the geometry legible without glaring over everything else. Note,
    // saber and debris replacements are unaffected: their colour arrives
    // through the MaterialPropertyBlock at spawn, which overrides this.
    fallbackState.color = UnityEngine::Color(0.55f, 0.55f, 0.58f, 1.0f);

  }
  if (usingGenericStandIn && !canCarryLook) {
    // Dim, opaque, and deliberately unlike anything a map would author, so it
    // reads as "this is a stand-in" rather than as the intended look.
    fallbackState.color = UnityEngine::Color(0.25f, 0.25f, 0.28f, 1.0f);
    (void)0;
  }

  // Estimated look (0.15.27): instead of the one opaque stand-in for every
  // material, a stand-in that draws the way the material was meant to --
  // alpha-cut, alpha-blended or additive -- worked out from the blend
  // factors, keywords, RenderType tag, queue and shader name the material
  // still carries. Opaque estimates keep the generic stand-in.
  UnityEngine::Shader* estimated = nullptr;
  LookEstimate::Estimate estimate;
  if (usingGenericStandIn && UsingPcConversion() && GetEstimatedLook()) {
    LookEstimate::Inputs inputs;
    inputs.shaderName = originalShaderName;
    inputs.renderQueue = fallbackState.renderQueue;
    auto readFloat = [material](char16_t const* name) -> std::optional<float> {
      int const id = UnityEngine::Shader::PropertyToID(StringW(std::u16string_view(name)));
      if (!material->HasProperty(id)) return std::nullopt;
      return material->GetFloat(id);
    };
    if (auto v = readFloat(u"_SrcBlend")) inputs.srcBlend = static_cast<int>(std::lround(*v));
    if (auto v = readFloat(u"_DstBlend")) inputs.dstBlend = static_cast<int>(std::lround(*v));
    inputs.zWrite = readFloat(u"_ZWrite");
    inputs.renderType = ToStdString(material->GetTag(StringW("RenderType"), false, StringW("")));
    if (auto keywords = material->get_shaderKeywords()) {
      for (auto keyword : keywords) if (keyword) inputs.keywords.push_back(ToStdString(keyword));
    }
    static int const emissionId = UnityEngine::Shader::PropertyToID(u"_EmissionColor");
    inputs.hasEmission = material->HasProperty(emissionId) && !IsBlankEmission(material->GetColor(emissionId));
    estimate = LookEstimate::Classify(inputs);
    EnsureGameShaderIndex();
    for (auto name : LookEstimate::Candidates(estimate.look)) {
      auto const key = NormalizeAssetKey(std::string(name));
      UnityEngine::Shader* candidate = nullptr;
      if (auto it = _gameShadersByName.find(key); it != _gameShadersByName.end()) candidate = it->second;
      if (!IsAlive(candidate)) candidate = UnityEngine::Shader::Find(StringW(std::string(name))).unsafePtr();
      if (IsAlive(candidate) && candidate->get_isSupported()) {
        estimated = candidate;
        break;
      }
    }
    (void)0;
  }
  if (IsAlive(estimated)) replacement = estimated;

  if (IsAlive(replacement)) {
    material->set_shader(replacement);
    RestoreMaterialFallbackState(material, fallbackState);
    if (IsAlive(estimated)) {
      // The Legacy particle shaders double their tint.
      float const scale = LookEstimate::TintScale(ShaderNameForLog(estimated));
      static int const tintId = UnityEngine::Shader::PropertyToID(u"_TintColor");
      if (fallbackState.color.has_value() && material->HasProperty(tintId)) {
        auto tint = *fallbackState.color;
        tint.r *= scale; tint.g *= scale; tint.b *= scale;
        material->SetColor(tintId, tint);
      }
      (void)0;
      _fallbackShadedMaterials.emplace(material);
    }
    SeparateEye::RememberFallback(material);
    ApplyStereoKeywords(material);

    if (replacement == _fallbackShader) {
      // Remember that this material is only wearing a stand-in. Substituting a
      // generic shader lets a mesh be seen, but doing the same for a
      // full-screen blit would smear an unrelated shader over the whole frame,
      // so CanUseBlitMaterial refuses these outright and the blit is skipped.
      _fallbackShadedMaterials.emplace(material);
    }
    (void)0;
  } else {

    (void)0;
  }
  _repairedMaterials.emplace(material);
}

void Runtime::RepairGameObjectMaterials(UnityEngine::GameObject* gameObject, std::string_view context, bool assetOnly) {

  if (!IsAlive(gameObject)) return;
  auto renderers = gameObject->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  std::unordered_set<UnityEngine::Material*> visited;
  bool const tts = UsingPcConversion() && LegacyMaps::Key(_selectedLevelPath)=="bs:43a5d";
  for (int i = 0; i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (!IsAlive(renderer)) continue;
    auto materials = renderer->get_sharedMaterials();
    if (!materials) continue;
    // TTS mobile parity: these two renderers are absent from its authored
    // Android bundle. Keep objects/tracks intact; suppress only the exact PC renderer.
    if (tts && materials.size()==1 && IsAlive(materials[0].unsafePtr())) {
      auto objectName=ToStdString(renderer->get_gameObject()->get_name());
      auto materialName=ToStdString(materials[0]->get_name());
      if ((objectName=="TTS_SaberGlow" && materialName=="SaberAreaLit") ||
          (objectName=="GiggleShit" && materialName=="TowerLights")) {renderer->set_enabled(false);continue;}
    }
    for (int j = 0; j < materials.size(); j++) {
      auto* material=materials[j].unsafePtr();
      if (visited.insert(material).second) RepairMaterialShader(material, context);
    }
  }
  if (!assetOnly && SeparateEye::NativeWireframeDonors()) SeparateEye::RememberRenderers(gameObject);
  if (!UsingPcConversion() && _preloadedBundlePath.ends_with(".r94f.vivify") && !LoweredGeometry::PrepareNative(gameObject)) (void)0;
  if (UsingPcConversion()) {
    // Through The Screen's legacy Projector isn't a Renderer. Repair its
    // material through the validated native bridge instead of missing it.
    for(auto* projector:Projectors::InChildren(gameObject)){
      auto* material=Projectors::GetMaterial(projector);if(IsAlive(material))RepairMaterialShader(material,context);
    }
    ValidateParticleInstancing(gameObject, context);
    LoweredGeometry::Prepare(gameObject);
    if (!assetOnly) SeparateEye::RememberRenderers(gameObject);
  }
}

// Never turn on a particle flag the author did not set. All material slots
// must point to a supported shader with audited standard procedural variants.
// This also rejects a shader replaced by a stand-in after the initial scan.
void Runtime::ValidateParticleInstancing(UnityEngine::GameObject* gameObject, std::string_view context) {

  if (!UsingPcConversion() || !IsAlive(gameObject)) return;
  static bool const deviceAllows=InstancingR121::Enabled() && UnityEngine::SystemInfo::get_supportsInstancing();
  std::unordered_map<UnityEngine::Shader*,bool> shaderAllowed;
  for (auto* renderer : gameObject->GetComponentsInChildren<UnityEngine::ParticleSystemRenderer*>(true)) {
    if (!IsManagedAlive(renderer) || !renderer->get_enableGPUInstancing()) continue;
    bool allowed=deviceAllows;
    auto mats=renderer->get_sharedMaterials();
    allowed=allowed && mats && mats.size()>0;
    if (allowed) for(auto m:mats) {
      auto* mat=m.unsafePtr();
      auto* shader=IsAlive(mat)?mat->get_shader().unsafePtr():nullptr;
      auto [it,inserted]=shaderAllowed.try_emplace(shader,false);
      if(inserted)it->second=IsAlive(shader)&&shader->get_isSupported()&&_r128ParticleShaders.contains(ShaderNameForLog(shader));
      if(!it->second) {allowed=false;break;}
    }
    if (!allowed) renderer->set_enableGPUInstancing(false);
  }
  (void)0;
}

void Runtime::SetMaterialKeyword(UnityEngine::Material* material, ::StringW keyword, bool enabled) const {
  if (!IsAlive(material)) return;
  if (enabled) {
    material->EnableKeyword(keyword);
  } else {
    material->DisableKeyword(keyword);
  }
}

void Runtime::ApplyStereoKeywords(UnityEngine::Material* material) const {
  if (!IsAlive(material)) return;

  SetMaterialKeyword(material, u"MULTIPASS_ENABLED", GetMultipassRenderingEnabled());
}

void Runtime::ApplyGameObjectStereoKeywords(UnityEngine::GameObject* gameObject) {
  if (!IsAlive(gameObject)) return;
  auto renderers = gameObject->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  for (int i = 0; i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (!IsAlive(renderer)) continue;
    auto materials = renderer->get_sharedMaterials();
    if (!materials) continue;
    for (int j = 0; j < materials.size(); j++) {
      ApplyStereoKeywords(materials[j].unsafePtr());
    }
  }
  for(auto* projector:Projectors::InChildren(gameObject))
    if(IsAlive(projector)) ApplyStereoKeywords(Projectors::GetMaterial(projector));
}

void Runtime::RefreshLoadedMaterialStereoKeywords() {
  for (auto const& [_, asset] : _assets) {
    if (!IsAlive(asset)) continue;
    if (auto* material = il2cpp_utils::try_cast<UnityEngine::Material>(asset).value_or(nullptr); IsAlive(material)) {
      ApplyStereoKeywords(material);
    } else if (auto* gameObject = il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr); IsAlive(gameObject)) {
      ApplyGameObjectStereoKeywords(gameObject);
    }
  }
}


// Decodes a block-compressed texture this GPU cannot sample into RGBA32.
//
// Quest's Adreno GPUs support ETC2 and ASTC but not S3TC/BC, and a PC-built
// AssetBundle stores its textures as BC1/BC3/BC7. Unity will happily hand back
// the Texture2D object, but nothing can sample it -- which is why converted
// maps came through untextured even once their materials carried the right
// colour. Decoding on the CPU costs memory (BC1 is 4 bits per pixel, RGBA32 is
// 32) but produces something that actually renders.
//
// EVERY refusal path here returns the texture unchanged, and that is the whole
// design. This pass is where converted levels turned black.
//
// Decoding needs the source texture's own bytes, and a texture loaded from an
// AssetBundle only still has them if the map author ticked Read/Write Enabled,
// which almost nobody does: the pixels are uploaded to the GPU and the CPU copy
// is dropped. Ask such a texture for its data anyway and Unity does not
// necessarily fail -- it can hand back an array of exactly the right length
// with nothing in it. That decodes perfectly: an all-zero BC1 block is a valid
// block, and it means opaque black. So every material in the map was given a
// black texture, in place of one that was merely unsampleable, and the level
// went from washed-out to pitch black with only the untextured particles left
// showing. Textures were the one thing that changed between the last build that
// rendered (0.7.2) and the first that did not (0.8.0).
//
// Hence three gates before anything is swapped in: the texture must say its
// pixels are readable, the bytes must not be uniformly zero, and the decoded
// result must have something visible in it. A texture that fails any of them is
// left exactly as it was -- unsampleable, so it draws as flat white, which is
// how 0.7 behaved and is what the map looked like before this pass existed.
void Runtime::PrepareHdrTextureReplacementTextures() {
  if (_hdrTextureRecoveryData.empty() || !IsHdrTextureRecoveryActive() || !IsAlive(_mainBundle)) return;

  for (auto& recovery : _hdrTextureRecoveryData) {
    std::string const key = BundleConvert::HdrTextureKey(recovery.name, recovery.width, recovery.height, recovery.mipCount);
    if (key.empty() || _hdrTextureReplacementByKey.contains(key)) continue;
    bool const astcHdr = recovery.sourceFormat >= 66 && recovery.sourceFormat <= 71 && !recovery.compressedData.empty();
    UnityEngine::TextureFormat targetFormat = UnityEngine::TextureFormat::RGBAHalf;
    std::vector<uint8_t> const* payload = &recovery.rgbaHalf;
    if (astcHdr) {
      targetFormat = static_cast<UnityEngine::TextureFormat>(recovery.sourceFormat);
      payload = &recovery.compressedData;
      // Some mobile GPUs expose ASTC LDR but not the optional ASTC HDR
      // profile. Do not upload a compressed HDR block format unless Unity says
      // the exact format is supported on this device.
      if (!UnityEngine::SystemInfo::SupportsTextureFormat(targetFormat)) continue;
    } else if (!UnityEngine::SystemInfo::SupportsTextureFormat(UnityEngine::TextureFormat::RGBAHalf)) {
      continue;
    }
    if (!payload || payload->empty() || payload->size() > static_cast<size_t>(std::numeric_limits<il2cpp_array_size_t>::max())) continue;
    UnityEngine::Texture2D* replacement = nullptr;
    try {
      // Unity's serialized TextureColorSpace is Linear=0, sRGB=1. The
      // Texture2D constructor takes `linear`, the inverse of `isDataSRGB`.
      // Preserve the PC donor's sampling interpretation rather than silently
      // treating every recovered payload as linear.
      bool const linearSampling = recovery.sourceColorSpace != 1;
      replacement = UnityEngine::Texture2D::New_ctor(recovery.width, recovery.height,
          targetFormat, std::max(1, recovery.mipCount), linearSampling);
      if (!IsAlive(replacement)) continue;
      auto raw = ArrayW<uint8_t, Array<uint8_t>*>(static_cast<il2cpp_array_size_t>(payload->size()));
      if (!raw || static_cast<size_t>(raw.size()) != payload->size()) {
        UnityEngine::Object::Destroy(replacement);
        continue;
      }
      std::memcpy(raw.begin(), payload->data(), payload->size());
      replacement->LoadRawTextureData(raw);
      replacement->Apply(false, true);
      replacement->set_name(StringW(recovery.name));
      replacement->set_hideFlags(UnityEngine::HideFlags::DontUnloadUnusedAsset);
      _hdrTextureReplacementRoots.push_back(replacement);
      _hdrTextureReplacementByKey.emplace(std::move(key), replacement);
    } catch (...) {
      if (IsAlive(replacement)) UnityEngine::Object::Destroy(replacement);
    }
  }
  // The Unity Texture2D instances now own their GPU and CPU copies. Drop the
  // scanner buffers so we do not keep a second copy of every HDR mip chain.
  _hdrTextureRecoveryData.clear();
}

void Runtime::ApplyHdrTextureRecovery(UnityEngine::Material* material) {
  if (!IsAlive(material) || _hdrTextureReplacementByKey.empty() || !IsHdrTextureRecoveryActive()) return;
  auto properties = material->GetPropertyNames(UnityEngine::MaterialPropertyType::Texture);
  if (!properties) return;
  for (auto property : properties) {
    if (!property) continue;
    auto* current = material->GetTexture(property).unsafePtr();
    auto* source = IsAlive(current) ? il2cpp_utils::try_cast<UnityEngine::Texture2D>(current).value_or(nullptr) : nullptr;
    if (!IsAlive(source)) continue;
    std::string const key = BundleConvert::HdrTextureKey(ToStdString(source->get_name()), source->get_width(), source->get_height(), std::max(1, source->get_mipmapCount()));
    auto found = _hdrTextureReplacementByKey.find(key);
    if (found == _hdrTextureReplacementByKey.end() || !IsAlive(found->second)) continue;
    found->second->set_wrapMode(source->get_wrapMode());
    found->second->set_filterMode(source->get_filterMode());
    _decodedTextures[current] = found->second;
    material->SetTexture(property, found->second);
  }
}

UnityEngine::Texture* Runtime::ResolveUsableTexture(UnityEngine::Texture* texture, bool allowHdrRecovery) {
  if (!IsAlive(texture)) return texture;
  auto* source = il2cpp_utils::try_cast<UnityEngine::Texture2D>(texture).value_or(nullptr);
  if (allowHdrRecovery && IsHdrTextureRecoveryActive() && IsAlive(source)) {
    std::string const key = BundleConvert::HdrTextureKey(ToStdString(source->get_name()), source->get_width(), source->get_height(), std::max(1, source->get_mipmapCount()));
    if (auto replacement = _hdrTextureReplacementByKey.find(key); replacement != _hdrTextureReplacementByKey.end() &&
        IsAlive(replacement->second)) {
      replacement->second->set_wrapMode(source->get_wrapMode());
      replacement->second->set_filterMode(source->get_filterMode());
      _decodedTextures[texture] = replacement->second;
      return replacement->second;
    }
  }
  if (auto cached = _decodedTextures.find(texture); cached != _decodedTextures.end()) {
    return IsAlive(cached->second) ? cached->second : texture;
  }
  if (!IsAlive(source)) return texture;

  int const unityFormat = source->get_format().value__;
  bool starTexture = false;
  if (UsingPcConversion() && unityFormat==10 && source->get_width()==128 && source->get_height()==128 &&
      ToStdString(source->get_name())=="star") {
    auto const scan=BundleConvert::ScanShaders(_preloadedBundlePath);
    starTexture=scan.parsed && std::find(scan.shaderNames.begin(),scan.shaderNames.end(),"nasafrasa/Stars")!=scan.shaderNames.end();
  }
  if (!starTexture && UnityEngine::SystemInfo::SupportsTextureFormat(source->get_format())) {
    _decodedTextures[texture] = nullptr;
    return texture;
  }

  auto const format = TextureDecode::FromUnityTextureFormat(unityFormat);
  std::string const name = ToStdString(source->get_name());
  if (format == TextureDecode::Format::Unsupported) {
    (void)0;
    _decodedTextures[texture] = nullptr;
    return texture;
  }

  int const width = source->get_width();
  int const height = source->get_height();
  int mipCount = std::max(1, source->get_mipmapCount());

  // For the exact Luminescent star, read the authored BC1 stream first. Unity
  // reports a readable object but GetRawTextureData returned no bytes on both
  // revision-54 runs. Do not depend on its post-upload CPU-side texture copy.
  BundleConvert::AuthoredStarTexture authored;
  if (starTexture) {
    authored = BundleConvert::ExtractAuthoredStarTexture(_preloadedBundlePath);
    if (!authored.bytes.empty()) {
      mipCount = authored.mipCount;
      (void)0;
    }
  }
  ArrayW<uint8_t, Array<uint8_t>*> raw = nullptr;
  if (authored.bytes.empty()) {
    // Gate one. Never decode a discarded Unity CPU texture copy.
    if (!source->get_isReadable()) {
      _texturesUnreadable++;
      if (_texturesUnreadable <= 8) {
        (void)0;
      }
      _decodedTextures[texture] = nullptr;
      return texture;
    }
    try { raw = source->GetRawTextureData(); }
    catch (...) { raw = nullptr; }
  }
  uint8_t const* pixels = !authored.bytes.empty() ? authored.bytes.data() : (raw ? raw.begin() : nullptr);
  size_t const pixelBytes = !authored.bytes.empty() ? authored.bytes.size() : (raw ? static_cast<size_t>(raw.size()) : 0);
  if (!pixels || pixelBytes == 0) {
    (void)0;
    _decodedTextures[texture] = nullptr;
    return texture;
  }

  // Gate two. Right length, no content: the signature of a CPU copy that was
  // already dropped. Decoding it would succeed and produce solid black.
  if (TextureDecode::IsAllZero(pixels, pixelBytes)) {
    _texturesBlank++;
    if (_texturesBlank <= 8) {
      (void)0;
    }
    _decodedTextures[texture] = nullptr;
    return texture;
  }

  std::vector<uint8_t> decoded;
  if (!TextureDecode::DecodeToRgba32(format, pixels, pixelBytes, width, height, mipCount,
                                     decoded)) {
    (void)0;
    _decodedTextures[texture] = nullptr;
    return texture;
  }

  // Gate three. The decode worked on data that was not all zero and still came
  // out with no colour, or nothing but transparency. Whatever that is, drawing
  // it is not an improvement on drawing the original.
  if (TextureDecode::IsBlankRgba32(decoded.data(), decoded.size())) {
    _texturesBlank++;
    if (_texturesBlank <= 8) {
      (void)0;
    }
    _decodedTextures[texture] = nullptr;
    return texture;
  }

  auto* replacement = UnityEngine::Texture2D::New_ctor(width, height, UnityEngine::TextureFormat::RGBA32,
                                                       mipCount, false);
  if (!IsAlive(replacement)) {
    _decodedTextures[texture] = nullptr;
    return texture;
  }
  auto managed = ArrayW<uint8_t, Array<uint8_t>*>(static_cast<il2cpp_array_size_t>(decoded.size()));
  std::memcpy(managed.begin(), decoded.data(), decoded.size());
  replacement->LoadRawTextureData(managed);
  replacement->Apply();
  replacement->set_wrapMode(source->get_wrapMode());
  replacement->set_filterMode(source->get_filterMode());
  replacement->set_name(StringW(name + " (decoded)"));

  (void)0;
  _decodedTextures[texture] = replacement;
  return replacement;
}

// Walks every material in the bundle and swaps any texture this GPU cannot
// sample for a decoded copy. Runs once per bundle load, before shader repair,
// so a material that keeps its own working shader still gets usable textures.
void Runtime::DecodeUnsupportedBundleTextures() {
  PrepareHdrTextureReplacementTextures();
  int swapped = 0;
  int skipped = 0;
  _texturesUnreadable = 0;
  _texturesBlank = 0;
  _texturesScannedMaterials.clear();

  // Block-compressed decoding is real CPU work on the main thread: a 2048x2048
  // BC7 texture is four million pixels, and a bundle can hold dozens. Left
  // unbounded it stalls the game for as long as it takes, which is
  // indistinguishable from a freeze. Decode what fits in the budget, skip the
  // rest, and say how many were skipped -- a few untextured materials beat a
  // hung game.
  // Raised from two seconds along with the prefab walk above. That walk finds
  // the materials that carry most of a map's textures, so the old budget --
  // sized for the handful of standalone Material assets -- would now be spent
  // long before the scene geometry was reached, and a skipped texture is a
  // black one. A converted map already pays seconds for the conversion itself;
  // several more on first load beat a level that cannot be seen.
  constexpr double kDecodeBudgetMs = 8000.0;
  auto const start = std::chrono::steady_clock::now();
  auto elapsedMs = [&start]() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  };

  auto decodeMaterial = [&](UnityEngine::Material* material) {
    if (!IsAlive(material)) return;
    // A material reached through several renderers is the same material; doing
    // it twice would only spend budget.
    if (!_texturesScannedMaterials.emplace(material).second) return;
    // HDR donor replacements are cheap dictionary swaps once prepared. Apply
    // them before the ordinary decode time budget so large HDR assets are not
    // skipped merely because earlier BC textures consumed the frame budget.
    ApplyHdrTextureRecovery(material);
    auto names = material->GetPropertyNames(UnityEngine::MaterialPropertyType::Texture);
    if (!names) return;
    for (auto name : names) {
      if (!name) continue;
      auto* current = material->GetTexture(name).unsafePtr();
      if (!IsAlive(current)) continue;
      // An already-decoded texture is a cache hit and costs nothing, so the
      // budget only gates work that has not been done yet.
      if (elapsedMs() > kDecodeBudgetMs && !_decodedTextures.contains(current)) {
        skipped++;
        continue;
      }
      auto* usable = ResolveUsableTexture(current);
      if (IsAlive(usable) && usable != current) {
        material->SetTexture(name, usable);
        swapped++;
      }
    }
  };

  // The same two kinds of asset the shader repair walks, and for the same
  // reason.
  //
  // This used to consider only Material assets. Nearly every material in a
  // Vivify map is not one: it hangs off a renderer inside a prefab
  // (assets/.../prefabs/scene1.prefab and friends), which is exactly why
  // RepairLoadedMaterialShaders walks GameObjects as well. So scene geometry
  // had its shader repaired and its textures left as DirectX block-compressed
  // data that an Adreno cannot sample -- which reads as black. A material with
  // no texture at all was unaffected and drew as a flat pale shape, so the
  // symptom was a black level with a few white objects and the particles still
  // showing.
  for (auto const& [path, asset] : _assets) {
    if (!IsAlive(asset)) continue;
    if (auto* material = il2cpp_utils::try_cast<UnityEngine::Material>(asset).value_or(nullptr);
        IsAlive(material)) {
      decodeMaterial(material);
      continue;
    }
    auto* gameObject = il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr);
    if (!IsAlive(gameObject)) continue;
    auto renderers = gameObject->GetComponentsInChildren<UnityEngine::Renderer*>(true);
    for (int i = 0; i < renderers.size(); i++) {
      auto* renderer = renderers[i];
      if (!IsAlive(renderer)) continue;
      auto materials = renderer->get_sharedMaterials();
      if (!materials) continue;
      for (int j = 0; j < materials.size(); j++) {
        decodeMaterial(materials[j].unsafePtr());
      }
    }
  }
  _texturesDecoded = swapped;
  _texturesSkipped = skipped;
  // Logged even when nothing was found, and that is the point: this pass
  // printing nothing at all is how it went unnoticed that it was looking in the
  // wrong place. "scanned 0" is a symptom; silence is not.
  (void)0;
  if (_texturesUnreadable > 0 || _texturesBlank > 0) {
    (void)0;
  }
  if (skipped > 0) {
    (void)0;
  }
}

void Runtime::RepairLoadedMaterialShaders() {
  _r121InstanceShaders.clear(); _r128ParticleShaders.clear();
  {
    std::lock_guard lock(_depthScanMutex);
    _importGrabTextureNames.clear();
    _importGrabBundlePath.clear();_nativeResolvedGrabCandidate=false;_authoredGlassCapture=false;
  }
  if (!UsingPcConversion() && _preloadedBundlePath.ends_with(".r94f.vivify")) {
    auto scan=BundleConvert::ScanShaders(_preloadedBundlePath);bool corners=_preloadedBundlePath.find("triangle-r119-sweet-corners-")!=std::string::npos;bool wireframe=corners||_preloadedBundlePath.find("triangle-r117-wireframe-")!=std::string::npos||_preloadedBundlePath.find("triangle-r118-sweet-wireframe-")!=std::string::npos;LoweredGeometry::NoteNativeShaders(scan.nativeTriangleShaderNames,wireframe||_preloadedBundlePath.find("triangle-r100f-")!=std::string::npos,wireframe,corners);
  }
  if (!UsingPcConversion()) {
    auto scan=BundleConvert::ScanShaders(_preloadedBundlePath);
    if(scan.parsed && scan.nativeResolvedGrabCandidate) {
      std::lock_guard lock(_depthScanMutex);
      _importGrabTextureNames.insert("_GrabTexture1");
      _importGrabBundlePath=_preloadedBundlePath;
      _nativeResolvedGrabCandidate=true;
    }
  }
  if (UsingPcConversion()) {
    auto scan = BundleConvert::ScanShaders(_preloadedBundlePath);
    LoweredGeometry::ClearShaderNames();
    LoweredGeometry::NoteShaders(scan.loweredGeometryShaderNames);
    LoweredGeometry::NoteGrassShaders(scan.grassBakedShaderNames);
    if (InstancingR121::Enabled() && scan.parsed && !scan.undecodableShaders) {
      _r121InstanceShaders=std::move(scan.meshInstancingShaderNames);
      _r128ParticleShaders=std::move(scan.particleInstancingShaderNames);
    }
    std::lock_guard lock(_depthScanMutex);
    _importGrabTextureNames = std::set<std::string>(scan.grabTextureNames.begin(), scan.grabTextureNames.end());
    _importGrabBundlePath = _preloadedBundlePath;
    _nativeResolvedGrabCandidate=scan.parsed&&scan.nativeResolvedGrabCandidate;
    _authoredGlassCapture=scan.sceneStageInfoComplete && CompatibilityR132::AuthoredOnly(scan.hasAuthoredGlassCapture,scan.nativeResolvedGrabCandidate,scan.hasCensorScreenProjection);
  }


  for (auto const& [path, asset] : _assets) {
    if (!IsAlive(asset)) continue;
    if (UsingPcConversion()) SeparateEye::RememberAsset(asset, path);
    if (auto* material = il2cpp_utils::try_cast<UnityEngine::Material>(asset).value_or(nullptr); IsAlive(material)) {
      RepairMaterialShader(material, path);
    } else if (auto* gameObject = il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr); IsAlive(gameObject)) {
      RepairGameObjectMaterials(gameObject, path, true); // asset repair only; register instances at spawn
    }
  }
  (void)0;

}


// ---------------------------------------------------------------------------
// Bulk conversion
//
// A map that ships only a PC bundle has its play button disabled, so there is
// no way to reach it through normal level selection -- which also means no way
// to trigger a per-level conversion. This pass walks every installed custom
// level directly and converts anything convertible, so those maps become
// playable without having to be playable first.
// ---------------------------------------------------------------------------

namespace {
std::atomic<bool> gBulkConversionRunning{false};
std::atomic<bool> gPersonalConversionRunning{false};
std::atomic<bool> gRedownloadRunning{false};

std::vector<std::filesystem::path> CollectCustomLevelDirectories() {
  std::vector<std::filesystem::path> roots;
  for (auto const& root : SongCore::API::Loading::GetRootCustomLevelPaths()) roots.push_back(root);
  for (auto const& root : SongCore::API::Loading::GetRootCustomWIPLevelPaths()) roots.push_back(root);

  std::vector<std::filesystem::path> levels;
  std::error_code ec;
  for (auto const& root : roots) {
    if (!std::filesystem::is_directory(root, ec) || ec) {
      ec.clear();
      continue;
    }
    for (auto const& entry : std::filesystem::directory_iterator(root, ec)) {
      if (ec) break;
      if (entry.is_directory(ec) && !ec) levels.push_back(entry.path());
      ec.clear();
    }
    ec.clear();
  }
  return levels;
}
}

// Whether a song is playing, for the background pass (0.14.12): a pass that
// reconverts dozens of bundles took CPU, memory and storage from the song and
// made every map stutter. It now waits between bundles while one plays.
std::atomic<bool> gSongPlaying{false};

void SetSongPlaying(bool playing) {
  gSongPlaying.store(playing);
}

void Runtime::ReleaseBundlesForReset() {
  CancelQueuedPlay();
  CancelPendingDownload(); ClearHoldMyHandGraft();
  FinishRsihPreparation();FinishPersonalPreparationGate();FinishCameraCompanionGate();ReleasePersonalModels();_personalPrepared.clear();_personalRequested={};
  SeparateEye::Reset(true);
  _companionPcBundlePath.clear();
  if (_mainBundle != nullptr && UnityEngine::Object::op_Implicit_bool(_mainBundle)) {
    _mainBundle->Unload(true);
    LoweredGeometry::ReleaseGrassMeshes();
  }
  _mainBundle = nullptr;
  _preloadedBundlePath.clear();
  _selectedBundlePath.clear();
  _selectedLevelPath.clear();
  _warmupQueue.clear();
  _warmupIndex = 0;
  ClearBlitCompanion();
  DisarmLoadGuard();
  SongCore::API::PlayButton::EnablePlayButton("Vivify");
}

std::atomic<bool> gCleanSlateRunning{false};

void ResetToCleanSlate(std::function<void(std::string const&)> onDone) {
  if (gBulkConversionRunning.load() || gRedownloadRunning.load()) {
    if (onDone) onDone("A conversion or redownload is running; reset after it finishes");
    return;
  }
  if (gPersonalConversionRunning.load() || gCleanSlateRunning.exchange(true)) return;
  Runtime::Instance().ReleaseBundlesForReset();
  auto levels = CollectCustomLevelDirectories();
  std::thread([onDone = std::move(onDone), levels = std::move(levels)]() {
    std::error_code ec;
    std::uintmax_t const converted = std::filesystem::remove_all(ConvertedBundleCacheDir(), ec);
    std::string const convertedError = ec ? ec.message() : std::string();
    int pcRemoved = 0;
    for (auto const& level : levels) {
      // Only Quest maps: there the PC bundle is one Vivify downloaded for
      // their empty shaders. A PC-only map's PC bundle is the map itself.
      if (!FileExists(JoinPath(level.string(), std::string(kBundleFile)))) continue;
      for (char const* name : {"bundleWindows2021.vivify", "bundleWindows2019.vivify"}) {
        std::error_code removeError;
        if (PackedCache::Remove(level / name, removeError)) pcRemoved++;
      }
    }
    std::string summary = "Reset done: " + std::to_string(converted) + " converted file(s) and " +
                          std::to_string(pcRemoved) + " downloaded PC bundle(s) deleted, settings reset";
    if (!convertedError.empty()) summary += " (converted folder: " + convertedError + ")";
    (void)0;
    BSML::MainThreadScheduler::Schedule([onDone, summary]() {
      gCleanSlateRunning.store(false);
      if (onDone) onDone(summary);
    });
  }).detach();
}

// ---------------------------------------------------------------------------
// Redownload every Vivify map from BeatSaver
// ---------------------------------------------------------------------------

namespace {
struct VivifyMapEntry {
  std::filesystem::path folder;
  std::string key;   // BeatSaver key, from a "<key> (<song> - <mapper>)" folder name
  std::string hash;  // SongCore's hash of the installed version
  std::string songName;
  std::string result;
};

// A map is a Vivify map when it carries any Vivify bundle, or its info file
// names Vivify (a requirement or suggestion) or declares asset bundles.
bool IsVivifyLevelFolder(std::filesystem::path const& folder) {
  std::error_code ec;
  for (auto const& entry : std::filesystem::directory_iterator(folder, ec)) {
    if (ec) break;
    if (entry.path().extension() == ".vivify") return true;
  }
  for (char const* name : {"Info.dat", "info.dat"}) {
    std::ifstream is(folder / name, std::ios::binary);
    if (!is.is_open()) continue;
    std::string const text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    return text.find("\"Vivify\"") != std::string::npos || text.find("assetBundle\"") != std::string::npos;
  }
  return false;
}

std::string KeyFromFolderName(std::string const& name) {
  size_t length = 0;
  while (length < name.size() && std::isxdigit(static_cast<unsigned char>(name[length]))) length++;
  if (length == 0 || length > 8) return {};
  size_t rest = length;
  while (rest < name.size() && name[rest] == ' ') rest++;
  if (rest < name.size() && name[rest] != '(') return {};
  std::string key = name.substr(0, length);
  for (auto& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return key;
}

std::string HashFromLevelId(std::string const& levelId) {
  std::string_view constexpr prefix = "custom_level_";
  if (levelId.rfind(prefix, 0) != 0) return {};
  std::string hash = levelId.substr(prefix.size(), 40);
  if (hash.size() != 40) return {};
  for (auto& c : hash) {
    if (!std::isxdigit(static_cast<unsigned char>(c))) return {};
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return hash;
}

void WriteVivifyMapsList(std::vector<VivifyMapEntry> const& maps) {
  std::ofstream os(VivifyMapsListPath(), std::ios::trunc);
  os << "# Vivify maps found by \"Redownload All Vivify Maps\"\n"
        "# key\thash\tfolder\tsong\tresult\n";
  for (auto const& map : maps) {
    os << (map.key.empty() ? "-" : map.key) << '\t' << (map.hash.empty() ? "-" : map.hash) << '\t'
       << map.folder.string() << '\t' << map.songName << '\t' << (map.result.empty() ? "pending" : map.result)
       << '\n';
  }
}

// The download URL for a map: the exact installed version when BeatSaver
// still has it (looked up by hash), else the map's current version by key.
std::string ResolveBeatSaverDownload(VivifyMapEntry& map, std::string& error) {
  auto lookup = [&](std::string const& url) -> std::string {
    auto response = WebUtils::Get<WebUtils::StringResponse>(WebUtils::URLOptions(url));
    if (!response.IsSuccessful() || !response.responseData.has_value()) {
      error = "BeatSaver lookup failed (http " + std::to_string(response.get_HttpCode()) + ")";
      return {};
    }
    auto pick = NetPolicy::PickBeatSaverDownload(*response.responseData, map.hash);
    if (!pick.parsed) { error = "BeatSaver sent an unreadable answer"; return {}; }
    if (map.key.empty()) map.key = pick.key;
    if (pick.url.empty()) error = map.hash.empty() ? "BeatSaver lists no download" : "Installed version not listed; kept original map";
    auto const& download = pick.url;
    return download;
  };
  std::string download;
  if (!map.hash.empty()) download = lookup("https://api.beatsaver.com/maps/hash/" + map.hash);
  if (download.empty() && !map.key.empty()) download = lookup("https://api.beatsaver.com/maps/id/" + map.key);
  if (download.empty() && map.key.empty() && map.hash.empty()) error = "no BeatSaver key or hash";
  return download;
}

bool RedownloadOne(VivifyMapEntry& map, std::string& error) {
  std::string const url = ResolveBeatSaverDownload(map, error);
  if (url.empty()) return false;
  (void)0;
  // Vivify maps run to hundreds of MB: well past WebUtils' 10 s default.
  auto response = WebUtils::Get<WebUtils::DataResponse>(WebUtils::URLOptions(url, std::nullopt, 900));
  if (!response.IsSuccessful() || !response.responseData.has_value()) {
    error = "download failed (http " + std::to_string(response.get_HttpCode()) + ", curl " +
            std::to_string(response.get_CurlStatus()) + ")";
    return false;
  }

  std::error_code ec;
  std::filesystem::path const staging = map.folder.parent_path() / (map.folder.filename().string() + ".vivify-new");
  std::filesystem::remove_all(staging, ec);
  if (response.responseData->size() > NetPolicy::kMaxMapDownloadBytes || !ExtractZip(*response.responseData, staging, error)) {
    std::filesystem::remove_all(staging, ec);
    error = "unzip failed: " + error;
    return false;
  }
  // BeatSaver zips are flat; one packed with its folder is taken from inside.
  std::filesystem::path root = staging;
  if (!FileExists((staging / "Info.dat").string()) && !FileExists((staging / "info.dat").string())) {
    std::vector<std::filesystem::path> children;
    for (auto const& entry : std::filesystem::directory_iterator(staging, ec)) children.push_back(entry.path());
    if (children.size() == 1 && std::filesystem::is_directory(children[0], ec)) root = children[0];
  }
  if (!FileExists((root / "Info.dat").string()) && !FileExists((root / "info.dat").string())) {
    std::filesystem::remove_all(staging, ec);
    error = "download has no Info.dat";
    return false;
  }

  std::filesystem::remove_all(map.folder, ec);
  if (ec) {
    std::filesystem::remove_all(staging, ec);
    error = "could not delete the old folder: " + ec.message();
    return false;
  }
  std::filesystem::rename(root, map.folder, ec);
  if (ec) {
    // Rename fails across filesystems; copy instead.
    std::error_code copyError;
    std::filesystem::copy(root, map.folder, std::filesystem::copy_options::recursive, copyError);
    if (copyError) {
      error = "could not move the new copy into place: " + copyError.message() + " (it is in '" +
              root.string() + "')";
      return false;
    }
  }
  std::filesystem::remove_all(staging, ec);
  return true;
}
}

std::string VivifyMapsListPath() {
  return "/sdcard/ModData/com.beatgames.beatsaber/Mods/Vivify/VivifyMaps.txt";
}

std::string SelectedCustomMapPath(){return Runtime::Instance().SelectedLevelPath();}

std::string const& SelectedVivifyMapPathRef() {
  static std::string const empty;
  auto& runtime = Runtime::Instance();
  return runtime.SelectedMapHasVivify() ? runtime.SelectedLevelPath() : empty;
}
std::string SelectedVivifyMapPath() { return SelectedVivifyMapPathRef(); }

void ReselectSelectedMap() {
  Runtime::Instance().ReselectCurrentLevel();
}

void RedownloadVivifyMaps(std::function<void(std::string const&)> onStatus) {
  auto status = [onStatus](std::string const& text) {
    if (!onStatus) return;
    BSML::MainThreadScheduler::Schedule([onStatus, text]() { onStatus(text); });
  };
  if (gBulkConversionRunning.load() || gPersonalConversionRunning.load() || gCleanSlateRunning.load()) {
    if (onStatus) onStatus("A conversion or reset is running; try again after it finishes");
    return;
  }
  if (gRedownloadRunning.exchange(true)) {
    if (onStatus) onStatus("Already redownloading");
    return;
  }

  // Everything that touches SongCore or Unity happens here, on the main thread.
  Runtime::Instance().ReleaseBundlesForReset();
  std::vector<VivifyMapEntry> maps;
  for (auto const& folder : CollectCustomLevelDirectories()) {
    if (folder.filename().string().ends_with(".vivify-new")) continue;
    if (!IsVivifyLevelFolder(folder)) continue;
    VivifyMapEntry map;
    map.folder = folder;
    map.key = KeyFromFolderName(folder.filename().string());
    map.songName = folder.filename().string();
    if (auto* level = SongCore::API::Loading::GetLevelByPath(folder)) {
      map.hash = HashFromLevelId(static_cast<std::string>(level->levelID));
      std::string const song = static_cast<std::string>(level->songName);
      if (!song.empty()) map.songName = song;
    }
    for (auto& c : map.songName) {
      if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    }
    maps.push_back(std::move(map));
  }
  if (maps.empty()) {
    gRedownloadRunning.store(false);
    if (onStatus) onStatus("No Vivify maps found");
    return;
  }

  std::thread([maps = std::move(maps), status]() mutable {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(VivifyMapsListPath()).parent_path(), ec);
    WriteVivifyMapsList(maps);
    (void)0;
    // Converted copies of the old downloads are dead weight once the maps are
    // replaced; every map converts fresh from what BeatSaver serves.
    std::filesystem::remove_all(ConvertedBundleCacheDir(), ec);

    int done = 0;
    int failed = 0;
    for (size_t i = 0; i < maps.size(); i++) {
      auto& map = maps[i];
      status("Redownloading " + std::to_string(i + 1) + "/" + std::to_string(maps.size()) + ": " +
             map.songName);
      std::string error;
      bool ok = false;
      try {
        ok = RedownloadOne(map, error);
      } catch (std::exception const& e) {
        error = e.what();
      }
      if (ok) {
        done++;
        map.result = "redownloaded";
      } else {
        failed++;
        map.result = "failed: " + error + " (old copy kept)";
        (void)0;
      }
      WriteVivifyMapsList(maps);
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    std::string summary = "Redownloaded " + std::to_string(done) + " of " + std::to_string(maps.size()) +
                          " Vivify map(s)";
    if (failed > 0) summary += "; " + std::to_string(failed) + " failed (kept as they were, see VivifyMaps.txt)";
    (void)0;
    BSML::MainThreadScheduler::Schedule([status, summary]() {
      gRedownloadRunning.store(false);
      SongCore::API::Loading::RefreshSongs(false);
      status(summary + ". Songs refreshing.");
    });
  }).detach();
}

namespace {
// Prefer every common native Android naming convention, never a Windows-named file.
std::string PersonalAndroidBundle(std::string const& folder) {
  std::error_code ec;
  for (auto name:{"bundleAndroid2021.vivify","bundleAndroid2019.vivify","bundleAndroid.vivify"}) {
    auto p=(std::filesystem::path(folder)/name).string();
    if(std::filesystem::is_regular_file(p,ec)&&BundleConvert::IsUnityBundleFile(p))return p;
    ec.clear();
  }
  std::vector<std::string> paths;
  for(auto const& entry:std::filesystem::directory_iterator(folder,ec)){
    if(ec)break;auto p=entry.path();auto n=p.filename().string();std::transform(n.begin(),n.end(),n.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(entry.is_regular_file(ec)&&n.ends_with(".vivify")&&n.find("android")!=std::string::npos&&n.find("windows")==std::string::npos&&BundleConvert::IsUnityBundleFile(p.string()))paths.push_back(p.string());ec.clear();
  }
  std::sort(paths.begin(),paths.end());return paths.empty()?std::string():paths.front();
}
// Every independently loaded model needs a distinct internal CAB identity,
// including native Android donors. Never load an unisolated donor alongside a map.
std::uintmax_t PersonalDonorSize(std::string const& folder){
  auto path=PersonalAndroidBundle(folder);
  if(path.empty())path=ResolvePcBundlePath(folder);
  if(path.empty())return std::numeric_limits<std::uintmax_t>::max();
  std::error_code ec;auto size=std::filesystem::file_size(path,ec);return ec?std::numeric_limits<std::uintmax_t>::max():size;
}
std::string IsolatedPersonalBundle(std::string const& source, bool preview){
  if(source.empty())return {};
  auto dest=ConvertedBundlePath(source,false)+(preview?".personalpreview2.vivify":".personalmodel2.vivify");
  DestClaim claim(dest);
  if(!CachedConversionIsCurrent(dest)){
    std::error_code ec;if(!PackedCache::Logical(dest))std::filesystem::create_directories(std::filesystem::path(dest).parent_path(),ec);
    auto result=BundleConvert::IsolateModelBundle(source,dest);
    if(!result.ok()){(void)0;return {};}
    MarkConversionCurrent(dest);
  }
  return dest;
}
}
std::vector<std::string> ListPersonalModelSources(){
  std::vector<std::string> out;
  for(auto const& p:CollectCustomLevelDirectories()){
    auto f=p.string(); if(!PersonalAndroidBundle(f).empty()||!ResolvePcBundlePath(f).empty())out.push_back(std::move(f));
  }
  std::sort(out.begin(),out.end(),[](auto const& a,auto const& b){return std::filesystem::path(a).filename().string()<std::filesystem::path(b).filename().string();});
  out.erase(std::unique(out.begin(),out.end()),out.end());return out;
}
std::string PersonalModelStatus(){return Runtime::Instance().PersonalModelStatusText();}

namespace {
struct ModelPreviewJob {
  std::string folder, asset;
  bool saber=false; int side=0, size=256; float yaw=20;
  std::function<void(UnityEngine::RenderTexture*,std::string)> done;
};
std::deque<ModelPreviewJob> gModelPreviewJobs;
bool gPreviewConversionPending=false;
std::map<std::string,std::chrono::steady_clock::time_point> gFailedPreviewConversions;
// A preview is a render-only hierarchy. Never instantiate an authored prefab
// here: its Animator, cameras, audio, scripts, physics or events could run in
// the menu. Copy static meshes, transforms and materials only. Skinned
// meshes use their bind pose. Gameplay continues to use the original prefab.
struct PreviewStage {
  UnityEngine::GameObject* root=nullptr;
  UnityEngine::GameObject* cameraObject=nullptr;
  UnityEngine::RenderTexture* texture=nullptr;
  std::vector<UnityEngine::Material*> materials;
  SafePtrUnity<UnityEngine::RenderTexture> previousActive;
  bool activeCaptured=false;
  bool approximate=false;
  ~PreviewStage(){
    try{if(activeCaptured)UnityEngine::RenderTexture::set_active(previousActive?previousActive.ptr():nullptr);}catch(...){}
    try{if(IsManagedAlive(cameraObject))UnityEngine::Object::DestroyImmediate(cameraObject);}catch(...){}
    try{if(IsManagedAlive(root))UnityEngine::Object::DestroyImmediate(root);}catch(...){}
    for(auto* mat:materials)try{if(IsManagedAlive(mat))UnityEngine::Object::DestroyImmediate(mat);}catch(...){}
    try{if(IsManagedAlive(texture)){texture->Release();UnityEngine::Object::Destroy(texture);}}catch(...){}
  }
};
UnityEngine::Material* PreviewFallbackMaterial(UnityEngine::Material* original,PreviewStage& stage){
  UnityEngine::Texture* texture=IsManagedAlive(original)?original->get_mainTexture().unsafePtr():nullptr;
  if(!IsSampleableTexture(texture)||!IsManagedAlive(il2cpp_utils::try_cast<UnityEngine::Texture2D>(texture).value_or(nullptr)))texture=nullptr;
  auto* shader=UnityEngine::Shader::Find(StringW(IsManagedAlive(texture)?"Unlit/Texture":"Unlit/Color")).unsafePtr();
  if(!IsManagedAlive(shader)||!shader->get_isSupported())shader=UnityEngine::Shader::Find(StringW("UI/Default")).unsafePtr();
  if(!IsManagedAlive(shader)||!shader->get_isSupported())return nullptr;
  auto* mat=IsManagedAlive(original)?UnityEngine::Material::New_ctor(original):UnityEngine::Material::New_ctor(shader);
  if(!IsManagedAlive(mat))return nullptr;
  stage.materials.push_back(mat);mat->set_shader(shader);mat->set_enableInstancing(false);
  if(IsManagedAlive(texture)&&mat->HasProperty(StringW("_MainTex")))mat->SetTexture(StringW("_MainTex"),texture);
  stage.approximate=true;return mat;
}
void CopyPreviewMeshes(UnityEngine::Transform* source,UnityEngine::Transform* dest,
                       std::vector<UnityEngine::Renderer*>& renderers,PreviewStage& stage,
                       int& budget,int depth,bool root){
  if(!IsManagedAlive(source)||!IsManagedAlive(dest)||depth>64||budget--<=0)return;
  auto* src=source->get_gameObject().unsafePtr();auto* dst=dest->get_gameObject().unsafePtr();
  if(!IsManagedAlive(src)||!IsManagedAlive(dst))return;
  if(!root){dest->set_localPosition(source->get_localPosition());dest->set_localRotation(source->get_localRotation());}
  dest->set_localScale(source->get_localScale());dst->set_layer(31);
  UnityEngine::Mesh* mesh=nullptr;UnityEngine::Renderer* renderer=nullptr;
  if(auto* f=src->GetComponent<UnityEngine::MeshFilter*>();IsManagedAlive(f)){
    mesh=f->get_sharedMesh().unsafePtr();renderer=src->GetComponent<UnityEngine::MeshRenderer*>();
  }else if(auto* skinned=src->GetComponent<UnityEngine::SkinnedMeshRenderer*>();IsManagedAlive(skinned)){
    mesh=skinned->get_sharedMesh().unsafePtr();renderer=skinned;
  }
  if(IsManagedAlive(mesh)&&IsManagedAlive(renderer)&&renderer->get_enabled()){
    auto materials=renderer->get_sharedMaterials();bool valid=materials&&materials.size()>0;
    std::vector<UnityEngine::Material*> selected;
    if(materials)for(auto m:materials){
      auto* mat=m.unsafePtr();auto* shader=IsManagedAlive(mat)?mat->get_shader().unsafePtr():nullptr;
      if(!IsManagedAlive(shader)||!shader->get_isSupported()||mat->get_passCount()<=0||IsInternalErrorShaderName(ShaderNameForLog(shader)))mat=PreviewFallbackMaterial(mat,stage);
      if(!IsManagedAlive(mat)){valid=false;break;}selected.push_back(mat);
    }
    if(selected.empty()){auto* fallback=PreviewFallbackMaterial(nullptr,stage);if(IsManagedAlive(fallback)){selected.push_back(fallback);valid=true;}}
    if(valid){
      auto* filter=dst->AddComponent<UnityEngine::MeshFilter*>();auto* draw=dst->AddComponent<UnityEngine::MeshRenderer*>();
      filter->set_sharedMesh(mesh);ArrayW<UnityEngine::Material*> copied(static_cast<il2cpp_array_size_t>(selected.size()));
      for(size_t i=0;i<selected.size();++i)copied[i]=selected[i];draw->set_sharedMaterials(copied);renderers.push_back(draw);
    }
  }
  for(int i=0;i<source->get_childCount()&&budget>0;++i){auto* child=source->GetChild(i).unsafePtr();if(!IsManagedAlive(child)||!child->get_gameObject()->get_activeSelf())continue;
    auto* node=UnityEngine::GameObject::New_ctor(StringW("Vivify preview mesh"));node->set_layer(31);auto* tr=node->get_transform().unsafePtr();tr->SetParent(dest,false);CopyPreviewMeshes(child,tr,renderers,stage,budget,depth+1,false);}
}
// Render-to-texture success is not proof of a visible model. Check a small
// pixel sample; a multiview-only native shader can return the clear color.
bool PreviewHasForeground(UnityEngine::RenderTexture* texture,int size){
  UnityEngine::Texture2D* reader=nullptr;bool visible=true;
  auto previous=UnityEngine::RenderTexture::get_active();
  try{
    reader=UnityEngine::Texture2D::New_ctor(size,size,UnityEngine::TextureFormat::RGBA32,false);
    if(IsManagedAlive(reader)){
      UnityEngine::RenderTexture::set_active(texture);
      reader->ReadPixels(UnityEngine::Rect(0,0,static_cast<float>(size),static_cast<float>(size)),0,0,false);
      auto pixels=reader->GetPixels32();
      if(pixels&&pixels.size()>0){
        auto const& base=pixels[0];int changed=0;
        for(int i=0;i<pixels.size();i+=4){auto const& c=pixels[i];if(std::abs(int(c.r)-int(base.r))+std::abs(int(c.g)-int(base.g))+std::abs(int(c.b)-int(base.b))>18)++changed;if(changed>=4)break;}
        visible=changed>=4;
      }
    }
  }catch(...){/* Readback unsupported: retain the rendered image rather than forcing a fallback. */}
  UnityEngine::RenderTexture::set_active(previous);
  if(IsManagedAlive(reader))UnityEngine::Object::DestroyImmediate(reader);
  return visible;
}
UnityEngine::RenderTexture* RenderModelSnapshot(UnityEngine::GameObject* prefab,ModelPreviewJob const& job,bool& approximate){
  PreviewStage stage;stage.root=UnityEngine::GameObject::New_ctor(StringW("Vivify isolated preview"));
  stage.root->set_layer(31);auto* root=stage.root->get_transform().unsafePtr();root->set_position(UnityEngine::Vector3(0,-3000,0));
  std::vector<UnityEngine::Renderer*> renderers;int budget=512;
  CopyPreviewMeshes(prefab->get_transform().unsafePtr(),root,renderers,stage,budget,0,true);
  if(renderers.empty())return nullptr;
  root->set_localEulerAngles(UnityEngine::Vector3(job.saber?75.f:15.f,job.yaw,0));
  // Match the gameplay _Color property block without mutating any shared asset.
  auto* block=UnityEngine::MaterialPropertyBlock::New_ctor();
  block->SetColor(StringW("_Color"),job.side==0?UnityEngine::Color(1.f,.12f,.18f,1.f):UnityEngine::Color(.12f,.55f,1.f,1.f));
  for(auto* r:renderers)r->SetPropertyBlock(block);
  float lo[3]={INFINITY,INFINITY,INFINITY},hi[3]={-INFINITY,-INFINITY,-INFINITY};
  for(auto* r:renderers){auto b=r->get_bounds();auto c=b.get_center(),e=b.get_extents();float a[3]={c.x,c.y,c.z},v[3]={e.x,e.y,e.z};for(int i=0;i<3;i++){if(!std::isfinite(a[i])||!std::isfinite(v[i]))return nullptr;lo[i]=std::min(lo[i],a[i]-v[i]);hi[i]=std::max(hi[i],a[i]+v[i]);}}
  float extent=std::max({hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2]});if(!std::isfinite(extent)||extent<.0001f||extent>1000.f)return nullptr;
  stage.cameraObject=UnityEngine::GameObject::New_ctor(StringW("Vivify preview camera"));auto* camera=stage.cameraObject->AddComponent<UnityEngine::Camera*>();camera->set_enabled(false);
  camera->set_stereoTargetEye(UnityEngine::StereoTargetEyeMask::None);camera->set_cullingMask(static_cast<int32_t>(0x80000000u));camera->set_clearFlags(UnityEngine::CameraClearFlags::SolidColor);camera->set_backgroundColor(UnityEngine::Color(.105f,.13f,.19f,1.f));
  camera->set_orthographic(true);camera->set_orthographicSize(std::max(.01f,extent*.66f));camera->set_aspect(1.f);camera->set_nearClipPlane(.01f);camera->set_farClipPlane(extent*4.f+10.f);
  stage.cameraObject->get_transform()->set_position(UnityEngine::Vector3((lo[0]+hi[0])*.5f,(lo[1]+hi[1])*.5f,lo[2]-extent-1.f));
  stage.texture=UnityEngine::RenderTexture::New_ctor(job.size,job.size,24);if(!IsManagedAlive(stage.texture)||!stage.texture->Create())return nullptr;
  stage.previousActive=UnityEngine::RenderTexture::get_active().unsafePtr();stage.activeCaptured=true;
  camera->set_targetTexture(stage.texture);camera->Render();
  if(!PreviewHasForeground(stage.texture,job.size)){
    bool replaced=false;
    for(auto* renderer:renderers)if(IsManagedAlive(renderer)){
      auto old=renderer->get_sharedMaterials();if(!old||old.size()==0)continue;
      ArrayW<UnityEngine::Material*> mats(static_cast<il2cpp_array_size_t>(old.size()));bool ok=true;
      for(int i=0;i<old.size();++i){auto* mat=PreviewFallbackMaterial(old[i].unsafePtr(),stage);if(!IsManagedAlive(mat)){ok=false;break;}mats[i]=mat;}
      if(ok){renderer->set_sharedMaterials(mats);replaced=true;}
    }
    if(replaced)camera->Render();
    if(!PreviewHasForeground(stage.texture,job.size)){camera->set_targetTexture(nullptr);return nullptr;}
  }
  camera->set_targetTexture(nullptr);approximate=stage.approximate;
  auto* result=stage.texture;stage.texture=nullptr;return result;
}
}
void RequestPersonalModelPreview(std::string folder,std::string asset,bool saber,int side,int size,float yaw,
    std::function<void(UnityEngine::RenderTexture*,std::string)> done){
  if(folder.empty()||asset.empty()||!done)return;
  if(gModelPreviewJobs.size()>=8){done(nullptr,"Preview temporarily unavailable: queue busy");return;}
  gModelPreviewJobs.push_back({std::move(folder),std::move(asset),saber,side,std::clamp(size,128,512),yaw,std::move(done)});
}
void CancelPersonalModelPreviews(){gModelPreviewJobs.clear();}
void RetryPersonalModelPreviews(){gFailedPreviewConversions.clear();Runtime::Instance().RequestPersonalPreparationRetry();}
// Returns true when the preview worker owns this menu tick. Conversions use
// a separate mono-only, namespaced cache; never overwrite a gameplay bundle.
bool Runtime::PollPersonalModelPreviews(){
  if(gModelPreviewJobs.empty())return false;
  if(_personalPreparationPending||gPreviewConversionPending||gBulkConversionRunning.load()||gCleanSlateRunning.load()||gRedownloadRunning.load())return false;
  auto const& job=gModelPreviewJobs.front();
  std::string native=PersonalAndroidBundle(job.folder),pc=native.empty()?ResolvePcBundlePath(job.folder):std::string();
  std::string source=native.empty()?pc:native,path;
  if(!source.empty()){
    DetectMultiviewKeyword();ReplayVariantScope normal(false);
    auto monoPath=ConvertedBundlePath(source,false)+".modelpreview2.vivify";
    auto failure=gFailedPreviewConversions.find(monoPath);
    if(failure==gFailedPreviewConversions.end()||std::chrono::steady_clock::now()-failure->second>std::chrono::seconds(30)){
      if(!CachedConversionIsCurrent(monoPath)){
        gPreviewConversionPending=true;gPersonalConversionRunning.store(true);
        try{std::thread([native,pc,monoPath](){bool ok=false;try{
          ReplayVariantScope normal(false);DestClaim claim(monoPath);
          std::error_code ec;if(!PackedCache::Logical(monoPath))std::filesystem::create_directories(std::filesystem::path(monoPath).parent_path(),ec);
          if(CachedConversionIsCurrent(monoPath))ok=true;
          else if(!native.empty())ok=BundleConvert::IsolateModelBundle(native,monoPath).ok();
          else if(!pc.empty()&&GetConvertPcBundlesOnDevice()&&GetTranslateShadersOnConversion()){
            auto staging=monoPath+".staging";
            BundleConvert::ShaderConversionOptions options;options.singleViewOnly=true;options.renameArchiveFiles=true;options.namespaceSingleViewShaders=true;options.skipQuestUnusedVariants=true;
            auto converted=BundleConvert::ConvertShadersToGles(pc,staging,options);
            if(converted.status==BundleConvert::Status::Success)ok=BundleConvert::IsolateModelBundle(staging,monoPath).ok();
            PackedCache::Remove(staging,ec);
          }
          if(ok)MarkConversionCurrent(monoPath);
        }catch(...){}BSML::MainThreadScheduler::Schedule([monoPath,ok](){gPreviewConversionPending=false;gPersonalConversionRunning.store(false);if(!ok)gFailedPreviewConversions[monoPath]=std::chrono::steady_clock::now();});}).detach();}
        catch(...){gPreviewConversionPending=false;gPersonalConversionRunning.store(false);gFailedPreviewConversions[monoPath]=std::chrono::steady_clock::now();}return true;
      }
      path=monoPath;
    }
  }
  auto request=std::move(gModelPreviewJobs.front());gModelPreviewJobs.pop_front();
  if(path.empty()){
    request.done(nullptr,source.empty()?"Preview unavailable: no source bundle":"Preview temporarily unavailable: conversion failed");return true;
  }
  // Independent preview-only crash marker. Never mark a working gameplay
  // conversion as crashed because an offscreen camera failed to render it.
  auto guardPath=path+".previewloading";
  if(FileExists(guardPath)){request.done(nullptr,"Preview blocked after interrupted load");return true;}
  {if(!PackedCache::WriteText(guardPath,"model preview\n")){request.done(nullptr,"Preview cache unavailable");return true;}}
  UnityEngine::AssetBundle* bundle=nullptr;UnityEngine::RenderTexture* image=nullptr;
  std::string status="Preview unavailable: prefab has no supported static mesh";
  std::vector<std::pair<UnityEngine::Texture*,UnityEngine::Texture*>> previewTextures;
  try{
    bundle=PackedUnity::Load(path).unsafePtr();
    if(IsAlive(bundle)){
      auto* asset=bundle->LoadAsset(StringW(request.asset)).unsafePtr();
      auto* prefab=il2cpp_utils::try_cast<UnityEngine::GameObject>(asset).value_or(nullptr);
      if(IsAlive(prefab)){
        if(native.empty())for(auto* renderer:prefab->GetComponentsInChildren<UnityEngine::Renderer*>(true))if(IsAlive(renderer))for(auto material:renderer->get_sharedMaterials())
          DecodePersonalMaterialTextures(material.unsafePtr(),previewTextures);
        bool approximate=false;image=RenderModelSnapshot(prefab,request,approximate);
        if(IsAlive(image))status=approximate?"Mesh preview (simplified shading)":"";
      }else status="Preview unavailable: asset not found";
    }else status="Preview temporarily unavailable: bundle could not load";
  }catch(...){status="Preview failed safely";}
  if(IsAlive(bundle)){try{bundle->Unload(true);}catch(...){}}
  ReleasePersonalDecodedTextures(previewTextures);
  {std::error_code ec;PackedCache::Remove(guardPath,ec);}
  request.done(image,status);return true;
}

std::array<std::string,4> Runtime::EffectivePersonalModelSelections() const {
  return {};
}
void Runtime::FinishRsihPreparation(){
  if(_rsihPlayBlocked){_rsihPlayBlocked=false;SongCore::API::PlayButton::EnablePlayButton("VivifyRSIH");}
}
void Runtime::DecodePersonalMaterialTextures(UnityEngine::Material* material,std::vector<std::pair<UnityEngine::Texture*,UnityEngine::Texture*>>& owned){
  if(!IsAlive(material))return;
  auto names=material->GetPropertyNames(UnityEngine::MaterialPropertyType::Texture);
  if(!names)return;
  for(auto name:names){
    if(!name)continue;auto* source=material->GetTexture(name).unsafePtr();if(!IsAlive(source))continue;
    // Avoid re-decoding a texture already created by this owner.
    if(std::any_of(owned.begin(),owned.end(),[&](auto const& x){return x.second==source&&x.second!=x.first;}))continue;
    bool first=!_decodedTextures.contains(source);
    auto* decoded=ResolveUsableTexture(source,false);
    if(first)owned.emplace_back(source,decoded);
    if(IsAlive(decoded)&&decoded!=source)material->SetTexture(name,decoded);
  }
}
void Runtime::ReleasePersonalDecodedTextures(std::vector<std::pair<UnityEngine::Texture*,UnityEngine::Texture*>>& owned){
  for(auto const& [source,decoded]:owned){_decodedTextures.erase(source);if(decoded!=source&&IsAlive(decoded))UnityEngine::Object::Destroy(decoded);}
  owned.clear();
}
void Runtime::PinPersonalAsset(UnityEngine::Object* asset){
  if(!IsAlive(asset))return;
  _personalAssetRoots.emplace_back(asset);
  asset->set_hideFlags(UnityEngine::HideFlags(asset->get_hideFlags().value__ | UnityEngine::HideFlags::DontUnloadUnusedAsset.value__));
}
void Runtime::BeginPersonalPreparationGate(){
  if(_personalPlayBlocked||_selectedLevelPath.empty()||kLiteBuild)return;
  _personalPlayBlocked=true;_personalPlayDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(45);
  SongCore::API::PlayButton::DisablePlayButton("VivifyPersonalModels","Preparing selected custom models...");
}
void Runtime::FinishPersonalPreparationGate(){
  if(!_personalPlayBlocked)return;
  _personalPlayBlocked=false;SongCore::API::PlayButton::EnablePlayButton("VivifyPersonalModels");
}
UnityEngine::Texture* Runtime::PreparePersonalReflectionCube(std::string const& sourcePath,UnityEngine::Texture* source){
  if(auto found=_personalDecodedReflectionCubes.find(sourcePath);found!=_personalDecodedReflectionCubes.end()) {
    if(IsAlive(found->second))return found->second;
    _personalLinearReflectionCubes.erase(found->second);_personalDecodedReflectionCubes.erase(found);
  }
  auto* original=IsAlive(source)?il2cpp_utils::try_cast<UnityEngine::Cubemap>(source).value_or(nullptr):nullptr;
  auto supportedOriginal=[&]()->UnityEngine::Texture* {
    return IsAlive(original)&&UnityEngine::SystemInfo::SupportsTextureFormat(original->get_format())?source:nullptr;
  };
  // A validated authored PC cubemap can be extracted directly from the raw
  // bundle, without loading its shaders or relying on Unity's BC6H fallback.
  // Other native cubemaps keep the existing supported-format path.
  if(IsAlive(original)&&ToStdString(original->get_name())!="CloudedSunGlow4k")return supportedOriginal();
  auto raw=BundleConvert::ExtractAuthoredBc6hCube(sourcePath,"CloudedSunGlow4k");
  if(raw.bytes.empty())return supportedOriginal();
  UnityEngine::Cubemap* cube=nullptr;
  try{
    if(!UnityEngine::SystemInfo::SupportsTextureFormat(UnityEngine::TextureFormat::RGBAHalf))return nullptr;
    cube=UnityEngine::Cubemap::New_ctor(raw.width,UnityEngine::TextureFormat::RGBAHalf,raw.mipCount);
    if(!IsAlive(cube))return nullptr;
    size_t offset=0;std::vector<float> pixels;
    for(int face=0;face<6;++face){int w=raw.width;
      for(int mip=0;mip<raw.mipCount;++mip){
        auto count=TextureDecode::CompressedSize(TextureDecode::Format::BC6H,w,w);
        if(offset>raw.bytes.size()||count>raw.bytes.size()-offset||!TextureDecode::DecodeBc6hHdrMip(raw.bytes.data()+offset,count,w,w,pixels))throw std::runtime_error("invalid HDR face data");
        auto colors=ArrayW<UnityEngine::Color,Array<UnityEngine::Color>*>(static_cast<il2cpp_array_size_t>(size_t(w)*w));
        for(size_t i=0;i<colors.size();++i)colors[i]=UnityEngine::Color(pixels[i*4],pixels[i*4+1],pixels[i*4+2],1.f);
        cube->SetPixels(colors,UnityEngine::CubemapFace(face),mip);offset+=count;w=std::max(1,w/2);
      }
    }
    if(offset!=raw.bytes.size())throw std::runtime_error("incomplete HDR cube");
    cube->Apply(false,true);cube->set_name(u"Vivify portable CloudedSunGlow4k HDR");
    _personalDecodedReflectionCubes[sourcePath]=cube;_personalLinearReflectionCubes.insert(cube);PinPersonalAsset(cube);
    (void)0;
    return cube;
  }catch(...){if(IsAlive(cube))UnityEngine::Object::Destroy(cube);(void)0;return nullptr;}
}

void Runtime::ReleasePersonalModels(){
  // Called in menu after gameplay scene retirement, not while live renderers refer to the assets.
  if(_personalModelSession)return;
  _personalRsihReady=false;_personalAssignments.clear();_personalAssets.clear();_personalReflectionCubes.clear();
  for(auto const& [path,cube]:_personalDecodedReflectionCubes)if(IsAlive(cube))UnityEngine::Object::Destroy(cube);
  _personalDecodedReflectionCubes.clear();_personalLinearReflectionCubes.clear();
  for(auto* bundle:_personalBundles)if(IsAlive(bundle))bundle->Unload(true);
  _personalBundles.clear();_personalBundlePaths.clear();ReleasePersonalDecodedTextures(_personalDecodedTextures);_personalAssetRoots.clear();_personalLoadAttempted=false;
}

void Runtime::PollPersonalModels(bool inMenu){
  if(kLiteBuild||!inMenu||_personalModelSession||_currentBeatmapData||_isResetting)return;
  if(_personalPlayBlocked&&std::chrono::steady_clock::now()>=_personalPlayDeadline){
    FinishPersonalPreparationGate();(void)0;
  }
  if(_rsihPlayBlocked&&std::chrono::steady_clock::now()>=_rsihPreparationDeadline){
    FinishRsihPreparation();(void)0;
  }
  if(_personalReloadAfterScene){
    _personalReloadAfterScene=false;ReleasePersonalModels();_personalRetryAt={};_personalLoadRetries=0;
    if(!_personalPrepared.empty())BeginPersonalPreparationGate();
    (void)0;
  }
  if(gPreviewConversionPending)return;
  auto selected=EffectivePersonalModelSelections();bool const rsih=Models::IsRsihRequest(selected);
  // When entering either Transmission, prioritize the required kit over
  // optional menu snapshots. No additional conversion runs in gameplay.
  if(_personalPreparationPending)return;
  if(_personalRetryRequested){_personalRetryRequested=false;if(std::any_of(selected.begin(),selected.end(),[](auto const& s){return !s.empty();}))_personalRequested={};}
  if(selected!=_personalRequested){
    ReleasePersonalModels();_personalPrepared.clear();_personalRequested=selected;_personalLoadRetries=0;_personalRetryAt={};
    _personalStatus="Preparing equipped models (converting or isolating source bundles)...";
    if(std::all_of(selected.begin(),selected.end(),[](auto const& s){return s.empty();})){_personalStatus="No personal models selected";FinishPersonalPreparationGate();return;}
    if(gBulkConversionRunning.load()||gCleanSlateRunning.load()||gRedownloadRunning.load()){
      _personalRequested={};_personalStatus="Waiting for map maintenance";return;
    }
    auto roots=ListPersonalModelSources();
    BeginPersonalPreparationGate();DetectMultiviewKeyword();_personalPreparationPending=true;gPersonalConversionRunning.store(true);
    try {
      std::thread([selected,roots=std::move(roots)](){
        std::vector<PreparedModel> prepared;int failed=0;
        auto prepare=[&](Models::Choice choice,int slot)->std::optional<PreparedModel>{
          auto native=PersonalAndroidBundle(choice.folder);
          if(!native.empty()){
            auto isolated=IsolatedPersonalBundle(native,false);
            if(!isolated.empty())return PreparedModel{std::move(choice),slot,std::move(isolated),false};
          }
          std::string path;bool converted=true;
          {
            ReplayVariantScope normal(false);
            auto pc=ResolvePcBundlePath(choice.folder);
            if(pc.empty()||!GetConvertPcBundlesOnDevice()||!GetTranslateShadersOnConversion())return {};
            path=ConvertedBundlePath(pc,false);
            if(!CachedConversionIsCurrent(path)){
              std::error_code ec;if(!PackedCache::Logical(path))std::filesystem::create_directories(std::filesystem::path(path).parent_path(),ec);
              auto result=RunBundleConversion(pc,path);if(result.status!=BundleConvert::Status::Success)return {};
            }
            if(!CachedConversionIsCurrent(path)||TranslationCrashedBefore(path))return {};
          }
          path=IsolatedPersonalBundle(path,false);
          if(path.empty())return {};
          return PreparedModel{std::move(choice),slot,std::move(path),converted};
        };
        if(Models::IsRsihRequest(selected)){
          // One of These Mornings is the canonical small donor. If absent or
          // unusable, prefer a native bundle from the remaining verified pack.
          try{
            std::vector<std::pair<std::string,bool>> candidates;
            for(auto const& folder:roots)if(Models::RsihDonorRank(folder)>=0)candidates.emplace_back(folder,!PersonalAndroidBundle(folder).empty());
            std::sort(candidates.begin(),candidates.end(),[](auto const& a,auto const& b){
              auto ar=Models::RsihDonorRank(a.first),br=Models::RsihDonorRank(b.first);
              if((ar==0)!=(br==0))return ar==0;
              if(a.second!=b.second)return a.second>b.second;
              return ar<br;});
            for(auto const& [folder,native]:candidates){
              if(gSongPlaying.load())break;
              for(auto const& c:Models::Scan(folder))if(Models::CompleteRsihKit(c)){
                auto item=prepare(c,1);if(!item)continue;auto right=*item;right.slot=2;
                prepared.push_back(std::move(*item));prepared.push_back(std::move(right));break;
              }
              if(!prepared.empty())break;
            }
          }catch(...){}
          if(prepared.empty())failed=2;
        }else for(int slot=0;slot<4;slot++){
          if(selected[slot].empty())continue;
          try{
            auto split=selected[slot].find('\n');
            if(split==std::string::npos||std::find(roots.begin(),roots.end(),selected[slot].substr(0,split))==roots.end()){failed++;continue;}
            auto choice=Models::Resolve(selected[slot],slot);if(!choice){failed++;continue;}
            std::optional<PreparedModel> item;
            if(Models::CompleteRsihKit(*choice)){
              std::vector<std::string> donors;for(auto const& folder:roots)if(Models::RsihDonorRank(folder)>=0)donors.push_back(folder);
              std::sort(donors.begin(),donors.end(),[](auto const& a,auto const& b){auto ar=Models::RsihDonorRank(a),br=Models::RsihDonorRank(b);if((ar==0)!=(br==0))return ar==0;bool an=!PersonalAndroidBundle(a).empty(),bn=!PersonalAndroidBundle(b).empty();if(an!=bn)return an>bn;return ar<br;});
              for(auto const& donor:donors){for(auto const& kit:Models::Scan(donor))if(Models::CompleteRsihKit(kit)){item=prepare(kit,slot);if(item)break;}if(item)break;}
            }else item=prepare(std::move(*choice),slot);
            if(!item){failed++;continue;}
            prepared.push_back(std::move(*item));
          }catch(...){failed++;}
        }
        // The You donor has no baked cube. Only its reflective/glass models
        // need the optional portable fallback. Leave the passing Wasteland
        // model path alone and never convert another map just to get a cube.
        std::string reflectionRaw,reflectionFallback;
        auto needsYouCube=[](auto const& item){return LegacyMaps::Key(item.choice.folder)=="bs:43a1f" &&
          std::any_of(item.choice.specs.begin(),item.choice.specs.end(),[](auto const& spec){return spec.asset.find("reflectivenote")!=std::string::npos||spec.asset.find("glassnote")!=std::string::npos;});};
        if(std::any_of(prepared.begin(),prepared.end(),needsYouCube))try {
          for(auto const& folder:roots)if(LegacyMaps::Key(folder)=="bs:4589a"){
            if(gSongPlaying.load())break;
            auto pc=ResolvePcBundlePath(folder);
            if(!pc.empty()&&!BundleConvert::ExtractAuthoredBc6hCube(pc,"CloudedSunGlow4k").bytes.empty())reflectionRaw=pc;
            auto path=PersonalAndroidBundle(folder);
            if(path.empty()&&!pc.empty()){ReplayVariantScope normal(false);auto cached=ConvertedBundlePath(pc,false);if(CachedConversionIsCurrent(cached))path=cached;}
            if(!path.empty())reflectionFallback=IsolatedPersonalBundle(path,false);
            if(!reflectionRaw.empty()||!reflectionFallback.empty())break;
          }
          for(auto& item:prepared)if(needsYouCube(item)){item.reflectionRawPath=reflectionRaw;item.reflectionFallbackPath=reflectionFallback;}
          if(reflectionRaw.empty()&&reflectionFallback.empty())(void)0;
        }catch(...){}
        BSML::MainThreadScheduler::Schedule([selected,prepared=std::move(prepared),failed]() mutable {
          auto& r=Runtime::Instance();r._personalPreparationPending=false;gPersonalConversionRunning.store(false);
          if(r.EffectivePersonalModelSelections()!=selected){r._personalRequested={};return;}
          r._personalPrepared=std::move(prepared);r._personalLoadAttempted=false;
          if(Models::IsRsihRequest(selected)){
            r._personalStatus=r._personalPrepared.empty()?"RSIH donor unavailable; original sabers retained":"Shared RSIH saber prepared";
            if(r._personalPrepared.empty())r.FinishRsihPreparation();
          }else r._personalStatus=std::to_string(r._personalPrepared.size())+" model slots prepared"+(failed?"; "+std::to_string(failed)+" source preparation failed":"")+". Loading equipped assets...";
        });
      }).detach();
    } catch(...) {_personalPreparationPending=false;gPersonalConversionRunning.store(false);_personalStatus="Could not start model preparation";FinishPersonalPreparationGate();if(rsih)FinishRsihPreparation();}
    return;
  }
  if(_personalPreparationPending)return;
  if(_personalLoadAttempted&&_personalRetryAt!=std::chrono::steady_clock::time_point{}&&std::chrono::steady_clock::now()>=_personalRetryAt){
    ReleasePersonalModels();_personalRetryAt={};
  }
  if(_personalPrepared.empty()||_personalLoadAttempted){
    if(_personalRetryAt==std::chrono::steady_clock::time_point{}){FinishPersonalPreparationGate();if(rsih)FinishRsihPreparation();}
    PollPersonalModelPreviews();return;
  }
  _personalLoadAttempted=true;
  _personalStatus="Loading equipped model assets...";
  // Personal archives are isolated; do not unload the selected map or its cameras.
  bool loadFailed=false;
  std::map<std::string,UnityEngine::AssetBundle*> loaded;
  auto supported=[this](UnityEngine::Material* m,bool converted){
    if(!IsAlive(m))return false;auto* shader=m->get_shader().unsafePtr();if(!IsAlive(shader)||!shader->get_isSupported()||m->get_passCount()<=0)return false;
    auto name=ToStdString(shader->get_name());if(name.empty()||name=="Hidden/InternalErrorShader")return false;
    if(converted){if(m->get_enableInstancing())m->set_enableInstancing(false);ApplyStereoKeywords(m);DecodePersonalMaterialTextures(m,_personalDecodedTextures);}return true;
  };
  int validSlots=0;
  std::set<std::string> rsihGuards;
  for(auto const& item:_personalPrepared){
    try{
      auto& bundle=loaded[item.path];
      if(!bundle){
        if(!rsihGuards.contains(item.path)){
          auto guard=item.path+".personalloading";if(FileExists(guard)){(void)0;continue;}
          if(!PackedCache::WriteText(guard,"Personal model load\n"))continue;rsihGuards.insert(item.path);
        }
        bundle=PackedUnity::Load(item.path).unsafePtr();
        if(!IsAlive(bundle)){loadFailed=true;(void)0;continue;}_personalBundles.push_back(bundle);_personalAssetRoots.emplace_back(static_cast<UnityEngine::Object*>(bundle));_personalBundlePaths[item.path]=bundle;
      }
      if(!IsAlive(bundle))continue;
      bool usable=false;
      for(auto const& spec:item.choice.specs){
        if(!Models::IsNoteSlot(item.slot)&&spec.side!=item.choice.SaberSourceFor(item.slot-1))continue;
        // Bombs have no color side. Prefer A's authored bomb, otherwise B's.
        if(spec.object=="bombNotes"&&std::any_of(_personalAssignments.begin(),_personalAssignments.end(),[&](auto const& a){return a.objectType=="bombNotes"&&a.kind==(spec.kind=="debris"?AssignedPrefabKind::Debris:AssignedPrefabKind::Object);}))continue;
        auto key="__vivify_personal/"+std::to_string(item.slot)+"/"+NormalizeAssetKey(spec.asset);
        auto* object=bundle->LoadAsset(StringW(spec.asset)).unsafePtr();
        if(!IsAlive(object)){(void)0;continue;}
        bool ok=false;
        if(spec.kind=="trail"){
          auto* m=il2cpp_utils::try_cast<UnityEngine::Material>(object).value_or(nullptr);ok=supported(m,item.converted);
        }else{
          auto* prefab=il2cpp_utils::try_cast<UnityEngine::GameObject>(object).value_or(nullptr);
          if(IsAlive(prefab)){
            auto renderers=prefab->GetComponentsInChildren<UnityEngine::Renderer*>(true);ok=renderers && renderers.size()>0;
            // Reusable models must be local visual assets, not an entire camera/lighting rig.
            if(prefab->GetComponentsInChildren<UnityEngine::Camera*>(true).size()!=0||prefab->GetComponentsInChildren<UnityEngine::ReflectionProbe*>(true).size()!=0||prefab->GetComponentsInChildren<UnityEngine::Light*>(true).size()!=0)ok=false;
            bool drawable=false,invalid=false;
            for(auto* renderer:renderers){if(!IsAlive(renderer)||!renderer->get_enabled())continue;auto mats=renderer->get_sharedMaterials();if(!mats||mats.size()==0)continue;bool good=true;for(auto m:mats)if(!supported(m.unsafePtr(),item.converted)){
                good=false;(void)0;
              }
              drawable|=good;invalid|=!good;
            }
            ok=ok&&drawable&&!invalid;
            if(item.converted)for(auto* particle:prefab->GetComponentsInChildren<UnityEngine::ParticleSystemRenderer*>(true))if(IsAlive(particle)&&particle->get_enableGPUInstancing())particle->set_enableGPUInstancing(false);
          }
        }
        if(!ok){(void)0;continue;}
        _personalAssets[key]=object;PinPersonalAsset(object);
        // The Wasteland note prefab does not own its source reflection probe.
        // Load the authored cubemap reference without instantiating the rig.
        bool const borrowedYouCube=LegacyMaps::Key(item.choice.folder)=="bs:43a1f" && spec.kind!="trail" &&
            (spec.asset.find("reflectivenote")!=std::string::npos||spec.asset.find("glassnote")!=std::string::npos);
        if(borrowedYouCube&&!item.reflectionRawPath.empty())try{
          if(auto* cube=PreparePersonalReflectionCube(item.reflectionRawPath,nullptr);IsAlive(cube)){
            _personalReflectionCubes[key]=cube;PinPersonalAsset(cube);
            (void)0;
          }
        }catch(...){}
        if (spec.kind != "trail" && !_personalReflectionCubes.contains(key) && (LegacyMaps::Key(item.choice.folder) == "bs:4589a" ||
            (!item.reflectionFallbackPath.empty() && borrowedYouCube))) try {
          auto* reflectionBundle=bundle;
          if (!item.reflectionFallbackPath.empty()) {
            auto& fallback=loaded[item.reflectionFallbackPath];
            if (!IsAlive(fallback)) {
              auto guard=item.reflectionFallbackPath+".personalloading";
              if (!rsihGuards.contains(item.reflectionFallbackPath) && !FileExists(guard)) {
                if(PackedCache::WriteText(guard,"Personal reflection source load\n")){rsihGuards.insert(item.reflectionFallbackPath);
                  fallback=PackedUnity::Load(item.reflectionFallbackPath).unsafePtr();
                  if(IsAlive(fallback)){_personalBundles.push_back(fallback);_personalAssetRoots.emplace_back(static_cast<UnityEngine::Object*>(fallback));_personalBundlePaths[item.reflectionFallbackPath]=fallback;}}
              }
            }
            reflectionBundle=fallback;
          }
          if(IsAlive(reflectionBundle))for(auto name:reflectionBundle->GetAllAssetNames()){
            auto path=NormalizeAssetKey(ToStdString(name));
            if(path.find("cloudedsunglow4k")==std::string::npos)continue;
            auto* cube=il2cpp_utils::try_cast<UnityEngine::Cubemap>(reflectionBundle->LoadAsset(name).unsafePtr()).value_or(nullptr);
            if(IsAlive(cube)){_personalReflectionCubes[key]=cube;PinPersonalAsset(cube);break;}
          }
          auto* rigObject = IsAlive(reflectionBundle) ? reflectionBundle->LoadAsset(StringW("assets/scenes/castom object/reflection_probe.prefab")).unsafePtr() : nullptr;
          auto* rig = il2cpp_utils::try_cast<UnityEngine::GameObject>(rigObject).value_or(nullptr);
          if (!_personalReflectionCubes.contains(key) && IsAlive(rig)) for (auto* probe : rig->GetComponentsInChildren<UnityEngine::ReflectionProbe*>(true)) {
            if (!IsAlive(probe)) continue;
            auto* cube = il2cpp_utils::try_cast<UnityEngine::Cubemap>(probe->get_customBakedTexture().unsafePtr()).value_or(nullptr);
            if(!IsAlive(cube))cube=il2cpp_utils::try_cast<UnityEngine::Cubemap>(probe->get_bakedTexture().unsafePtr()).value_or(nullptr);
            if(!IsAlive(cube))cube=il2cpp_utils::try_cast<UnityEngine::Cubemap>(probe->get_texture().unsafePtr()).value_or(nullptr);
            if (IsAlive(cube)) {
              _personalReflectionCubes[key] = cube; PinPersonalAsset(cube);
              (void)0;
              break;
            }
          }
        } catch (...) {
          (void)0;
        }
        AssignedPrefabInfo info;info.asset=key;info.objectType=spec.object;
        info.personalChoiceKey=selected[item.slot];
        info.kind=spec.kind=="trail"?AssignedPrefabKind::Trail:spec.kind=="dot"?AssignedPrefabKind::AnyDirectionObject:spec.kind=="debris"?AssignedPrefabKind::Debris:AssignedPrefabKind::Object;
        if(!Models::IsNoteSlot(item.slot))info.saberType=item.slot-1;
        else if(spec.object!="bombNotes")info.personalNoteSide=Models::NoteSide(item.slot);
        if(spec.top){auto a=*spec.top;info.trailTopPos=UnityEngine::Vector3(a[0],a[1],a[2]);}if(spec.bottom){auto a=*spec.bottom;info.trailBottomPos=UnityEngine::Vector3(a[0],a[1],a[2]);}
        info.trailDuration=spec.duration;info.trailSamplingFrequency=spec.frequency;info.trailGranularity=spec.granularity;
        _personalAssignments.push_back(std::move(info));
        if((Models::IsNoteSlot(item.slot)&&spec.object=="colorNotes"&&(spec.kind=="object"||spec.kind=="dot"))||(!Models::IsNoteSlot(item.slot)&&spec.object=="saber"&&spec.kind=="object"))usable=true;
      }
      if(usable)validSlots++;
    }catch(...){(void)0;}
  }
  if(rsih){
    // Atomic kit: no partial model/trail replacement. All four records must
    // validate before the gameplay saber lookup may prefer them.
    _personalRsihReady=validSlots==2&&_personalAssignments.size()==4;
    if(!_personalRsihReady){ReleasePersonalModels();_personalLoadAttempted=true;}
    if(!_personalRsihReady&&loadFailed&&_personalLoadRetries<3){
      ++_personalLoadRetries;_personalRetryAt=std::chrono::steady_clock::now()+std::chrono::seconds(3);
      _personalStatus="Shared RSIH bundle busy; retrying ("+std::to_string(_personalLoadRetries)+"/3)";
    }else{
      _personalStatus=_personalRsihReady?"Shared RSIH saber ready for Transmission":"RSIH donor unavailable; original sabers retained";
      FinishRsihPreparation();
    }
    (void)0;
  }else if(loadFailed&&_personalLoadRetries<3){
    ++_personalLoadRetries;_personalRetryAt=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    _personalStatus="Some model bundles are busy; retrying automatically ("+std::to_string(_personalLoadRetries)+"/3)";
  }else _personalStatus=std::to_string(validSlots)+" of "+std::to_string(std::count_if(selected.begin(),selected.end(),[](auto const& x){return !x.empty();}))+" selected slots ready. "+(validSlots?"Map-authored models take priority; missing slots use stock.":"Stock models will be used; Refresh retries preparation.");
  for(auto const& path:rsihGuards){std::error_code ec;PackedCache::Remove(path+".personalloading",ec);}
  if(_personalRetryAt==std::chrono::steady_clock::time_point{})FinishPersonalPreparationGate();
  (void)0;
}

bool IsBulkPcBundleConversionRunning() {
  return gBulkConversionRunning.load() || gPersonalConversionRunning.load();
}

void StartBulkPcBundleConversion(std::function<void(BulkConversionProgress const&)> onProgress, bool force) {
  if (gRedownloadRunning.load() || gPersonalConversionRunning.load()) {
    if (onProgress) {
      BulkConversionProgress progress;
      progress.finished = true;
      progress.status = "Maps are redownloading; convert after that finishes";
      onProgress(progress);
    }
    return;
  }
  bool expected = false;
  if (!gBulkConversionRunning.compare_exchange_strong(expected, true)) {
    return;
  }

  DetectMultiviewKeyword();
  // SongCore's level roots are enumerated here, on the caller's (main) thread,
  // rather than inside the worker: a song refresh can rewrite them, and the
  // worker only needs the snapshot.
  auto levels = CollectCustomLevelDirectories();

  std::thread([onProgress = std::move(onProgress), levels = std::move(levels), force]() {
    // Background work: below the game's own threads.
    setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
    auto report = [&onProgress](BulkConversionProgress progress) {
      if (!onProgress) return;
      BSML::MainThreadScheduler::Schedule([onProgress, progress]() { onProgress(progress); });
    };

    BulkConversionProgress progress;
    try {
      progress.levelsTotal = static_cast<int>(levels.size());
      progress.status = std::string(force ? "Reconverting " : "Scanning ") +
                        std::to_string(progress.levelsTotal) + " level(s)...";
      report(progress);

      for (auto const& level : levels) {
        progress.levelsScanned++;
        std::string const levelPath = level.string();

        // Maps that already have an Android bundle need nothing.
        if (PackedCache::Exists(JoinPath(levelPath, std::string(kBundleFile)))) continue;

        std::string const source = ResolvePcBundlePath(levelPath);
        if (source.empty()) continue;

        std::string const dest = ConvertedBundlePath(source);
        // An explicit reconvert gives translation another go.
        if (force) {
          std::error_code ec;
          PackedCache::Remove(CrashedMarkerPath(dest), ec);
        }
        RecordInterruptedLoad(dest);
        if (PackedCache::Exists(dest)) {
          if (!force && CachedConversionIsCurrent(dest)) {
            progress.alreadyDone++;
            (void)0;
            continue;
          }
          if (!force) {
            (void)0;
          }
          // Forced, or cached by an older converter: drop the file so the
          // conversion actually re-runs.
          // ConvertToAndroid writes through a .part file and renames, so a
          // failure after this point leaves no cached bundle rather than a
          // truncated one -- the level falls back to being unconverted, which
          // is the state it would have been in anyway.
          std::error_code ec;
          PackedCache::Remove(dest, ec);
          if (ec) {
            progress.failed++;
            (void)0;
            continue;
          }
          (void)0;
        }

        if (gSongPlaying.load()) {
          progress.status = "Paused while a song plays...";
          report(progress);
          while (gSongPlaying.load()) std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        progress.status = level.filename().string();
        report(progress);

        auto const result = RunBundleConversion(source, dest);
        if (result.status == BundleConvert::Status::Success) {
          progress.converted++;
          (void)0;
        } else if (result.status == BundleConvert::Status::AlreadyAndroid) {
          progress.alreadyDone++;
        } else {
          progress.failed++;
          (void)0;
        }
        report(progress);
      }

      progress.status = "Converted " + std::to_string(progress.converted) + ", already done " +
                        std::to_string(progress.alreadyDone) + ", failed " + std::to_string(progress.failed);
      (void)0;
    } catch (std::exception const& ex) {
      progress.status = std::string("Conversion pass failed: ") + ex.what();
      (void)0;
    } catch (...) {
      progress.status = "Conversion pass failed";
      (void)0;
    }

    progress.finished = true;
    report(progress);
    gBulkConversionRunning.store(false);
  }).detach();
}


}
