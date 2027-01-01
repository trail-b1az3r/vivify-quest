from pathlib import Path
import json
r=Path(__file__).resolve().parents[2]
def read(p):return (r/p).read_text()
m=read('src/main.cpp');a=read('src/VivifyAssets.cpp');s=read('src/VivifySeparateEye.cpp');p=read('src/VivifyPostProcessing.cpp');v=read('include/VivifyStockVideo.hpp')
checks=[json.loads(read('defaults/Vivify.json'))['fluxNormalOutroQuality'] is False,
 'EnsureBoolConfigValue(kFluxNormalQuality, false, gFluxNormalQuality)' in m,
 'SetBoolConfigValue(kFluxNormalQuality, value, gFluxNormalQuality)' in m,
 'GetFluxNormalOutroQuality()' in read('include/main.hpp'),
 'bs:43999") Vivify::ReselectSelectedMap()' in m,
 'NativeFluxRepair::FullOutroBundle(base) && !GetFluxNormalOutroQuality()' in a,
 'preferCompactFlux?2:sweet?3:1' in a,
 'triangle-r100f-r102f-r134-' in a and 'triangle-r133-full-' in a,
 'GeometryDonorR131::AddResolvedGrabs' in a,
 'scan.resolvedGrabDonorAssets:scan.geometryDonorAssets' in s,
 'grabCommandResolved[eye][point] != resolved' in s,
 'opened=true; MainEffectPreRender(controller)' in s,
 '~SceneEffect() noexcept' in s and 'sceneEffect.Begin();' in s,
 'srcDesc.set_memoryless(UnityEngine::RenderTextureMemoryless::None)' in p,
 'SmallMaterialCache<UnityEngine::Material*> aetherNative' in s,
 v.count('v.initialSeek && p->get_frame()<0 && !p->get_isPlaying()')==2]
assert all(checks),[i for i,x in enumerate(checks) if not x]
print(f'{len(checks)} R135F integration guards passed')
