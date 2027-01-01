#!/usr/bin/env python3
"""Static source integration audit. Not a headset or Unity ABI test."""
from pathlib import Path
import json, sys
root=Path(__file__).resolve().parents[2]
def read(path):return (root/path).read_text()
pref=read('src/VivifyObjectPrefabs.cpp')
comp=read('src/VivifyComponents.cpp')
core=read('src/VivifyCore.cpp')
hooks=read('src/VivifyHooks.cpp')
post=read('src/VivifyPostProcessing.cpp')
setup=pref.split('void Runtime::ApplyForcedBloom()',1)[1].split('void Runtime::RestoreForcedBloom()',1)[0]
restore=pref.split('void Runtime::RestoreForcedBloom()',1)[1].split('void Runtime::UpdateNoteDrawDistance()',1)[0]
render=comp.split('void CameraApplier::RenderEffects(',1)[1]
original=hooks.split('MAKE_HOOK_MATCH(ImageEffectController_OnRenderImage,',1)[1].split('MAKE_HOOK_MATCH(',1)[0]
checks={
 'native Flux only': 'LegacyMaps::Key(_selectedLevelPath)=="bs:43999"' in setup and '!UsingPcConversion()' in setup,
 'requires existing R94 geometry result': '_preloadedBundlePath.ends_with(".r94f.vivify")' in setup,
 'no global setting change': 'GetBloomMode()' in setup and 'SetBloomMode' not in setup,
 'opt-out before effect selection': setup.index('FluxBloomPolicy::UseSetup')<setup.index('container->_mainEffect = bloom;'),
 'capture prior effect and enable state': '_bloomPreviousEffect = current.unsafePtr();' in setup and '_bloomPreviousEnabled =' in setup,
 'guard active before selection': setup.index('_fluxBloomCompatibility = wantCompat')<setup.index('container->_mainEffect = bloom;'),
 'verify effect actually enabled': 'effective->get_hasPostProcessEffect()' in setup,
 'restore on no-longer-wanted or setup failure': 'if (_fluxBloomCompatibility && !wantCompat)' in setup and 'if(wantCompat) { RestoreForcedBloom();' in setup,
 'restore preserves guard on failure': '_fluxBloomRestorePending=true;' in restore and 'return;' in restore.split('_fluxBloomRestorePending=true;',1)[1].split('_fluxBloomCompatibility=false;',1)[0],
 'restore actual snapshot': 'container->_mainEffect = _bloomPreviousEffect' in restore and 'enabled->set_value(_bloomPreviousEnabled)' in restore,
 'guard checks original camera and container': 'camera->get_gameObject().unsafePtr()!=controller->get_gameObject().unsafePtr()' in core and 'main->_mainEffectContainer.unsafePtr()==_bloomContainer.ptr()' in core,
 'original callback bypass takes precedence': original.index('runtime.ShouldBypassFluxBloom(self)')<original.index('runtime.ShouldSuppressOriginalImageEffect(self)')<original.index('ImageEffectController_OnRenderImage(self, src, dest);'),
 'original compatibility branch copies and returns': 'CopyStereoRenderTexture(src, dest)' in original.split('runtime.ShouldSuppressOriginalImageEffect',1)[0] and 'return;' in original.split('runtime.ShouldSuppressOriginalImageEffect',1)[0],
 'main effect render replaced only in compat': 'if (cheapFlux)' in render and 'else mainEffectSO->Render(input,output,' in render and render.count('mainEffectSO->Render(')==1,
 'old four direct render branches plus R99 pre-only use wrapper': render.count('renderMain(')==5,
 'authored pre/post phases preserved': 'runtime.ApplyBlits(src, temp.unsafePtr(), cameraName, 1);' in render and 'runtime.ApplyBlits(temp2.unsafePtr(), dest, cameraName, 2);' in render,
 'helper does not execute full effect': 'if (effectHasPost && !FluxBloomCompatibilityActive())' in post,
 'applier stays enabled while compatibility active': 'needsBlit || FluxBloomCompatibilityActive()' in post,
 'no original or main effect log calls': 'ReportFluxBloomCopy' not in comp and 'ReportFluxBloomCopy' not in hooks,
 'actual XR logging removed': 'R95F raw main source' not in comp,
}
for label,ok in checks.items():
 assert ok,label
 print('PASS:',label)
if len(sys.argv)>1:
 for n in ('Expert.dat','ExpertPlus.dat'):
  data=json.loads((Path(sys.argv[1])/n).read_text());ev=data['customData']['customEvents']
  assert any(e['b']==528 and e['t']=='AssignObjectPrefab' and 'geodissolvenote' in str(e['d']) for e in ev)
  assert any(e['b']==570 and e['t']=='Blit' and 'volumetricfog' in str(e['d']) and e['d']['order']=='BeforeMainEffect' for e in ev)
  bloom=[e for e in ev if e['b']==570 and e['t']=='Blit' and e['d'].get('asset')=='assets/shaders/bloom.mat']
  assert len(bloom)==9 and bloom[-1]['d']['pass']==5
  print('PASS:',n,'authored final note assignment, fog and nine independent bloom events')
print('Integration audit passed')
