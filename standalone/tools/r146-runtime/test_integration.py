"""Static source integration guards. No Android compilation/device verification."""
from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(p):return (r/p).read_text()
m=read('src/VivifyMapSettings.cpp');h=read('src/VivifyHooks.cpp');a=read('src/VivifyAssets.cpp');c=read('src/VivifyCore.cpp');menu=read('src/main.cpp');p=read('include/VivifyMapSettingsPolicy.hpp');o=read('src/VivifyObjectPrefabs.cpp')
queue=a.split('bool Runtime::QueueSelectedPlay(',1)[1].split('void Runtime::SelectBundleForLevel(',1)[0]
nonviv=queue.split('if(!_selectedMapHasVivifyRequirement){',1)[1].split('if (!_playPreparationStarted)',1)[0]
checks={
 'one background in list, no full-root background':m.count('ApplyBackground(u"round-rect-panel")')==1 and 'bg=listRect->get_gameObject()' in m,
 'responsive list bounds':'Rect(listRect,bounds.panelLeft,bounds.panelBottom,bounds.panelRight,bounds.panelTop)' in m,
 'header above list':'Text(rootRect,"This map recommends' in m and '.025f,.86f,.975f,1.03f' in m,
 'actions below list and renamed':'u"Decline","PracticeButton"' in m and 'u"Accept","PlayButton"' in m and '.31f,bounds.buttonBottom,.49f,bounds.buttonTop' in m and '.51f,bounds.buttonBottom,.69f,bounds.buttonTop' in m,
 'native back visible and safely cancels':'set_showBackButton(true)' in m and 'if(!prompt->choice)CancelPrompt()' in m and 'MapSettings::HandleBack(self,top)' in h,
 'native title scope restored':'p.oldTitleMax' in m and 'set_offsetMax(p.oldTitleMax)' in m and 'p.flow->____showBackButton=p.oldBack' in m,
 'real level view retained':'PresentViewController(' in m and 'DismissViewController(' in m and 'CreateModal(' not in m,
 'read only on custom Play':'if(self && !runtime.SelectedLevelPath().empty())' in h and 'MapSettings::Read' not in a,
 'NE settings-only no scan': 'SelectBundleForLevel' not in nonviv and 'PreparationComplete()' in nonviv and 'resume();' in nonviv,
 'non-Vivify without requests launches normally':'if(runtime.SelectedMapHasVivify() && runtime.QueueSelectedPlay' in h,
 'no nullable copies':'PlayerSpecificSettings::New_ctor(' in m and 'GameplayModifiers::New_ctor(' in m and '->CopyWith(' not in m,
 'live enum values':'player->get_noteJumpDurationTypeSettings()' in m and 'player->get_environmentEffectsFilterDefaultPreset()' in m,
 'actual level setup parameters in both overloads':h.count('MapSettings::OverrideLaunchParameters(*key,player,mods,env,colors);')==2 and 'static_cast<R146InitLoaded>' in h,
 'mutable BeatmapKey for non-const generated getter': 'OverrideLaunchParameters(BeatmapKey& key,' in m and 'OverrideLaunchParameters(GlobalNamespace::BeatmapKey&,' in read('include/VivifyMapSettings.hpp') and 'OverrideLaunchParameters(BeatmapKey const&' not in m,
 'key matches level and difficulty':'std::string(key.levelId)!=active->levelId' in m and 'key.difficulty.value__!=active->difficulty' in m and '!=active->characteristic' in m,
 'no persistent PlayerData setters':all(x not in m for x in ('set_playerSpecificSettings(','set_gameplayModifiers(','set_overrideEnvironmentSettings(','->____overrideDefaultColors=')),
 'graphics reaches real applicator':'&GlobalNamespace::SettingsApplicatorSO::ApplyGraphicSettings' in h and 'byref(effective),sceneType' in h and 'MarkGraphicsApplied(self' in h,
 'graphics fallback only once on gameplay':'active->gameApplied||!active->manager' in m and 'FindObjectOfType<AudioTimeSyncController*>()' in m and 'SceneType::Game' in m,
 'menu restoration':'SceneType::Menu' in m and 'MapSettingsPolicy::Restore(q,a,b)' in m,
 'quality merge excludes native bloom':'MapSettingsPolicy::Merge(settings.quality' in m and 'mainEffect' not in p and 'nativeBloom' not in p,
 'map bloom config opt-in default off':'EnsureBoolConfigValue(kMapBloomRequests,false,gMapBloomRequests)' in menu and 'Bloom in Settings Setter' in menu,
 'map bloom scoped to accepted plan':'if(GetAllowMapBloomRequests() && gr)' in m and 'pending->settings=accepted?plan:nullptr' in h and 'return active?active->bloom:std::nullopt' in m,
 'Vivify effect only':'MapSettingsPolicy::BloomMode(GetBloomMode(),request,_selectedMapHasVivifyRequirement)' in o and 'MapSettings::BloomRequest()' in c,
 'stock NE mirror correction gated':'return requirement=="Noodle Extensions"' in a and 'StockNoodleMirrorSession()' in h and 'if(stockNoodle)return;' in h and 'stockNoodle ? nullptr : MirrorProbe::Stereo()' in h,
 'stock mirror gameplay-only gate':'if(inMenu||!_selectedMapHasNoodleRequirement||_selectedMapHasVivifyRequirement)' in c and 'AudioTimeSyncController*>()' in c,
 'cache version retained':'kShaderConversionVersion = 79' in read('include/VivifyBundleConvert.hpp'),
}
for name,ok in checks.items():print(('PASS' if ok else 'FAIL')+': '+name)
assert all(checks.values());print(f'{len(checks)} R142F.6 source integration checks passed')
