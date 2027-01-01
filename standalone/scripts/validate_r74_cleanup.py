#!/usr/bin/env python3
"""Regression checks for native Android loading and removed R74 features."""
import json
from pathlib import Path
import re
root = Path(__file__).resolve().parents[1]
def read(n): return (root / n).read_text(encoding="utf-8")
assets = read("src/VivifyAssets.cpp")
main = read("src/main.cpp")
head = read("include/VivifyRuntimeInternal.hpp")
eyes = read("src/VivifySeparateEye.cpp")
native = assets.split("void Runtime::BeginAndroidBundleLoad(",1)[1].split("void Runtime::DownloadBundle(",1)[0]
assert "if (levelPath != _selectedLevelPath) return;" in native
assert "PreloadBundle(androidBundlePath);" in native
assert "_selectedBundlePath = androidBundlePath;" in native
assert "SeparateEye::Reset(true);" in native
assert "EnablePlayButton" in native
for token in ("ConvertedBundlePath(", "CachedConversionIsCurrent(", "DownloadBundleTo(", "ScanShaders(", "MergeShadersInto(", "ConvertPcBundleAsync(", "std::thread"):
    assert token not in native, token
for token in ("_graft", "GraftShadersFrom", "ConvertPcForGraft", "FinishAndroidBundleLoad", "IsRebuiltFixMaterial", "_rebuiltFix", "ApplyRebuiltFixBundle", "ClearRebuiltFixBundle", "GetUsePcShadersForEmptyShaders", "gPcShadersForEmpty", "kPcShadersForEmptyConfigKey"):
    assert token not in assets+main+head+eyes+read("include/main.hpp"), token
config = json.loads(read("defaults/Vivify.json"))
assert "pcShadersForEmptyQuestShaders" not in read("defaults/Vivify.json")
assert "pcBundleForMissingShaders" not in read("defaults/Vivify.json")
assert main.count("pcShadersForEmptyQuestShaders") == 1
assert 'doc.RemoveMember("pcShadersForEmptyQuestShaders")' in main
assert 'doc.RemoveMember("pcBundleForMissingShaders")' in main
assert not (root/"tools/rebuilt-fixes/VivifyRebuiltFixExporter.cs").exists()
assert not (root/"converter/gui/main.cpp").exists()
assert "VIVIFY_CONVERT_GUI" not in read("converter/CMakeLists.txt")
assert "vivify-convert-gui" not in read("converter/CMakeLists.txt")
assert "MergeShadersInto(" not in assets
assert "ConvertPcBundleAsync(_selectedLevelPath, pcBundleFallback);" in assets
assert "GetWindowsBundleForMap(_selectedLevelPath)" in assets
assert "GetStandInShading()" in assets
assert "Vivify End Times HUD" in read("src/VivifyProperties.cpp")
assert int(re.search(r"kShaderConversionVersion = (\d+)", read("include/VivifyBundleConvert.hpp")).group(1)) >= 53
print("R74 cleanup checks passed")
