"""R137F fixed-quality integration guards; supersedes the switch-selection assertions in R134F/R135F/R136F."""
from pathlib import Path
import json
r=Path(__file__).resolve().parents[2]
def read(p): return (r/p).read_text()
m=read('src/main.cpp'); a=read('src/VivifyAssets.cpp'); p=read('src/VivifyObjectPrefabs.cpp'); s=read('src/VivifySeparateEye.cpp'); post=read('src/VivifyPostProcessing.cpp'); h=read('include/VivifyFluxR100Policy.hpp')
checks={
 'no persisted quality default': 'fluxNormalOutroQuality' not in json.loads(read('defaults/Vivify.json')),
 'remove stale config': 'doc.RemoveMember("fluxNormalOutroQuality")' in m,
 'no UI switch': 'Flux Outro: Normal Quality' not in m,
 'no quality getter': 'GetFluxNormalOutroQuality' not in (m+a+read('include/main.hpp')),
 'no compact mode selection': 'preferCompactFlux' not in a and 'compactFlux' not in a,
 'same normal cache identity': 'fullFluxNotes?"triangle-r133-full-r136-"' in a,
 'never select old compact cache': 'triangle-r100f-r102f-r134-r136-' not in a,
 'full Flux replay flag': 'NoteNativeShaders(scan.nativeTriangleShaderNames,!fullFluxNotes,!fullFluxNotes,sweetCorners)' in a,
 'full geometry slots': 'compact?3u:12u' in h,
 'keep Sweet Memories fallbacks': 'attempt<(sweet?3:1)' in a and 'sweetFocused=sweet&&attempt<2' in a,
 'keep validated CAB isolation': 'result=BundleConvert::IsolateModelBundle(staged,dest);' in a,
 'keep cache cleanup': '_repairedMaterials.clear(); _genericFallbackMaterials.clear();' in a,
 'debris skip scoped to Flux': 'LegacyMaps::Key(_selectedLevelPath)=="bs:43999" && FluxR100Policy::PreparedBundle(_preloadedBundlePath)' in p,
 'exact custom debris skip': 'kind==AssignedPrefabKind::Debris && FluxR100Policy::Debris(normalized)' in p,
 'template particle suppression': 'SuppressFluxOutroParticles(GetAssetAs<UnityEngine::GameObject>(normalized),false)' in p,
 'clone particle suppression': 'if(fluxOutroNote) SuppressFluxOutroParticles(spawned,true)' in p,
 'keep Normal animators': 'bool const quietFlux=fluxOutroNote && FluxR100Policy::CompactBundle(_preloadedBundlePath)' in p,
 'no suppressed particle sync': 'true, fluxOutroNote);' in p and 'if (!suppressParticles) {' in read('src/VivifyCore.cpp'),
 'To Tempt donors': 'GeometryDonorR131::AddResolvedGrabs' in a and 'scan.resolvedGrabDonorAssets:scan.geometryDonorAssets' in s,
 'retain grab reuse': 'grabCommandResolved[eye][point] != resolved' in s,
 'retain camera cleanup': '~SceneEffect() noexcept' in s and 'sceneEffect.Begin();' in s,
 'retain render-target memory': 'srcDesc.set_memoryless(UnityEngine::RenderTextureMemoryless::None)' in post,
 'retain full geometry bloom path': 'triangle-r133-full-' in post,
}
assert all(checks.values()), [k for k,v in checks.items() if not v]
print(f'{len(checks)} fixed-quality and retained runtime guards passed')
