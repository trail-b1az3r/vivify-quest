"""Static source integration guards. Not a game or IL2CPP test."""
from pathlib import Path
r=Path(__file__).resolve().parents[2]
a=(r/'src/VivifyAssets.cpp').read_text(); h=(r/'src/VivifyHooks.cpp').read_text(); c=(r/'src/VivifyCore.cpp').read_text(); m=(r/'src/main.cpp').read_text()
sel=a.split('void Runtime::HandleLevelSelected(',1)[1].split('bool Runtime::QueueSelectedPlay(',1)[0]
queue=a.split('bool Runtime::QueueSelectedPlay(',1)[1].split('void Runtime::SelectBundleForLevel(',1)[0]
hook=h.split('MAKE_HOOK_MATCH(SinglePlayerLevelSelectionFlowCoordinator_StartLevel,',1)[1].split('namespace Vivify {',1)[0]
checks={
 'selection does not select/load/convert bundle': not any(x in sel for x in ('SelectBundleForLevel();','PreloadBundle(','ConvertPcBundleAsync(','BeginAndroidBundleLoad(','DetectMultiviewKeyword();')),
 'selection retires old launch': 'CancelQueuedPlay();' in sel and '_playPreparationStarted=false' in sel,
 'selection identity recorded': '_selectedLevelId=event.levelID' in sel,
 'selection clears old preparation gates': 'EnablePlayButton("Vivify")' in sel and 'EnablePlayButton("VivifyRenderer")' in sel,
 'Play begins existing preparation': 'SelectBundleForLevel();' in queue and 'DetectMultiviewKeyword();' in queue,
 'only selected custom levels queue; no-bundle settings-only branch': 'levelId!=_selectedLevelId' in queue and '!_selectedMapHasVivifyRequirement' in queue,
 'deduplicate Play request': 'if (_queuedPlayResume) return true;' in queue,
 'wait for original gates': 'GetPlayButtonDisablingModInfos()' in queue and ('gate.modID!="VivifyLaunch"' in queue or 'gate.modID=="VivifyLaunch"' in queue),
 'wait for real loaded bundle and warmup': 'IsAlive(_mainBundle)' in queue and '!_warmupQueue.empty()' in queue,
 'cancel invalid or expired requests': '!_queuedPlayValid()' in queue and '>=_queuedPlayDeadline' in queue,
 'one-shot release before original launch': queue.index('auto resume=std::move')<queue.index('resume();'),
 'normal and practice launch path': '::StartLevel, void' in hook and 'bool practice' in hook and 'pending->practice=practice' in hook,
 'managed launch callback rooted': 'SafePtr<System::Action>' in hook and 'SafePtrUnity<GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator>' in hook,
 'selection and practice context revalidated': 'get_selectedBeatmapKey()' in hook and 'current.difficulty.value__' in hook and 'get_isInPracticeView()' in hook,
 'runtime polls queued launch only from menu branch': 'PollQueuedPlay();' in c and 'if(!inMenu && _queuedPlayResume)CancelQueuedPlay();' in c,
 'scene dismissal cancels': 'void Runtime::HandleScenesWillDismiss() {\n  CancelQueuedPlay();' in c,
 'stale conversion does not preload before Play': 'if (!_playPreparationStarted || levelPath != _selectedLevelPath' in a,
 'configuration page no longer registered': 'RegisterModSettings();' not in m.split('MOD_EXTERN_FUNC void late_load()',1)[1],
 'model selector retained': 'RegisterCustomModelsMenu();' in m.split('MOD_EXTERN_FUNC void late_load()',1)[1],
}
for name,ok in checks.items():print(('PASS' if ok else 'FAIL')+': '+name)
assert all(checks.values())
print(f'{len(checks)} R140 static integration guards passed')
