"""Structural integration guards, not an Android build or gameplay test."""
from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(p):return (r/p).read_text()
a=read('src/VivifyAssets.cpp');c=read('src/VivifyCore.cpp');s=read('src/VivifyMapSettings.cpp');v=read('include/VivifyStockVideo.hpp');p=read('include/VivifyPackedCache.hpp');b=read('src/VivifyBundleConvert.cpp');h=read('include/VivifyShaderPerformanceR138.hpp');checks={
 'cache 79':'kShaderConversionVersion = 79' in read('include/VivifyBundleConvert.hpp'),
 'async translated only':'if(_queuedPlayResume && UsingPcConversion())' in a,
 'no launch before index complete':'!_bundleAssetCacheReady || _preloadedBundlePath!=_selectedBundlePath' in a,
 'async bundle and asset realization':'PackedUnity::LoadAsync(_mainPreloadPath)' in a and 'LoadAllAssetsAsync<UnityEngine::Object*>()' in a,
 'bounded index work':'n<16 && _mainPreloadIndex<' in a and 'milliseconds(2)' in a,
 'stale job check':'_mainPreloadJobEpoch==_mainPreloadEpoch' in a and '++_mainPreloadEpoch' in a,
 'cancel on reset':'void Runtime::ReleaseBundlesForReset() {\n  CancelQueuedPlay();' in a,
 'index reuse':'if(!_bundleAssetCacheReady)CacheBundleAssets();' in a,
 'warmup variants':'variants.emplace(shader,material->get_passCount(),material->get_renderQueue(),material->get_enableInstancing()' in a,
 'cached packed index':'CachedIndex(key->file)' in p and 'idx->end!=bytes' in p and 'indexes.erase(key.file.string())' in p,
 'conditional branch code retained but not applied':'OptimizeLoopBlocks(f,true)' in h and 'ShaderPerformanceR138::OptimizeLinked' not in b,
 'Aether precision override retired':'NativePrecisionR142::Apply' not in b,
 'video scoped':'LegacyMaps::Key(_selectedLevelPath)=="bs:553c2"' in c and 'now+2.0f' in v,
 'manual player unaffected':'v.firstFrameGrace&&v.automatic' in v,
 'settings environment and color':'"_overrideEnvironments"' in s and '"_overrideDefaultColors"' in s and 'environment=active->environment.ptr()' in s and 'set_overrideEnvironmentSettings(' not in s,
 'bloom optional and native quality unchanged':'if(GetAllowMapBloomRequests() && gr)' in s and '"_mainEffectGraphicsSettings"' in s and 'q.mainEffect=' not in s,
}
for name,ok in checks.items():print(('PASS' if ok else 'FAIL')+': '+name)
assert all(checks.values());print(f'{len(checks)} R142 static integration guards passed')
