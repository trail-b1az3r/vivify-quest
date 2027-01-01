#pragma once

#include <string>
#include <array>

// The lite build (CMake: VIVIFY_LITE=1, see .github/workflows/build.yml) keeps
// the feature set of 0.14.7: every setting and behaviour added after it is
// switched off and hidden. The full build keeps all of them.
#ifdef VIVIFY_LITE
inline constexpr bool kLiteBuild = true;
#else
inline constexpr bool kLiteBuild = false;
#endif
// paper2_scotland2 4.7.0's shared/backtrace.hpp calls std::ifstream but includes
// only <sstream>, and beatsaber-hook pulls that header in from
// config-utils.hpp -> utils-functions.h. libc++ used to leak <fstream> through
// <sstream>; under NDK 27 it no longer does, so the template is incomplete at
// the point of use and every translation unit that reaches beatsaber-hook fails
// to compile. Including it here, ahead of that chain, fixes all of them without
// editing a vendored header that restore-deps.py regenerates.
#include <fstream>
#include "scotland2/shared/modloader.h"
#include "beatsaber-hook/shared/config/config-utils.hpp"
#include "beatsaber-hook/shared/utils/hooking.hpp"
#include "beatsaber-hook/shared/utils/il2cpp-functions.hpp"
#include "beatsaber-hook/shared/utils/logging.hpp"
#include "paper2_scotland2/shared/logger.hpp"
#include "_config.hpp"
Configuration &getConfig();
bool GetMultipassRenderingEnabled();
bool GetDisableBeat0FilmgrainBlit();
bool GetDisableAllBlits();
bool GetDisableCreateCameraDepth();
bool GetDisableCustomNoteVisuals();
bool GetDisableVisualsInMultiplayer();
bool GetDisableVRCenterAdjust();
bool GetConvertPcBundlesOnDevice();
bool GetStandInShading();
// Whether the main camera renders _CameraDepthTexture while a Vivify map plays.
bool GetSceneDepthTexture();
bool GetTranslateShadersOnConversion();
// Whether the built-in AudioLink port (VivifyAudioLink) runs and publishes
// _AudioTexture.
bool GetAudioLinkEnabled();
// Whether SetRenderingSettings may turn on realtime shadows (off: the
// shadow* quality settings in it are ignored).
bool GetMapRealtimeShadows();
bool GetSingleViewMapCameras();
// Flushes the Vivify logs after every line until `seconds` from now, so a
// native crash in that window leaves its last step in the files (0.15.1).
// Replay render mode (0.14.9): converted maps get single-screen programs only,
// for replay and recording renderers. The headset draws none of them.
bool GetReplayRenderMode();
// Flushes the session and global logs to disk now.
bool GetReplayRenderModeSetting();
bool GetReplayModInstalled();
// "Use Windows Bundle For This Map", by song folder.
bool GetWindowsBundleForMap(std::string const& levelPath);
void SetWindowsBundleForMap(std::string const& levelPath, bool enabled);
// Experimental blit companion (0.14.10, opt-in from 0.14.11).
bool GetBlitScreenTextureFix();
// Compile converted maps' shaders in the menu before play (0.14.15).
bool GetPrepareShadersBeforePlaying();
// Draw geometry-shader effects without their geometry stage (opt-in, 0.14.17).
bool GetDrawGeometryShaderEffects();
// Fraction (0.25-1) of the eye resolution that map post-process effects render
// at (0.14.20); 1 renders them at full resolution, as before.
float GetEffectResolutionScale();
int GetEffectResolutionPercent();
// Culling (0.14.23): offscreen animators in a map's prefabs skip their update;
// the main camera draws nothing beyond GetFarCullingDistance() metres (0: off).
bool GetOffscreenCulling();
// Crash guard (0.14.24): whether interrupted loads of a converted bundle count
// toward its untranslated fallback.
bool GetCrashGuard();
int GetFarCullingDistance();
// Empty when the stand-in shader should be chosen automatically.
std::string GetStandInShaderName();
// Whether a map carrying the Vivify requirement still submits its score.
// Submission gates replay recording, so turning it off leaves no replay behind.
void EnsureConfigDefaults();
// Original standalone runtime configuration accessors retained for the
// user's animation/video/prefab code.
bool IsQuestXrRuntime();
bool GetQuestCompatibilityMode();
bool GetStaggerPrefabPrewarm();
float GetImmediatePrefabPrewarmSeconds();
float GetPrefabPrewarmLeadSeconds();
int GetPrefabsPerFrame();

bool GetEstimatedLook();
int GetVivifyFoveationLevel();
int GetNoteDrawDistance();
int GetFieldOfViewPercent();
bool GetGeometryRightEyeCopy();
bool GetGeometryEffectsBothEyes();
bool GetExperimentalSeparateEye();
bool GetSeparateEyeForMap(std::string const& path);
void SetAutomaticGeometryDonorMap(std::string const& path, bool needed);
bool GetLegacyCompatibilityForMap(std::string const& path);
bool GetLegacyPerEyeCompatibility();
bool GetUniformTriangleTessellation();
bool GetSeparateEyeFollowsEffectResolution();
bool GetAllowMapBloomRequests();
std::array<std::string,4> GetPersonalModelSelections();
std::array<std::string,4> GetPersonalModelSelectionsForMap(std::string const& path);
bool HasPersonalModelOverride(std::string const& path);
bool GetPersonalStockArrow(std::string const& choice);
bool GetPersonalDisableAnimations(std::string const& choice);
void TickPersonalModelMenu(bool inMenu);
bool GetGameMirrors();
bool GetWindowsBundleAllMaps();
bool GetSeparateEyeKeepSceneDepth();
namespace Vivify { bool MapAllowsImmutableMaterialFeatures(std::string const&); }
