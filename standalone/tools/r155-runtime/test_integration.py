from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(f):return (r/f).read_text()
a=read('src/VivifyAssets.cpp');h=read('src/VivifyHooks.cpp');c=read('src/VivifyCore.cpp');o=read('src/VivifyObjectPrefabs.cpp');p=read('src/VivifyProperties.cpp');e=read('src/VivifyEvents.cpp');m=read('src/VivifyMapSettings.cpp')
checks={
 'both decisions queue same launch, decline has no plan':'pending->settings=accepted?plan:nullptr' in h and 'QueueSelectedPlay(pending->level,valid,resume)' in h,
 'decline is a choice not cancellation':'Resolve(false);' in m and 'if(choice && !cancelled && cb)' in m,
 'reuse indexes surviving native assets':'_selectedBundlePath=androidBundlePath;PreloadBundle(androidBundlePath);SongCore' in a,
 'single recovery attempt and cancel on failure':'if(!_queuedPlayPreloadRetried)' in a and '_queuedPlayRecoveryDeadline)CancelQueuedPlay()' in a,
 'recovery does not steal jobs':'_mainPreloadWanted.empty() && _pendingDownloadLevelPath.empty() && _bundleConversionSource.empty() && !blocked' in a,
 'early bloom exclusively non-Vivify':'if(!_selectedMapHasVivifyRequirement && (bloomRequest ? *bloomRequest : GetBloomMode()==2)' in c,
 'map bloom resolves to same runtime path':'BloomMode(GetBloomMode(),request,_selectedMapHasVivifyRequirement)' in o,
 'skybox probe removed':'SkyboxProbe' not in e and 'SkyboxProbe' not in c and 'SkyboxProbe' not in p and 'HoldMyHandSkyboxProbe.txt' not in e and not (r/'include/VivifySkyboxProbe.hpp').exists(),
 'property path has no readback':'ProbePropertyWrite' not in p and 'GetGlobalFloat(id)' not in p,
 'no native bloom override':'q.mainEffect=' not in m,
 'cache version':'kShaderConversionVersion = 79' in read('include/VivifyBundleConvert.hpp'),
}
for name,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+name)
assert all(checks.values());print(f'{len(checks)} R155 integration checks passed')
