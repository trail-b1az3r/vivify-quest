"""Static source guards for the R142F.13 navigation hotfix; not UI tests."""
from pathlib import Path
root=Path(__file__).resolve().parents[2]
m=(root/'src/VivifyMapSettings.cpp').read_text()
h=(root/'src/VivifyHooks.cpp').read_text()
tick=m.split('void TickPrompt(bool inMenu){',1)[1].split('std::shared_ptr<Plan> active;',1)[0]
nav=m.split('void SettleNavigation(Prompt& p){',1)[1].split('void DisposePrompt(){',1)[0]
restore=m.split('void RestoreNavigation(Prompt& p){',1)[1].split('// FlowCoordinator',1)[0]
checks={
 'save original navigation before presentation':tick.index('p.oldBack=p.flow->get_showBackButton()')<tick.index('PresentViewController(') and tick.index('p.oldBackVisible=p.screen->____backButtonIsVisible')<tick.index('PresentViewController('),
 'wait for flow transition and own top view':tick.index('get_isInTransition()')<tick.index('if(isTop)')<tick.index('SettleNavigation(p)'),
 'explicit native ScreenSystem back visibility':'p.screen->SetBackButton(true,false)' in nav and 'p.flow->set_showBackButton(true)' in nav,
 'bounded retry for hidden actual button':'p.backRetries<2' in nav and 'get_activeInHierarchy()' in nav and 'p.screen->SetBackButton(false,false)' in nav,
 'title bounds applied after native layout frame':'get_frameCount()<=p.navigationFrame' in nav and nav.index('get_frameCount()<=p.navigationFrame')<nav.index('get_rect().m_Width'),
 'width change not glyph stretch':'p.appliedTitleMax.x+=width*.12f' in nav and 'set_localScale(' not in nav,
 'absolute reapplication not cumulative':'SameOffset(p.titleRect->get_offsetMax(),p.oldTitleMax)' in nav and nav.count('+=width')==1,
 'restore exact owned title width':'SameOffset(p.titleRect->get_offsetMax(),p.appliedTitleMax)' in m and 'set_offsetMax(p.oldTitleMax)' in m,
 'restore width before dismiss':tick.index('ReleasePromptNavigation(p);')<tick.index('DismissViewController('),
 'release private preference before native dismissal':'p.flow->____showBackButton=p.oldBack' in m and 'ReleasePromptNavigation(p);' in tick,
 'never restore stale shared visibility snapshot':'oldScreenBack' not in m and 'SetBackButton(p.old' not in m,
 'respect native root and returned flow policy':'get_showBackButtonForMainViewController()' in restore and 'p.oldBack || p.oldBackVisible || p.flow->get_showBackButton() || rootWantsBack' in restore,
 'repair visible arrow only in owning flow':'if(!wantsBack || !p.screen || p.flow->____screenSystem.unsafePtr()!=p.screen.ptr())return;' in restore and 'SetBackButton(true,false)' in restore,
 'avoid unrelated views during restoration':'if(!returned || p.flow->get_isInTransition() || p.flow->____childFlowCoordinator)return;' in restore and 'p.previousTop' in restore,
 'Back cancels without choice or preparation':'if(!prompt->choice)CancelPrompt()' in m and 'MapSettings::HandleBack(self,top)' in h and 'if(choice && !cancelled && cb)' in tick,
 'Accept and Decline unchanged':'u"Decline","PracticeButton"' in m and 'u"Accept","PlayButton"' in m,
}
for name,ok in checks.items():print(('PASS' if ok else 'FAIL')+': '+name)
assert all(checks.values());print(f'{len(checks)} navigation source guards passed')
