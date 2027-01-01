"""Static source integration guards; no Quest UI/device execution."""
from pathlib import Path
root=Path(__file__).resolve().parents[2]
def read(p):return (root/p).read_text()
m=read('src/VivifyMapSettings.cpp'); l=read('src/VivifyLaunchScreen.cpp'); a=read('src/VivifyAssets.cpp'); c=read('src/VivifyCore.cpp'); h=read('src/VivifyHooks.cpp'); b=read('src/VivifyBundleConvert.cpp'); o=read('include/VivifyBundleConvert.hpp')
queue=a.split('bool Runtime::QueueSelectedPlay(',1)[1].split('void Runtime::SelectBundleForLevel(',1)[0]
checks={
 'native navigation not modal':'PresentViewController(' in m and 'DismissViewController(' in m and 'CreateModal(' not in m and 'ModalView' not in m,
 'no destroy before dismissal':'if(p.view && p.view->get_isActivated())return;' in m and 'DisposePrompt();\n  if(choice' in m,
 'separate view title and restore':'SetTitle(u"Settings"' in m and 'SetTitle(StringW(p.oldTitle)' in m,
 'real row list with scroll container':'CreateScrollView(listRect)' in m and 'for(auto const& r:p->rows)' in m and 'r.oldValue+" -> "+r.newValue' in m,
 'explicit layout fitter disabled':'fit->set_enabled(false)' in m and 'el->set_preferredHeight(6.f)' in m,
 'both buttons below list panel':'.31f,bounds.buttonBottom,.49f,bounds.buttonTop' in m and '.51f,bounds.buttonBottom,.69f,bounds.buttonTop' in m and 'Rect(listRect,bounds.panelLeft,bounds.panelBottom,bounds.panelRight,bounds.panelTop)' in m,
 'prompt decision is one-shot':'if(!prompt || prompt->cancelled || prompt->choice)return;' in m and 'if(choice && !cancelled && cb)' in m,
 'native back does not launch':'auto choice=p.choice' in m and 'if(choice && !cancelled && cb)' in m,
 'confirm/decline fade before dismissal':'prompt->choice=accept;' in m and 'BeginPreparation();' in m and 'p.choice && PreparationReady()' in m,
 'ordinary Play creates fade':'MapSettings::BeginPreparation();' in queue,
 'heavy preparation waits black frames':queue.index('if(!MapSettings::PreparationReady())return;')<queue.index('SelectBundleForLevel();') and 'blackFrame+2' in l,
 'native explicit fade and black backdrop':'SetExplicitFade(' in l and 'Color(0,0,0,alpha)' in l and 's.backdrop=Image(' in l,
 'independent foreground progress canvas':'RenderMode::WorldSpace' in l and 'kProgressQueue=5000' in l and 'set_sortingOrder(32760)' in l,
 'private UI materials':'Material::New_ctor(source)' in l and 's.materials.emplace_back(material)' in l,
 'real shader progress observer':'options.progress(node,nodes.size(),done,total)' in b and 'progress(index,shaderIndex++,file.shaders.size())' in b and 'Translating shaders '+chr(34) in a,
 'observer absent from ordinary/bulk conversion':'ConversionProgressCallback const& progress={}' in a and 'RunBundleConversion(source, dest)' in a,
 'main async and indexing counts':'_mainPreloadAssets->get_progress()' in queue and '_mainPreloadIndex/_mainPreloadNames.size()' in queue,
 'warmup uses completed work':'_warmupIndex/_warmupQueue.size()' in queue,
 'gate failure bounded':'_queuedPlayFailureDeadline=now+std::chrono::seconds(3)' in queue and 'if(now>=_queuedPlayFailureDeadline)CancelQueuedPlay()' in queue,
 'no launch before all original gates':'if(blocked)' in queue and 'if(!MapSettings::PreparationComplete())return;' in queue,
 'success handoff keeps fade until scene exit':'completionFrame+2' in l and 'completionFrame<0)EndPreparation()' in l and 'if(!inMenu ||' in l,
 'fade cleanup exact scoped restoration':'SetExplicitFade(retired->previousAlpha)' in l and 'set_renderQueue(retired->previousQueue)' in l and 'retired->root->SetActive(false)' in l,
 'screen watchdog and launch exception cleanup':'handoffDeadline=Clock::now()+std::chrono::seconds(15)' in l and 'catch(...){MapSettings::EndPreparation();throw;}' in queue,
 'cleanup on scene dismissal and invalid queue':'MapSettings::PreparationSceneWillDismiss();' in c and 'MapSettings::EndPreparation();' in queue,
 'selection refresh cannot discard same prompt':'PreserveClosingPrompt(event.levelID)' in a and 'prompt->levelId==levelId' in m,
 'prevent duplicate settings screen':'runtime.HasQueuedPlay() || MapSettings::HasPrompt()' in h,
 'optional Vivify-only bloom request and no shader cache change':'if(GetAllowMapBloomRequests() && gr)' in m and 'q.mainEffect=' not in m and 'kShaderConversionVersion = 79' in o,
}
for name,ok in checks.items():print(('PASS' if ok else 'FAIL')+': '+name)
assert all(checks.values());print(f'{len(checks)} R142F.5 static integration guards passed')
