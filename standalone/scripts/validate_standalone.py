#!/usr/bin/env python3
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]

def text(rel):
    return (ROOT / rel).read_text(errors='replace')

def require(cond, message):
    if not cond:
        print(f'FAIL: {message}', file=sys.stderr)
        raise SystemExit(1)
    print(f'PASS: {message}')

obj = text('src/VivifyObjectPrefabs.cpp')
comp = text('src/VivifyComponents.cpp')
hooks = text('src/VivifyHooks.cpp')
core = text('src/VivifyCore.cpp')
perf = text('include/VivifyQuestPerformance.hpp')
post = text('src/VivifyPostProcessing.cpp')
main = text('src/main.cpp')

# No old one-root saber field/call remains.
require('target.parent' not in obj, 'no stale ActiveSaberVisual::parent call sites')
require('replacementParent' in obj and 'visualRoot' in obj,
        'saber replacement and original/custom visual roots are separated')
require('RefreshSaberRoots' in obj,
        'saber roots are refreshed after external custom-saber hierarchy rebuilds')
require('frame + 8' in obj and 'frame + 300' in obj,
        'Quest saber replacement waits for custom-saber construction and retries')
require('preexistingSaberRenderers' in obj and 'GetComponentsInChildren<UnityEngine::Renderer*>(true)' in obj,
        'non-additive Vivify saber snapshots sibling custom-saber renderers')
require('DisableOriginalRenderers(std::vector<UnityEngine::Renderer*> const& renderers' in obj and
        'DisableOriginalRenderers(std::vector<UnityEngine::Renderer*> const& renderers' in text('include/VivifyRuntimeInternal.hpp'),
        'snapshot vector has a matching DisableOriginalRenderers overload')
require('hideOriginalTrails' in obj and 'OwnsSaberTrail(trail)' in obj,
        'trail-only replacement hides external trails without claiming their lifecycle')

# CustomModels 1.2.1 collision + geometry safety.
require('VivifyTrailRendererPrefab' in comp,
        'Vivify trail clone avoids CustomModels Trail(Clone) Awake name hook')
require('OffsetBladeMovementData::get_lastAddedData' in comp and 'OffsetBladeMovementData::get_prevAddedData' in comp and
        'TransformVector(_topPos)' in comp and 'AddNewData' not in comp,
        'direct original saber movement adapter replaces synthetic history')
require('GetPropertyBlock(block)' in comp and 'SetPropertyBlock(block)' in comp,
        'trail color update merges existing MaterialPropertyBlock state')
require('VivifyOwnsSaberTrailLifecycle' in hooks and 'VivifyOwnsSaberTrailRendererLifecycle' in hooks,
        'SaberTrail enable/disable hooks are ownership scoped')

# Aether/practice regression: short callback-clock duplicates are tolerated,
# while sustained practice pre-roll stalls freeze the exact catch-up pose.
require('ClockGatedSyncRate' in perf and 'consecutiveStallFrames' in perf and
        'stallThresholdFrames = 4' in perf,
        'prefab sync distinguishes short Quest scheduler duplicates from sustained song-clock stalls')
require('_syncClockStallFrames' in core and '_syncClockHasAdvanced' in core and
        'ClockGatedSyncRate(' in core,
        'runtime carries song-clock stall state across synchronized prefab updates')
require('SongDeltaSyncRate' in perf and 'songDelta / frameDeltaTime' in perf and
        'UnityEngine::Time::get_deltaTime()' in core and 'SongDeltaSyncRate(' in core,
        'prefab Animator/legacy Animation rate follows desktop song-delta/frame-delta semantics')
require('animators[i]->set_speed(initialSyncSpeed);' in core and
        'SetParticleClockSuppressed(syncedParticle, initialSyncSpeed <= 0.0f);' in core,
        'practice catch-up pose is frozen immediately until the authoritative song clock advances')
require('struct SyncedParticleSystem' in text('include/VivifyTypes.hpp') and
        'authoredSimulationSpeed' in core and 'clockSuppressed' in core and
        'main.set_simulationSpeed(speed);' not in core,
        'particle clock gating preserves Animator-authored simulationSpeed curves')
require('NotePrefabTimelineStart' not in obj and 'noteTimelineStart' not in obj and
        'InstantiateReplacementPrefab(*info, replacementParent, replacement);' in obj,
        'note replacements never feed beat-domain NoteFloorMovement time into second-domain prefab sync')
require('AnimatorCullingMode::AlwaysAnimate' in core,
        'Vivify synced prefabs keep authored animation running when renderer visibility changes')

# R125F: stock video replacement. Old proxy assertions deliberately retired.
asset_source = text('src/VivifyAssets.cpp')
runtime_header = text('include/VivifyRuntimeInternal.hpp')
types = text('include/VivifyTypes.hpp')
video = text('include/VivifyStockVideo.hpp')
require(all(x not in core+asset_source+types for x in ('VivifyVideoDecoder','BundleVideoWarmup','ExtractSingleVideoMp4','set_targetTexture','BindSharedVideoFollowerOutput') if x!='set_targetTexture'), 'old video routes absent')
require('StockVideo::Attach' in core and 'StockVideo::Tick' in core and 'StockVideo::Dispose' in core, 'authored player lifecycle connected')
require(all(x in video for x in ('add_prepareCompleted','add_seekCompleted','add_errorReceived','remove_prepareCompleted','remove_seekCompleted','remove_errorReceived')), 'stock video callbacks attach and detach')
require(all(x not in video for x in ('set_source','set_url','set_renderMode','set_targetTexture','Graphics::Blit')), 'stock video never rewrites authored output')
require('TickPooled' in video and 'std::fmod' in video and 'v.prepareAttempts>=3' in video and 'RetryPrepare(v,now)' in video, 'pooled and environment synchronization present')

# Startup/callback/lifecycle hardening.
manifest = text('mod.json')
qpm = text('qpm.json')
events = text('src/VivifyEvents.cpp')
require('cjdResult != CLoadResultEnum::MatchType_Loaded' in core and
        'tracksResult != CLoadResultEnum::MatchType_Loaded' in core and
        'if (!Runtime::Instance().LateLoad())' in hooks,
        'Vivify fails closed when required late-mod dependencies did not initialize')
require('Runtime::Instance().HandleCustomEvent(callbackController, customEventData);' in core and
        'Runtime::Instance().HandleLevelSelected(event);' in core and
        'Vivify::LateLoad();' in main,
        'native mod callback boundaries contain recoverable C++ exceptions')
require('prepareThrough = std::max(prepareThrough, currentSongTime)' in events and
        'ResetRuntime(ResetMode::LateSceneTransition);' in events,
        'first-event preparation targets the selected song time and fails closed')
require('deferredMode' in core and 'ResetMode::LateSceneTransition' in core and
        'pointer-' in core,
        'deferred scene-transition cleanup escalates to pointer-free retirement')
require('"version": "4.8.0"' in manifest and 'paperlog/releases/download/v4.8.0' in manifest and
        '"version": "0.6.9"' in manifest and 'WebUtils/releases/download/v0.6.9' in manifest and
        '"versionRange": "=4.8.0"' in qpm and '"versionRange": "=0.6.9"' in qpm,
        'runtime dependency package versions match the build lock for Paper/WebUtils')

# Flux/map-specific compatibility experiments remain removed.
combined = '\n'.join(text(p) for p in [
    'src/VivifyObjectPrefabs.cpp', 'src/VivifyCore.cpp', 'src/VivifyPostProcessing.cpp',
    'src/VivifyComponents.cpp', 'src/VivifyHooks.cpp'])
# The stable implementation mentions the desktop-only component in a comment;
# do not mistake documentation for a runtime reference.
combined = re.sub(r'(?m)^\s*//[^\n]*', '', combined)
for forbidden in ['AlwaysVisibleQuad', 'LateBloomPrePass', 'ForceGameObjectRenderersOnTop',
                  'ForceRendererOnTop', '42 Flux']:
    require(forbidden not in combined, f'map-specific override absent: {forbidden}')

# XR shader variant ownership. Unity selects Multiview/SPI to match the actual
# camera render pass. Mutating those keywords on a shared Material corrupts both
# screen-space effects and geometry shaders, and makes normal gameplay differ
# from Zen when note-replacement material repair touches shared materials.
assets = text('src/VivifyAssets.cpp')
geometry = text('src/VivifyGeometry.cpp')
stereo_start = assets.find('void Runtime::ApplyStereoKeywords')
stereo_end = assets.find('void Runtime::ApplyGameObjectStereoKeywords', stereo_start)
stereo_body = assets[stereo_start:stereo_end]
for forbidden_write in [
    'SetMaterialKeyword(material, u"STEREO_INSTANCING_ON"',
    'SetMaterialKeyword(material, u"STEREO_MULTIVIEW_ON"',
    'SetMaterialKeyword(material, u"UNITY_SINGLE_PASS_STEREO"',
    'NeedsStereoInstancingCompatibility(shaderName)',
    'forcing instanced eye routing',
]:
    require(forbidden_write not in stereo_body,
            f'ApplyStereoKeywords leaves Unity XR variant state untouched: {forbidden_write}')
require('SetMaterialKeyword(material, u"MULTIPASS_ENABLED", GetMultipassRenderingEnabled())' in stereo_body,
        'ApplyStereoKeywords only owns Vivify legacy MULTIPASS_ENABLED compatibility')
require('NeedsStereoInstancingCompatibility' not in assets and
        'NeedsStereoInstancingCompatibility' not in geometry and
        'NeedsStereoInstancingCompatibility' not in text('include/VivifyGeometry.hpp'),
        'fake Wireframe instanced-stereo keyword recipe removed')
require('wireframe' in geometry.lower() and 'triangleexplosion' in geometry.lower(),
        'Wireframe and TriangleExplosion remain recognized as geometry-shader families for diagnostics')
require('Force per-eye blits (experimental)' not in main and 'GetForcePerEyeBlits' not in post,
        'misleading global per-eye blit toggle removed')
require('_StereoActiveEye' in post and '_VivifyPerEyeBlit' in post,
        'authored fullscreen per-eye blit support remains')
require('legacyPerEyeBlit' in text('include/VivifyTypes.hpp') and
        'NeedsLegacyPerEyeBlitRecipe' in post,
        'legacy fullscreen per-eye recipe is cached on each blit effect')
require('nasafrasa/postprocessing/fms_cat/glitch' not in post and
        'nasafrasa/postprocessing/pixelate' not in post and
        'NormalizeAssetKey(ShaderNameForLog(rawShader)) == "hidden/old"' in post,
        'performance profile keeps the per-eye compatibility bridge scoped to 3BS Hidden/Old only')
require('_VivifyLegacyEyeSource' in post and
        'sourceEyeId.m_DepthSlice = eye' in post and
        'CopyTexture(sourceEyeId, eyeSourceId)' in post and
        'source->get_filterMode(),' in post and
        'sourceDescriptor.get_graphicsFormat()' in post and
        'Blit_Identifier(eyeSourceId, destinationId' in post,
        'legacy sampler2D post-processing receives a real per-eye Tex2D bridge instead of a texture-array view')
require('forceLegacyPerEye' in post and
        'data.legacyPerEyeBlit' in post and
        post.count('QueueStereoMaterialBlit') >= 4,
        'both post-processing render paths forward the cached legacy per-eye decision')
require('471.625' not in post and '472.125' not in post and
        'customEventData->time ==' not in post[post.find('NeedsLegacyPerEyeBlitRecipe'):post.find('QueueStereoMaterialBlit')],
        'legacy fullscreen compatibility is shader-based rather than beat/time special-cased')
require('QueueStereoLegacyMaterialChain' not in post and
        '_VivifyLegacyChainA' not in post and '_VivifyLegacyChainB' not in post,
        'failed Lumi overlap-chain experiment is removed so authored Pixelate uses the proven 109 path')
require('hidden/old' in post and
        'IsLegacyOldFrameShader' in post and
        'IsOldFrameDeclaredTexture' in post and
        'CollectLegacyDeclaredTextureInputs' in post and
        'BuildLegacyEyeMaterial' in post and
        'Material::New_ctor(sourceMaterial)' in post and
        'clone->SetTexture(input.propertyId' in post,
        '3 Big Shots Hidden/Old receives private per-eye material clones with real 2D _Old* captures')
require('oldFrameCapture' in post and
        'eventFrame + (oldFrameCapture ? 1 : 0)' in post and
        'e.data.frame.value() < frame' in post,
        '3 Big Shots material-free _Old* captures survive the late Quest image callback by one render frame')

# The stable baseline keeps its material-property ownership semantics, while the
# faster 0.5.5 outer image-effect ownership is grafted around it.
components = text('src/VivifyComponents.cpp')
require('mainEffectSO->Render' in components and
        '__cordl_internal_get__renderImageCallback' not in components[components.find('void CameraApplier::OnRenderImage'):],
        'gameplay CameraApplier uses the fast 0.5.5 outer MainEffectSO pipeline')
require('controllerGO.unsafePtr() == _cameraApplierGO' in core and
        'UnityEngine::Graphics::Blit(src, dest);' in hooks,
        'original ImageEffectController suppression is scoped to the owned gameplay camera')
require('if (sameLiveBeatmap) {' in events,
        'equivalent late-song beatmap wrapper swaps do not destructively replay historical state')

# Stop authored players before live scene teardown; late retirement avoids dead wrappers.
require('ReleaseSyncedVideos(synced, canTouchSceneObjects)' in core and 'v.player->Stop()' in video, 'stock player retirement preserves teardown order')
# SaberTrail owner follows the physical Saber while its renderer consumes
# world-space movement at world root, matching CustomModels' proven setup.
obj = text('src/VivifyObjectPrefabs.cpp')
require('trailObject->get_transform()->SetParent(replacementParent, false)' in obj and
        'InitFollowed(sourceTrail, replacementParent' in obj,
        'Vivify followed trail owner stays on the physical Saber root')
require('frame - _lastSaberIntegrityFrame >= 4' in obj,
        'late CustomModels rebuilds are suppressed quickly')
require('target.saber == saber || target.controller == smc' in obj,
        'custom saber controllers are deduplicated per physical Saber')
require('collectForeignTrails(visualRoot)' in obj and 'collectForeignTrails(replacementParent)' in obj,
        'CustomModels trails are discovered across both saber hierarchy roots')

# Material-property ownership has two required boundary cases. A newer event
# must retire an older animation that has already reached its endpoint (YOU
# ambientflare at beat 111.25), while a genuinely still-running older animation
# remains resumable after a one-frame override (Luminescent 452 -> 467 fade).
props = text('src/VivifyProperties.cpp')
require('RetireCompletedMaterialPropertyAnimations' in props and
        'animation->endTime > eventTime + kEventBoundaryEpsilon' in props and
        'oldProperty.id == newProperty.id' in props and
        '_materialPropertyFrameOverrides' in props and
        'overrideValue.frame == frame' in props and
        'overrideValue.sequence > read->sequence' in props,
        'material animation ownership preserves YOU endpoint handoff and Luminescent overlap')
require('RetireCompletedMaterialPropertyAnimations(material, properties, startTime);' in post,
        'ApplyPostProcessing material properties use the same endpoint ownership rule')
require('MaterialPropertyFrameOverride' in types and
        '_materialPropertySequence' in runtime_header and
        '_materialPropertyFrameOverrides.clear();' in core and
        '_materialPropertySequence = 0;' in core,
        'one-frame material overrides are represented explicitly and cleared safely across pause/reset')

# Restart / scene-transition state hygiene. Bundle-owned material assets are
# shared across prefab instances and survive an in-song restart, so every
# authored SetMaterialProperty/Blit property must snapshot the pre-event value
# and restore it before the next run.
require('SavedMaterialState' in types and '_savedMaterialStates' in runtime_header and
        'SaveOriginalMaterialProperties(material, properties);' in props and
        'SaveOriginalMaterialProperties(material, properties);' in post and
        'RestoreMaterialProperties();' in core,
        'bundle material properties/keywords are restored across restart instead of leaking later-song state')
require('material->GetTexture(propertyId)' in props and
        'material->GetColor(propertyId)' in props and
        'material->GetFloat(propertyId)' in props and
        'material->GetInt(propertyId)' in props and
        'material->GetVector(propertyId)' in props and
        'material->IsKeywordEnabled' in props,
        'material restart snapshots cover texture/color/float/int/vector/keyword state')
require('RestoreRenderSettings(true);' in core and
        'transitionSafeOnly' in props and
        'RenderSettingKind::Material || s.kind == RenderSettingKind::Light' in props and
        'UnityEngine::Shader::SetGlobalColor(propertyId' in core and
        'UnityEngine::Shader::SetGlobalFloat(propertyId' in core and
        'UnityEngine::Shader::SetGlobalVector(propertyId' in core,
        'late scene transitions restore safe shader/render/quality globals without touching stale object pointers')

# Skybox repair must stay inside a Skybox/* shader family.
require('Skybox/Panoramic' in assets and 'context == "skybox"' in assets,
        'unsupported skybox materials use a skybox-compatible fallback')
require('_vivifySkyboxOverrideActive' not in props and
        'set_clearFlags(UnityEngine::CameraClearFlags::Skybox)' not in props,
        'SetRenderingSettings.skybox does not implicitly override camera clear mode')
require('ReadCameraPropertyValue' in post and '"_" + std::string(key)' in post,
        'SetCameraProperty accepts documented and legacy underscore field names')
require('ReadCameraBackgroundColor' in post and 'value.Size() == 1' in post,
        'camera background parser accepts flat RGBA and one-color nested form')
refresh_body = post[post.find('void Runtime::RefreshCameraComponents'):post.find('void Runtime::RefreshMultipassRendering')]
require(('if (cameraChanged || _mainCameraPropsDirty)' in refresh_body or
         'if (cameraChanged || cameraReappeared || _mainCameraPropsDirty)' in refresh_body) and
        'ApplyCameraProperties(mainCamPtr, props->second);' in refresh_body and
        'mainCamPtr->set_backgroundColor(*props->second.backgroundColor)' not in refresh_body,
        'main-camera scalar properties apply on authored/camera lifecycle changes instead of being forced every frame')

# Flux / Multiview transport. Quest's main XR target is a two-slice array; a
# plain camera-boundary Blit can preserve only the active eye. Keep both slices
# with CopyTexture at the CurrentActive/CameraTarget boundaries.
mid_start = post.find('Runtime::BuildMidRenderCommandBuffer(')
mid_end = post.find('std::size_t Runtime::ComputeMidRenderSignature', mid_start)
mid_body = post[mid_start:mid_end]
require('cb->CopyTexture(srcId, ToTargetId(_midMainRT))' in mid_body and
        'cb->CopyTexture(ToTargetId(mainCurrent), dstId)' in mid_body,
        'mid-render Multiview boundaries preserve both XR texture-array slices')
apply_start = post.find('void Runtime::ApplyBlits(')
apply_end = post.find('void Runtime::CacheMainRenderDescriptor', apply_start)
apply_body = post[apply_start:apply_end]
require('UsesTextureArrayStereo() && IsTextureArray(mainCurrent->get_descriptor())' in apply_body and
        'cb->CopyTexture(ToTargetId(mainCurrent), destId);' in apply_body,
        'OnRenderImage presentation preserves both slices when CameraTarget is Multiview')

# Secondary-camera outputs must follow the XR consumer contract rather than the
# incidental source layout. Targetless Quest helper cameras can surface mono
# OnRenderImage/depth textures while authored Flux shaders consume sampler2DArray.
capture_start = post.find('void Runtime::CaptureSecondaryCameraFrame(')
capture_end = post.find('void Runtime::BindSecondaryCameraTextures()', capture_start)
capture_body = post[capture_start:capture_end]
require('bool const stereoArrayCapture = UsesTextureArrayStereo();' in capture_body and
        'ConfigureStereoRenderTextureDescriptor(srcDesc, stereoArrayCapture);' in capture_body,
        'secondary color capture publishes a stereo array whenever XR is Multiview/SPI')
require('bool const stereoDepthCapture = UsesTextureArrayStereo();' in capture_body and
        'ConfigureStereoRenderTextureDescriptor(depthDesc, stereoDepthCapture);' in capture_body,
        'secondary depth capture matches the stereo color layout')
require('sourceEye == 0 || sourceEye == 1' in post and
        'Graphics::CopyTexture(source, 0, 0, destination, sourceEye, 0)' in post and
        'Graphics::CopyTexture(source, 0, 0, destination, 0, 0)' in post and
        'Graphics::CopyTexture(source, 0, 0, destination, 1, 0)' in post,
        'mono per-eye secondary callbacks populate the matching XR slice with a safe mono fallback')
require('camera->get_stereoActiveEye().value__' in capture_body and
        'CopyCapturedTexture(src, output, physicalEye' in capture_body and
        'CopyCapturedTexture(sourceDepthRT, outputDepth, physicalEye' in capture_body,
        'secondary color and depth use the same physical-eye routing')
require('if (colorCaptured && cam.properties.mainEffect.value_or(true))' in capture_body and
        'effect->Render(src, temp, controller->____fadeValue);' in capture_body and
        'fluxMonitor' not in capture_body and '_NotesOne' not in capture_body,
        'secondary MainEffect is capture-local for every map and honors authored false')
require('ApplySecondaryCameraMainEffects' not in post + comp + text('include/VivifyRuntimeInternal.hpp') and
        'needsMainEffect' not in post + text('include/VivifyTypes.hpp'),
        'no deferred secondary main-effect pass or pending effect state remains')
require('bindings.Capture(camera)' in capture_body and 'bindings.Restore()' in capture_body and
        'CopyCapturedTexture(src, cam.colorRTs[eye], physicalEye)' in capture_body,
        'secondary main-effect processing restores bindings and recovers raw capture on copy failure')
secondary_start = comp.find('void SecondaryCameraController::OnPreCull()')
secondary_end = comp.find('void SecondaryCameraController::OnPostRender()', secondary_start)
secondary_precull = comp[secondary_start:secondary_end]
require('Runtime::Instance().RestoreSecondaryCullingLayers();' in secondary_precull and
        secondary_precull.find('RestoreSecondaryCullingLayers') < secondary_precull.find('CullingPreCull'),
        'each secondary camera restores stale culling-layer mutations before applying its own')
culling_start = comp.find('void CullingCameraController::CullingPreCull()')
culling_end = comp.find('void CullingCameraController::OnDisable()', culling_start)
culling_body = comp[culling_start:culling_end]
require('_cachedMask = _camera->get_cullingMask();' in culling_body and
        '_camera->set_cullingMask(_cachedMask.value() & ~(1 << kCullingLayer));' in culling_body,
        'blacklist cameras actually exclude Vivify private-layer renderers instead of leaking original notes')
require('bool const wasActive = go->get_activeSelf();' in post and
        'if (wasActive) go->SetActive(false);' in post and
        'secondaryBloom->____bloomPrePassRenderData = sourceBloom->____bloomPrePassRenderData;' in post and
        'if (wasActive) go->SetActive(true);' in post,
        'secondary BloomPrePass receives dependencies before Awake/reactivation')
for forbidden in ['legacyMonoChain', 'MonoDescriptorFor', 'AfterEverything',
                  'arrayColorCaptureCommandBuffer', 'PostProcessing/Tile"']:
    require(forbidden not in post, f'failed Flux compatibility experiment absent: {forbidden}')

print('ALL STATIC VIVIFY CHECKS PASSED')

# Bundle-driven scene-depth detection is deliberately asynchronous. Until a
# reliable scan finishes, the main camera keeps depth enabled so a raymarcher
# cannot silently render without its input texture.
assets_for_depth = text('src/VivifyAssets.cpp')
header_for_depth = text('include/VivifyRuntimeInternal.hpp')
main_header_for_depth = text('include/main.hpp')
require('BundleConvert::ScanShaders(bundlePath)' in assets_for_depth and
        'ScanBundleForSceneDepth(bundlePath)' in assets_for_depth,
        'loaded bundles are scanned off-thread for _CameraDepthTexture usage')
require('_sceneDepthScanGeneration' in header_for_depth and
        '_sceneDepthNeeded' in header_for_depth and '_sceneDepthDirty' in header_for_depth,
        'scene-depth scan results are generation-guarded and applied on the gameplay camera')
require('GetSceneDepthTexture()' in main_header_for_depth and
        '_sceneDepthNeeded.value_or(MapShadersNeedSceneDepth().value_or(true))' in post,
        'scene-depth setting defaults safe while preserving authored SetCameraProperty state')

# Personal-model cut debris needs the source note and the real cut plane.
require('PushActiveDebrisPrefabs(Runtime::Instance().FindAssignedDebrisPrefabs(noteCutInfo->noteData), noteController);' in hooks,
        'note cut hook forwards source controller for borrowed debris')
require('ReplaceDebrisVisuals(self, notePos, noteRot, noteScale, cutPoint, cutNormal);' in hooks,
        'debris init hook forwards original transform and cut plane')

# R107F: no Vivify-owned runtime logging or diagnostic readback machinery.
runtime_sources = '\n'.join(p.read_text(errors='replace') for folder in ('src','include')
                            for p in (ROOT / folder).rglob('*') if p.suffix in ('.cpp','.hpp','.c','.h'))
for token in ('PaperLogger', 'VIVIFY_DEBUG(', 'AddLogSink(', '__android_log_', 'VivifySession.txt',
              'vivify_global', 'VivifyReport.txt', 'FluxDiagnostics.txt', 'TrailDiagnostics.txt',
              'glGetShaderInfoLog(', 'glGetProgramInfoLog('):
    require(token not in runtime_sources, f'R107F no runtime logging: {token}')
require('ReadPixels(' not in post and 'FieldOfViewPreRender' not in runtime_sources,
        'R107F no diagnostic depth readback or FOV logging sample')
require(len(re.findall(r'INSTALL_HOOK\(kVivifySilentHook,', hooks)) == 38,
        'R142F.6 preserves 32 existing silent runtime hooks and adds six settings hooks')
require('GetVivifyDebugLogging' not in runtime_sources, 'R130F legacy debug guards removed')

# R118F.1: BeatmapCallbacksController is a managed non-UnityEngine::Object.
# The Unity native object liveness helper cannot be used with this type.
require(not re.search(r'\b(?:IsAlive|IsManagedAlive)\(\s*_?beatmapCallbacksController\s*\)|\b(?:IsAlive|IsManagedAlive)\(\s*callbackController\s*\)', core + text('src/VivifyEvents.cpp'), re.IGNORECASE),
        'R118F.1 callback-controller uses no Unity Object liveness helper')
require('_beatmapCallbacksController == nullptr) return;' in core and
        'if (callbackController != nullptr) {' in text('src/VivifyEvents.cpp'),
        'R118F.1 type-correct callback guards retained')

# R119F: shader/mesh cache ABI and fixed probe budget stay in sync.
require('triangle-r119-sweet-corners-' in text('include/VivifyNativeWireframe117.hpp') and
        text('src/VivifyAssets.cpp').count('triangle-r119-sweet-corners-') == 2 and
        'NativeWireframe117::SweetCornersBundle(destPath)' in text('src/VivifyBundleConvert.cpp') and
        'gNativeRealCorners=realCorners' in text('src/VivifyLoweredGeometry.cpp') and
        'pos[at]=realCorners?(slot==0?pa:slot==1?pb:pc):pa;' in text('src/VivifyLoweredGeometry.cpp'),
        'R119F Sweet cache and real corner mesh ABI')
require(all(x not in runtime_sources for x in ('ReduceReflectionProbes','ReflectionBudget::','GetFullReflectionProbes','GetMapReflectionProbes','set_timeSlicingMode(', 'set_refreshMode(', 'set_resolution(')) and
        '!probe->IsFinishedRendering(found->second)' in text('src/VivifyObjectPrefabs.cpp') and 'probe->get_refreshMode().value__ != 2' in text('src/VivifyObjectPrefabs.cpp'),
        'R130F authored reflection resolution and refresh retained; scripted probes guard outstanding job')

require('InstanceBindingsR123::Apply(source,version,vertex.parameters' in text('src/VivifyBundleConvert.cpp') and 'InstancingR121::Enabled() ? 256 : 0' in text('src/VivifyAssets.cpp') and '-instancing-r128' in text('src/VivifySeparateEye.cpp'), 'R123F explicit instance ABI and cache separation')
require('r123_sweet_noninstanced' not in text('src/VivifyAssets.cpp') and 'GeometryDonorR131::Match(candidates,windows.shaderNames,windows.geometryShaderNames)' in assets_for_depth and 'native-geometry-r131' in assets_for_depth and 'options.wireframeOnly = nativeWireframeOnly' in text('src/VivifySeparateEye.cpp') and 'GeometryDonorR131::Intersect(acceptedGeometry,supported)' in text('src/VivifySeparateEye.cpp'), 'R131F capability-selected shader-only donor route with complete profile intersection')

# R130F retires optional runtime instrumentation. Keep functional converter checks.
for rel in ('src/VivifyGpuTrace.cpp','include/VivifyGpuTrace.hpp','include/VivifyGpuCounters.hpp','include/VivifyDiagnostics.hpp','include/VivifyRuntimeDiagnostics.hpp','include/VivifyFlickerTrace.hpp','include/VivifyWireframeSnapshot.hpp','include/VivifyPerfTraceR129.hpp'):
    require(not (ROOT / rel).exists(), 'R130F retired runtime diagnostic file: '+rel)
for token in ('GpuTrace::','RuntimeDiagnostics::','FlickerTrace::','WireframeSnapshot::','PerfTraceR129::','DiagnosticsEnabled()','GpuCheck.txt','GpuHooks.txt','GpuDetail.txt','InstancingCheck.txt','VideoCheck.txt','TrailCheck.txt','WireframeCheck.txt','FlickerCheck.txt','PerfCheck.txt','DisableInstancing.txt','StrictRendererChecks.txt'):
    require(token not in runtime_sources, 'R130F no runtime diagnostic/override path: '+token)
require('inline constexpr bool Enabled() noexcept { return true; }' in text('include/VivifyInstancingR121.hpp'), 'R130F instancing always on')
require('inline constexpr bool Strict() noexcept { return false; }' in text('include/VivifyFastRuntimeR129.hpp'), 'R130F fast renderer policy always selected')
require('s->prepared=true;' in video and 's->seeked=true;' in video and 's->error=true;' in video and 'StockVideo::Tick(video' in core, 'R130F video synchronization callbacks retained')
require('static_cast<GlobalNamespace::SaberTrail*>(this)->LateUpdate();' in comp, 'R130F native trail update retained')

# R128F: procedural particles are independent of ordinary instancing and
# remain opt-in. The main and all scene donor profiles use the same ABI gate.
require('preserveProceduralVariants' in text('include/VivifyBundleConvert.hpp') and 'kShaderConversionVersion = 79' in text('include/VivifyBundleConvert.hpp'), 'R128F procedural cache and independent option')
require('ParticleContractR128::Apply' in text('src/VivifyBundleConvert.cpp') and 'incomplete-particle-coverage' in text('src/VivifyBundleConvert.cpp') and 'particleInstancingShaderNames.insert' in text('src/VivifyBundleConvert.cpp'), 'R128F particle contract scanner rejects incomplete variants')
require('unity_ParticleInstanceData_type { uint value[14]; }' in text('src/VivifyDxbc.cpp') and 'storage.stride = decl.extra[0]' in text('src/VivifyDxbc.cpp'), 'R128F native particle block and DXBC structured stride')
require('ValidateParticleInstancing(instance,data.asset)' in text('src/VivifyObjectPrefabs.cpp') and '_r128ParticleShaders.contains' in text('src/VivifyAssets.cpp'), 'R128F authored particle flags preserved conditionally before activation')
require('particleWasInstanced' in text('src/VivifySeparateEye.cpp') and 'particleCatalogs' in text('src/VivifySeparateEye.cpp') and 'options.preserveProceduralVariants=false' in text('src/VivifySeparateEye.cpp'), 'R128F scoped donor flags and ordinary-only fallback')
