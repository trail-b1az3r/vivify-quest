#!/usr/bin/env python3
"""Static source integration audit: no Unity ABI / device execution."""
from pathlib import Path
root=Path(__file__).resolve().parents[2]
def read(p): return (root/p).read_text()
pref=read('src/VivifyObjectPrefabs.cpp')
core=read('src/VivifyCore.cpp')
events=read('src/VivifyEvents.cpp')
post=read('src/VivifyPostProcessing.cpp')
policy=read('include/VivifyFluxR100Policy.hpp')
reset=core.split('void Runtime::ResetRuntime(ResetMode mode)',1)[1].split('void Runtime::FinishPendingReset()',1)[0]
spawn=pref.split('void Runtime::InstantiateReplacementPrefab(',1)[1].split('UnityEngine::Color Runtime::GetSaberColor',1)[0]
destroy=pref.split('bool Runtime::DestroyPrefabById(',1)[1].split('void Runtime::DestroyObjects(',1)[0]
checks={
 'cosmetic suppression policy retained (R102 default quiet)': 'return Enabled(mode);' in policy and 'FluxR100Policy::SuppressNoteEffects(_r99FluxMode)' in spawn,
 'normal animator rebind and particle sync retained': 'animator->Rebind();' in spawn and 'else if(!cheapOutroNote)' in spawn and 'RegisterSyncedObject(spawned,' in spawn,
 'stock debris still enabled and three-slot mesh retained': 'FluxR100Policy::Debris(normalized)' in pref and 'return compact?3u:12u;' in policy,
 'destroy invalidates prewarm aliases first': destroy.index('prewarm.instance = nullptr')<destroy.index('UnityEngine::Object::Destroy(prefab.gameObject)'),
 'outgoing scene deactivation scoped to known native Flux prefabs': 'FluxR99Active()' in destroy and all('id=="'+x+'"' in destroy for x in ('screenscene','screenpodium','blackhole')) and destroy.index('SetActive(false)')<destroy.index('UnityEngine::Object::Destroy(prefab.gameObject)'),
 'reset blocks reentrant callbacks before touching Unity': reset.index('if (_isResetting && !_pendingResetMode.has_value()) return;')<reset.index('BeginRetirement()') and reset.index('_isResetting = true; // Set before')<reset.index('SeparateEye::Reset()'),
 'pending retirement consumed before executing scene cleanup': core.index('_pendingResetMode.reset();',core.index('void Runtime::FinishPendingReset()'))<core.index('ResetRuntime(mode);',core.index('void Runtime::FinishPendingReset()')),
 'prepare rejects retiring generation': 'if (_isResetting) return false;' in events and 'if (beatmapData == nullptr || _isResetting) return;' in events,
 'reset does not dereference cached audio controller': '_audioTimeSyncController->' not in reset and '_lastSongEndTime = -1.0f;' in reset,
 'background work resumes only after retirement': reset.index('CompleteRetirement()')<reset.index('SetSongPlaying(false)'),
 'teardown markers removed without removing restoration': 'traceReset(' not in reset and 'RestoreForcedBloom()' in reset and 'CompleteRetirement()' in reset,
 'optional stripe A/B preserves default shader path': 'FluxR99Policy::SkipLibraryOutline(_r99FluxMode)' in post and 'FluxR99Policy::SkipLibraryChroma(_r99FluxMode)' in post and 'assets/shaders/transversechromaticaberration.mat' in post,
}
for label,ok in checks.items():
 assert ok,label
 print('PASS:',label)
print(f'R101F static audit: {len(checks)}/{len(checks)} passed')
