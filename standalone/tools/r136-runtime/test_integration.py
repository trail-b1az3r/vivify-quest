from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(p):return (r/p).read_text()
a=read('src/VivifyAssets.cpp');p=read('src/VivifyObjectPrefabs.cpp');c=read('src/VivifyCore.cpp');h=read('include/VivifyRuntimeInternal.hpp');post=read('src/VivifyPostProcessing.cpp')
checks=[
 'triangle-r100f-r102f-r134-r136-' in a and 'triangle-r133-full-r136-' in a,
 'auto staged=fullFluxNotes?dest+".stage":dest;' in a,
 'result=BundleConvert::IsolateModelBundle(staged,dest);' in a,
 'std::filesystem::remove(staged,ec)' in a,
 'NativeFluxRepair::FullOutroBundle(base) && !GetFluxNormalOutroQuality()' in a,
 'if (LegacyMaps::Key(_selectedLevelPath)=="bs:43999")' in a,
 '_repairedMaterials.clear(); _genericFallbackMaterials.clear();' in a,
 '_supportedShadersByName.clear(); _bundleAssetCacheReady=false;' in a,
 'LegacyMaps::Key(_selectedLevelPath)=="bs:43999" && FluxR100Policy::PreparedBundle(_preloadedBundlePath)' in p,
 'kind==AssignedPrefabKind::Debris && FluxR100Policy::Debris(normalized)' in p,
 'FluxR100Policy::Note(normalized) && FluxR100Policy::CompactBundle(_preloadedBundlePath)' in p,
 'SuppressFluxOutroParticles(GetAssetAs<UnityEngine::GameObject>(normalized),false)' in p,
 'bool const quietFlux=fluxOutroNote && FluxR100Policy::CompactBundle(_preloadedBundlePath)' in p,
 'if(quietFlux) { animator->set_enabled(false); continue; }' in p,
 'if(fluxOutroNote) SuppressFluxOutroParticles(spawned,true)' in p,
 'true, fluxOutroNote);' in p,
 'bool suppressParticles = false' in h,
 'if (!suppressParticles) {' in c,
 'triangle-r133-full-' in post and 'triangle-r100f-r102f-r134-' in post,
]
assert all(checks),[i for i,x in enumerate(checks) if not x]
print(f'{len(checks)} R136F integration guards passed')
