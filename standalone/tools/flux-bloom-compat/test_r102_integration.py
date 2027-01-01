#!/usr/bin/env python3
"""R102 static/runtime policy and optional actual shader-source audit."""
from pathlib import Path
import re,sys
root=Path(__file__).resolve().parents[2]
pref=(root/'src/VivifyObjectPrefabs.cpp').read_text()
assets=(root/'src/VivifyAssets.cpp').read_text()
policy=(root/'include/VivifyFluxR100Policy.hpp').read_text()
assign=pref.split('void Runtime::HandleAssignObjectPrefab',1)[1].split('auto applyTrail',1)[0]
spawn=pref.split('void Runtime::InstantiateReplacementPrefab(',1)[1].split('UnityEngine::Color Runtime::GetSaberColor',1)[0]
assert 'return Enabled(mode);' in policy and 'StockFallback' in policy
assert 'triangle-r100f-r102f-' in assets
assert 'FluxR100Policy::CompactBundle(_preloadedBundlePath)' in assign
assert 'LoweredGeometry::PrepareNative(prefab)' in assign and 'shader->get_isSupported()' in assign
assert 'FluxR100Policy::Debris(normalized)' in assign and 'StockFallback(_r99FluxMode,compactReady)' in assign
assert 'FluxR99Active()' not in assign and 'bs:43999' in assign and '!UsingPcConversion()' in assign
assert spawn.index('if(quietFlux)')<spawn.index('UnityEngine::Object::Instantiate(prefab)')
assert 'else if(!cheapOutroNote)' in spawn and 'StopEmittingAndClear' in spawn
print('R102F static integration checks passed')
if len(sys.argv)>1:
 files=list(Path(sys.argv[1]).glob('*.glsl'));assert len(files)==28
 for p in files:
  v,f=p.read_text().split('#ifdef FRAGMENT',1)
  geometry=v.split('void vivify_geometry()',1)[1].split('void main()',1)[0]
  assert geometry.count('vivify:r102f-static-branch')==2 and '_Time' not in geometry,p
  assert 'vivify:r100f-compact-3slots' in v,p
  assert not re.search(r'\b(_Time|_ScreenParams|gl_FragCoord)\b',f.split('void main()',1)[1]),p
 print('28/28 actual note programs: two pruned geometry choices, no runtime time/screen-size reads in fragment body')
