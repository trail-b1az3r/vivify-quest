"""Structural integration checks only; these do not execute Unity/IL2CPP."""
from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(p):return (r/p).read_text()
a=read('src/VivifyAssets.cpp'); h=read('src/VivifyHooks.cpp'); m=read('src/VivifyMapSettings.cpp'); c=read('src/VivifyCore.cpp'); p=read('include/VivifyPackedCache.hpp'); u=read('include/VivifyPackedUnity.hpp'); e=read('src/VivifySeparateEye.cpp'); b=read('src/VivifyBundleConvert.cpp')
checks={
 'native and translated records share group': '"native:"+name' in p and '/"ConvertedBundles"/archive.filename()' in p,
 'bounded archive source': '_base+offset' in b and '_size = view->size' in b,
 'direct packed output': 'PackedCache::Append(*key,totalSize' in b,
 'direct Unity offset loads': 'LoadFromFile_Internal' in u and 'LoadFromFileAsync_Internal' in u,
 'eye donor uses offset load': 'PackedUnity::LoadAsync' in e,
 'settings only read in Play hook': 'MapSettings::Read(self,runtime.SelectedLevelPath()' in h and 'MapSettings::Read' not in a,
 'confirmation queues same validated launch': 'pending->settings=accepted?plan:nullptr' in h and 'QueueSelectedPlay(pending->level,valid,resume)' in h,
 'characteristic and difficulty matched': 'current.difficulty.value__==pending->difficulty' in h and 'current.beatmapCharacteristic->get_serializedName()' in h,
 'bloom read only under explicit opt-in': 'if(GetAllowMapBloomRequests() && gr)' in m and '"_mainEffectGraphicsSettings"' in m and '"_bloom"' not in m,
 'decline and accept present': 'u"Decline"' in m and 'u"Accept"' in m,
 'graphics restoration on return': 'MapSettings::Tick(inMenu)' in c and 'if(sawGameplay||' in m,
 'player and modifier explicit copies': 'PlayerSpecificSettings::New_ctor(' in m and 'GameplayModifiers::New_ctor(' in m,
 'persistent player pointers untouched': 'set_playerSpecificSettings(' not in m and 'set_gameplayModifiers(' not in m and 'OverrideLaunchParameters' in m,
 'prompt cancellation on selection and transition': 'MapSettings::CancelPrompt();' in a and 'MapSettings::CancelPrompt();' in c,
 'cached scan reuse': 'ScanShadersUncached' in b and 'cache.size()>=24' in b,
}
for name,ok in checks.items():print(('PASS' if ok else 'FAIL')+': '+name)
assert all(checks.values())
print(f'{len(checks)} R141F static integration guards passed')
