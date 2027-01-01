from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(p):return (r/p).read_text()
b=read('src/VivifyBundleConvert.cpp');v=read('include/VivifyStockVideo.hpp');c=read('src/VivifyCore.cpp');e=read('src/VivifyEvents.cpp');p=read('src/VivifyObjectPrefabs.cpp')
checks={
 'Aether sampler override removed':'NativePrecisionR142' not in b and not (r/'include/VivifyNativePrecisionR142.hpp').exists(),
 'global linked performance pass retired':'ShaderPerformanceR138::OptimizeLinked' not in b,
 'cache invalidation':'kShaderConversionVersion = 79' in read('include/VivifyBundleConvert.hpp'),
 'my way playback behavior kept':'LegacyMaps::Key(_selectedLevelPath)=="bs:553c2"' in c and 'now+2.0f' in v and 'v.firstFrameGrace&&v.automatic' in v,
 'my way probe removed':'MyWayReport' not in c and 'MyWayReport' not in e and 'MyWayReport' not in p and not (r/'include/VivifyMyWayReport.hpp').exists(),
 'probe file removed':sum(read(f).count('MyWayPlaybackProbe.txt') for f in ['src/VivifyEvents.cpp','src/VivifyCore.cpp','src/VivifyObjectPrefabs.cpp'])==0,
 'diagnostic fields removed':'diagnosticSamples' not in c and 'diagnosticMutex' not in read('include/VivifyTypes.hpp'),
}
for name,ok in checks.items():print(('PASS' if ok else 'FAIL')+': '+name)
assert all(checks.values());print(f'{len(checks)} R154 integration guards passed')
