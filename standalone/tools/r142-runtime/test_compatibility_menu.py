"""R142F.3 static guard; not an Android UI test."""
from pathlib import Path
r=Path(__file__).resolve().parents[2]
s=(r/'src/main.cpp').read_text()
menu=s.split('void RegisterCompatibilitySettings() {',1)[1].split('\n}\n}',1)[0]
late=s.split('MOD_EXTERN_FUNC void late_load()',1)[1]
assert 'RegisterCompatibilitySettings();' in late
assert 'RegisterModSettings' not in s
assert 'RegisterCustomModelsMenu();' in late
assert menu.count('toggle(u"')==3
assert menu.count('CreateUIButton(parent,')==5
for text in ('Use Windows Bundle: -','Use Windows Bundle For All Maps','Legacy Multiview Compatibility','Legacy for this map: -','StringW(BloomLabel())','Convert All PC Bundles','Force Reconvert All'):
    assert text in menu
for text in ('Advanced Settings','Reset Vivify','Redownload','Prepare Shaders','Submit Scores','Geometry-Shader'):
    assert text not in menu
assert 'SetWindowsBundleForMap(path, !GetWindowsBundleForMap(path))' in menu
assert 'SetLegacyMap(path,!LegacyIncluded(path))' in menu
assert 'GetWindowsBundleAllMaps()' in menu
assert 'on (global)' in s
assert 'SelectBundleForLevel' not in menu and 'PreloadBundle' not in menu
assert 'SetIntConfigValue(kBloomMode,(gBloomMode+1)%3,gBloomMode)' in menu
assert menu.count('SetButtonText(gBloomModeButton.ptr(),StringW(BloomLabel()))') == 2
assert 'Off (game setting)' in s and 'Vivify only' in s and 'All levels' in s
map_settings=(r/'src/VivifyMapSettings.cpp').read_text()
assert 'if(GetAllowMapBloomRequests() && gr)' in map_settings and '"_mainEffectGraphicsSettings"' in map_settings and 'q.mainEffect=' not in map_settings
assert 'Bloom in Settings Setter' in menu and 'EnsureBoolConfigValue(kMapBloomRequests,false,gMapBloomRequests)' in s
assert 'startConversion(false)' in menu and 'startConversion(true)' in menu
assert 'Vivify::StartBulkPcBundleConversion(' in menu and '}, force);' in menu
assert 'if (Vivify::IsBulkPcBundleConversionRunning()) return;' in menu
assert 'ProgressBarText(progress.levelsScanned, progress.levelsTotal)' in menu
assert 'if (progress.finished)' in menu
assert menu.count('SetConvertStatusText(gConvertStatus);') == 2
assets=(r/'src/VivifyAssets.cpp').read_text().split('void StartBulkPcBundleConversion(',1)[1]
assert 'if (!force && CachedConversionIsCurrent(dest))' in assets
assert 'PackedCache::Remove(dest, ec)' in assets and 'RunBundleConversion(source, dest)' in assets
assert 'if (PackedCache::Exists(JoinPath(levelPath, std::string(kBundleFile)))) continue;' in assets
assert 'BSML::MainThreadScheduler::Schedule' in assets
print('R142F.3 compact menu, bulk conversion and optional Vivify Bloom request static guards passed')
