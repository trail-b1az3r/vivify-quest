#!/usr/bin/env python3
"""Structural integration guards for the already-host-tested compact packet ABI."""
from pathlib import Path
root = Path(__file__).resolve().parents[2]
a = (root/'src/VivifyAssets.cpp').read_text()
p = (root/'src/VivifyObjectPrefabs.cpp').read_text()
b = (root/'src/VivifyBundleConvert.cpp').read_text()
l = (root/'src/VivifyLoweredGeometry.cpp').read_text()
h = (root/'include/VivifyFluxR100Policy.hpp').read_text()
post = (root/'src/VivifyPostProcessing.cpp').read_text()
assert 'preferCompactFlux=fullFluxNotes && NativeFluxRepair::FullOutroBundle(base)' in a
assert 'preferCompactFlux?2:sweet?3:1' in a
assert 'compactFlux?"triangle-r100f-r102f-r134-r136-":fullFluxNotes?"triangle-r133-full-r136-"' in a
assert 'NoteNativeShaders(scan.nativeTriangleShaderNames,compactFlux||!fullFluxNotes,!fullFluxNotes,sweetCorners)' in a
assert 'wireframe||_preloadedBundlePath.find("triangle-r100f-")!=std::string::npos' in a
assert 'r100=fast && NativeFluxRepair::FullOutroBundle(sourcePath) && destPath.find("triangle-r100f-")' in b
assert 'FluxR100Policy::Slots(compact)' in l and 'compact?3u:12u' in h
assert 'triangle-r100f-r102f-' in h
assert 'LegacyMaps::Key(_selectedLevelPath)=="bs:43999" && FluxR100Policy::PreparedBundle(_preloadedBundlePath)' in p
assert 'kind==AssignedPrefabKind::Debris && FluxR100Policy::Debris(normalized)' in p
assert 'if(!compactReady)' in p
assert 'FluxR100Policy::PreparedBundle(_preloadedBundlePath) && FluxR100Policy::Note(NormalizeAssetKey(info.asset))' in p
assert 'if(quietFlux) { animator->set_enabled(false); continue; }' in p
assert '}else if(!quietFlux){\n    CullOffscreenAnimators' in p
assert '_preloadedBundlePath.find("triangle-r100f-r102f-r134-")==std::string::npos' in post
print('15 compact-route structural integration guards passed')
