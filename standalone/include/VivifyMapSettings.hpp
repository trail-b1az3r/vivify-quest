#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
namespace GlobalNamespace { class SinglePlayerLevelSelectionFlowCoordinator; class PlayerSpecificSettings; class GameplayModifiers; class SettingsApplicatorSO; struct BeatmapKey; class OverrideEnvironmentSettings; class ColorScheme; }
namespace HMUI { class ViewController; }
namespace BeatSaber::Settings { struct Settings; }
namespace Vivify::MapSettings {
struct Plan;
std::shared_ptr<Plan> Read(GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator*,std::string const&,std::string const&,int,bool);
bool Show(GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator*,std::shared_ptr<Plan>,std::function<bool(bool)>);
void CancelPrompt();
bool HandleBack(GlobalNamespace::SinglePlayerLevelSelectionFlowCoordinator*,HMUI::ViewController*);
GlobalNamespace::PlayerSpecificSettings* LaunchPlayer();
GlobalNamespace::GameplayModifiers* LaunchModifiers();
std::optional<bool> BloomRequest();
bool OverrideQuality(BeatSaber::Settings::Settings&,bool game);
void MarkGraphicsApplied(GlobalNamespace::SettingsApplicatorSO*,bool game);
void OverrideLaunchParameters(GlobalNamespace::BeatmapKey&,GlobalNamespace::PlayerSpecificSettings*&,
    GlobalNamespace::GameplayModifiers*&,GlobalNamespace::OverrideEnvironmentSettings*&,GlobalNamespace::ColorScheme*&);
bool HasPrompt();
bool PreserveClosingPrompt(std::string_view levelId);
// Launch-only UI: independent world-space progress screen above the native VR fade.
void BeginPreparation();
void TickPreparation(bool inMenu);
bool HasPreparation();
bool PreparationReady();
void PreparationStatus(int percent,std::string const& stage);
bool PreparationComplete();
void EndPreparation();
void PreparationSceneWillDismiss();
void Launch(std::shared_ptr<Plan> const&,std::function<void()> const&);
void Tick(bool inMenu);
std::optional<bool> LeftHanded();
std::optional<bool> ReduceDebris();
}
