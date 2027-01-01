#!/usr/bin/env python3
"""Host integration test, using a user-supplied original Aether PC bundle.
Does not test Unity driver submission, GPU draws, or headset visuals.
Usage: python test_aether_donors.py /path/to/conv /path/to/bundleWindows2021.vivify
"""
import os, pathlib, re, subprocess, sys, tempfile

conv, source = map(lambda p: str(pathlib.Path(p).resolve()), sys.argv[1:])
env = dict(os.environ, VIVIFY_SKIP_UNUSED="1", VIVIFY_R121_INSTANCING="1", VIVIFY_EXPOSE_RENDER_DEPENDENCIES="1")
for key in ("VIVIFY_DROP_GEOMETRY", "VIVIFY_DROP_ALL_GEOMETRY", "VIVIFY_GEOMETRY_EYE_COPY", "VIVIFY_IMMUTABLE_MATERIAL_FEATURES"):
    env.pop(key, None)
expected = {"Swifter/GlassTerrain", "Swifter/Lattice", "Swifter/OutlineNote", "Swifter/SaberTrail", "Swifter/SimpleColor", "Swifter/SimpleTerrainFog", "Swifter/VFX/GlowingWisp", "Swifter/VFX/ScrollingArrow", "Swifter/VFX/Star"}
profiles = ["--shaders-eye-left-isolated", "--shaders-eye-right-isolated", "--shaders-mono-isolated", "--shaders-native-perspective-isolated"]
with tempfile.TemporaryDirectory() as tmp:
    for flag in profiles:
        out = str(pathlib.Path(tmp) / (flag[2:] + ".vivify"))
        report = subprocess.check_output([conv, flag, source, out], text=True, env=env)
        assert re.search(r"seen=35 translated=35 leftAlone=0 refused=0\b", report), report
        assert "variantsRefused=0" in report, report
        scan = subprocess.check_output([conv, "--scan", out], text=True, env=env)
        names = {line.split("=", 1)[1].split("/", 1)[1] for line in scan.splitlines() if line.startswith("ordinaryInstanceCandidate=")}
        assert names == expected, (flag, names)
        print(f"PASS {flag}: 35 shaders, 0 refusals, 9 instance candidates")
