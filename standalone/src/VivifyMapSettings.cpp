// R141F: launch-scoped port of Heck SettingsSetter's built-in game fields.
// Original reference: https://github.com/Aeroluna/Heck/tree/master/Heck/SettingsSetter
#include "VivifyMapSettings.hpp"
#include "VivifyMapSettingsPolicy.hpp"
#include "VivifyMapSettingsLayout.hpp"
#include "VivifyTypes.hpp"
#include "GlobalNamespace/SinglePlayerLevelSelectionFlowCoordinator.hpp"
#include "GlobalNamespace/BeatmapKey.hpp"
#include "GlobalNamespace/PlayerDataModel.hpp"
#include "GlobalNamespace/PlayerData.hpp"
#include "GlobalNamespace/OverrideEnvironmentSettings.hpp"
#include "GlobalNamespace/ColorSchemesSettings.hpp"
#include "GlobalNamespace/ColorScheme.hpp"
#include "GlobalNamespace/PlayerSpecificSettings.hpp"
#include "GlobalNamespace/GameplayModifiers.hpp"
#include "GlobalNamespace/NoteJumpDurationTypeSettings.hpp"
#include "GlobalNamespace/EnvironmentEffectsFilterPreset.hpp"
#include "GlobalNamespace/MenuTransitionsHelper.hpp"
#include "GlobalNamespace/SettingsManager.hpp"
#include "GlobalNamespace/SettingsApplicatorSO.hpp"
#include "GlobalNamespace/VRCenterAdjust.hpp"
#include "GlobalNamespace/SceneType.hpp"
#include "GlobalNamespace/BeatmapCharacteristicSO.hpp"
#include "BeatSaber/Settings/Settings.hpp"
#include "BeatSaber/Settings/QualitySettings.hpp"
#include "System/Nullable_1.hpp"
#include "HMUI/ViewController.hpp"
#include "bsml/shared/BSML.hpp"
#include "bsml/shared/Helpers/creation.hpp"
#include "bsml/shared/Helpers/utilities.hpp"
#include "bsml/shared/BSML/Components/ExternalComponents.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"
#include "HMUI/FlowCoordinator.hpp"
#include "HMUI/ScreenSystem.hpp"
#include "HMUI/TitleViewController.hpp"
#include "UnityEngine/Vector2.hpp"
#include "UnityEngine/Rect.hpp"
#include "HMUI/CurvedTextMeshPro.hpp"
#include "HMUI/ImageView.hpp"
#include "TMPro/FontStyles.hpp"
#include "TMPro/TextOverflowModes.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/UI/HorizontalLayoutGroup.hpp"
#include "UnityEngine/UI/VerticalLayoutGroup.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "UnityEngine/Time.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <chrono>
#include <cmath>
#include <type_traits>
namespace Vivify::MapSettings {
using namespace GlobalNamespace;
using Json=rapidjson::Value;
using Quality=BeatSaber::Settings::QualitySettings;
struct Row {std::string label,oldValue,newValue;};
struct Plan {
  SafePtr<PlayerData> data;
  SafePtr<PlayerSpecificSettings> player;
  SafePtr<GameplayModifiers> mods;
  SafePtr<OverrideEnvironmentSettings> environment;
  SafePtr<ColorSchemesSettings> colors;
  bool colorChanged=false, colorValue=false;
  SafePtr<SettingsManager> manager;
  SafePtrUnity<SettingsApplicatorSO> applicator;
  bool gameApplied=false,menuApplied=false;
  int nextGraphicsAttempt=0,graphicsAttempts=0;
  std::string levelId,characteristic;
  int difficulty=-1;
  Quality previous{},requested{};
  bool playerChanged=false,modsChanged=false,graphicsChanged=false;
  std::optional<bool> bloom; // Vivify runtime effect only, not game quality.mainEffect.
  std::vector<Row> rows;
};
namespace {
// R142F.5: Heck presents a real ViewController, not a blocking BSML modal.
// A view is retired only after the flow has finished dismissing it.
struct Prompt {
  SafePtrUnity<SinglePlayerLevelSelectionFlowCoordinator> flow;
  SafePtrUnity<HMUI::ViewController> view, previousTop;
  std::function<bool(bool)> decision;
  std::string oldTitle,levelId;
  bool presented=false, dismissRequested=false, cancelled=false;
  bool oldBack=false,navChanged=false;
  SafePtrUnity<HMUI::ScreenSystem> screen;
  bool oldBackVisible=false, settledNavigation=false;
  int navigationFrame=-1, backRetries=0;
  SafePtrUnity<UnityEngine::RectTransform> titleRect;
  UnityEngine::Vector2 oldTitleMax{}, appliedTitleMax{};
  bool titleSized=false;
  std::optional<bool> choice;
  std::chrono::steady_clock::time_point dismissalDeadline{};
};
std::unique_ptr<Prompt> prompt;
const auto horizontal=HMUI::ViewController_AnimationDirection(0);
const auto noTitleAnimation=HMUI::ViewController_AnimationType(0);
void Rect(UnityEngine::RectTransform* r,float l,float b,float right,float t){
  r->set_anchorMin({l,b});r->set_anchorMax({right,t});r->set_offsetMin({0,0});r->set_offsetMax({0,0});
}
HMUI::CurvedTextMeshPro* Text(UnityEngine::Transform* parent,std::string const& value,
                              float size,TMPro::TextAlignmentOptions align,float l,float b,float right,float t){
  auto* text=BSML::Lite::CreateText(parent,StringW(value),TMPro::FontStyles::Normal,size);
  Rect(reinterpret_cast<UnityEngine::RectTransform*>(text->get_transform().unsafePtr()),l,b,right,t);
  text->set_alignment(align);text->set_enableWordWrapping(true);text->set_enableAutoSizing(true);
  text->set_fontSizeMin(size*.75f);text->set_fontSizeMax(size);
  text->set_raycastTarget(false);return text;
}
bool SameOffset(UnityEngine::Vector2 a,UnityEngine::Vector2 b){
  return std::abs(a.x-b.x)<.001f&&std::abs(a.y-b.y)<.001f;
}
void RestoreTitleWidth(Prompt& p){
  if(p.titleSized && p.titleRect && SameOffset(p.titleRect->get_offsetMax(),p.appliedTitleMax))
    p.titleRect->set_offsetMax(p.oldTitleMax);
  p.titleSized=false;
}
// The ScreenSystem is shared by other flow coordinators. Never restore a
// saved negative visibility flag to that shared screen after leaving our view.
// Return the flow's preference before native dismissal; native HMUI then owns
// the transition to the underlying view and its navigation state.
void ReleasePromptNavigation(Prompt& p){
  RestoreTitleWidth(p);
  if(p.navChanged && p.flow)p.flow->____showBackButton=p.oldBack;
}
void RestoreNavigation(Prompt& p){
  if(!p.navChanged)return;
  p.navChanged=false;
  RestoreTitleWidth(p);
  if(!p.flow)return;
  const bool ownTitle=std::string(p.flow->get_title())=="Settings";
  if(!p.flow->get_isActivated()){
    // Only the retired flow's private state, never the active shared screen.
    if(ownTitle){p.flow->____title=StringW(p.oldTitle);p.flow->____showBackButton=p.oldBack;}
    return;
  }
  auto top=p.flow->get_topViewController();
  const bool returned=p.previousTop && top && top.unsafePtr()==p.previousTop.ptr();
  if(!returned || p.flow->get_isInTransition() || p.flow->____childFlowCoordinator)return;
  if(ownTitle)p.flow->SetTitle(StringW(p.oldTitle),noTitleAnimation);
  // Respect the current native navigation policy, including the underlying
  // root screen's own Back requirement. A previous visible arrow is positive
  // evidence; a cached false ScreenSystem flag is not an instruction to hide.
  const bool rootWantsBack=p.flow->get_isInRootViewController() && p.flow->get_showBackButtonForMainViewController();
  const bool wantsBack=p.oldBack || p.oldBackVisible || p.flow->get_showBackButton() || rootWantsBack;
  if(!wantsBack || !p.screen || p.flow->____screenSystem.unsafePtr()!=p.screen.ptr())return;
  p.flow->set_showBackButton(true);
  if(p.screen->____backButton && !p.screen->____backButton->get_gameObject()->get_activeInHierarchy()){
    // Repair a stale true native flag only on the returned, owning flow.
    p.screen->SetBackButton(false,false);
  }
  p.screen->SetBackButton(true,false);
}
// FlowCoordinator presentation can rewrite the title and hide its Back button.
// Apply only while our view is the settled top screen, never during presentation.
void SettleNavigation(Prompt& p){
  if(!p.settledNavigation){
    p.settledNavigation=true;
    p.flow->SetTitle(u"Settings",noTitleAnimation);
    p.flow->set_showBackButton(true);
    if(p.screen)p.screen->SetBackButton(true,false);
    p.navigationFrame=UnityEngine::Time::get_frameCount();
    return;
  }
  if(!p.screen || p.flow->____screenSystem.unsafePtr()!=p.screen.ptr())return;
  if(p.backRetries<2 && p.screen->____backButton &&
      (!p.screen->____backButtonIsVisible || !p.screen->____backButton->get_gameObject()->get_activeInHierarchy())){
    // Recover a stale visibility flag if the transition hid the actual object.
    ++p.backRetries;
    p.flow->set_showBackButton(true);
    p.screen->SetBackButton(false,false);
    p.screen->SetBackButton(true,false);
    p.navigationFrame=UnityEngine::Time::get_frameCount();
  }
  if(UnityEngine::Time::get_frameCount()<=p.navigationFrame)return;
  if(!p.titleSized){
    auto title=p.screen->get_titleViewController();
    if(!title)return;
    p.titleRect=title->get_rectTransform().unsafePtr();
    if(!p.titleRect)return;
    const float width=p.titleRect->get_rect().m_Width;
    if(!std::isfinite(width)||width<=0.f)return;
    // Widen the native title rectangle toward the right, retaining the left
    // edge beside Back. Change layout width, not the glyph/transform scale.
    p.oldTitleMax=p.titleRect->get_offsetMax();
    p.appliedTitleMax=p.oldTitleMax;p.appliedTitleMax.x+=width*.12f;
    p.titleRect->set_offsetMax(p.appliedTitleMax);
    p.titleSized=true;
  }else if(p.titleRect && SameOffset(p.titleRect->get_offsetMax(),p.oldTitleMax)){
    // A native layout rebuild may restore the unmodified bounds. Reapply the
    // saved absolute width only, never accumulate the extension each frame.
    p.titleRect->set_offsetMax(p.appliedTitleMax);
  }
}
void DisposePrompt(){
  if(!prompt)return;
  auto retired=std::move(prompt);
  RestoreNavigation(*retired);
  if(retired->view)UnityEngine::Object::Destroy(retired->view->get_gameObject());
}
void TickPrompt(bool inMenu){
  if(!prompt)return;
  auto& p=*prompt;
  if(!inMenu || !p.flow || !p.flow->get_isActivated()){
    // Scene retirement owns the old controller. Do not call dismissal on a dead flow.
    if(p.choice)EndPreparation();
    if(!p.presented || !p.view || !p.view->get_isActivated())DisposePrompt();
    else {RestoreNavigation(p);prompt.reset();}
    return;
  }
  if(p.choice && p.dismissalDeadline!=std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now()>=p.dismissalDeadline){
    p.cancelled=true;p.decision={};EndPreparation();
  }
  if(p.flow->get_isInTransition())return;
  if(!p.presented){
    if(p.cancelled){DisposePrompt();return;}
    p.oldBack=p.flow->get_showBackButton();
    p.oldTitle=std::string(p.flow->get_title());
    p.previousTop=p.flow->get_topViewController().unsafePtr();
    if(p.flow->____screenSystem){
      p.screen=p.flow->____screenSystem.unsafePtr();
      p.oldBackVisible=p.screen->____backButtonIsVisible && p.screen->____backButton &&
          p.screen->____backButton->get_gameObject()->get_activeInHierarchy();
    }
    p.navChanged=true;p.presented=true;
    p.flow->PresentViewController(p.view.ptr(),nullptr,horizontal,false);
    return;
  }
  auto top=p.flow->get_topViewController();
  bool isTop=p.view && top && top.unsafePtr()==p.view.ptr();
  if(isTop){
    if(!p.cancelled && !p.choice && !p.dismissRequested)SettleNavigation(p);
    if((p.cancelled || (p.choice && PreparationReady())) && !p.dismissRequested){
      p.dismissRequested=true;
      ReleasePromptNavigation(p);
      p.flow->DismissViewController(p.view.ptr(),horizontal,nullptr,true);
    }
    return;
  }
  // The flow no longer owns the prompt. Only now restore title and dispose it.
  // A native Back dismissal without an explicit choice never starts gameplay.
  if(p.view && p.view->get_isActivated())return;
  auto cb=std::move(p.decision);auto choice=p.choice;bool cancelled=p.cancelled;
  DisposePrompt();
  if(choice && !cancelled && cb){if(!cb(*choice))EndPreparation();}
  else if(choice)EndPreparation();
}
std::shared_ptr<Plan> active;
bool sawGameplay=false, launching=false;
std::chrono::steady_clock::time_point deadline;
Json const* Find(Json const* j,char const* key){if(!j||!j->IsObject())return nullptr;auto i=j->FindMember(key);return i==j->MemberEnd()?nullptr:&i->value;}
Json const* Any(Json const* j,char const* a,char const* b){if(auto* v=Find(j,a))return v;return Find(j,b);}
std::string Str(Json const* j){return j&&j->IsString()?std::string(j->GetString(),j->GetStringLength()):std::string();}
Json const* Settings(Json const& doc,std::string const& characteristic,int difficulty){
  static const char* const names[]={"Easy","Normal","Hard","Expert","ExpertPlus"};
  if(difficulty<0||difficulty>4)return nullptr;
  auto wanted=std::string(names[difficulty]);
  if(auto* sets=Find(&doc,"_difficultyBeatmapSets");sets&&sets->IsArray())for(auto const& set:sets->GetArray()){
    if(Str(Find(&set,"_beatmapCharacteristicName"))!=characteristic)continue;
    if(auto* maps=Find(&set,"_difficultyBeatmaps");maps&&maps->IsArray())for(auto const& map:maps->GetArray()){
      if(Str(Find(&map,"_difficulty"))==wanted)return Find(Find(&map,"_customData"),"_settings");
    }
  }
  if(auto* maps=Find(&doc,"difficultyBeatmaps");maps&&maps->IsArray())for(auto const& map:maps->GetArray()){
    if(Str(Find(&map,"characteristic"))==characteristic&&Str(Find(&map,"difficulty"))==wanted)return Any(Any(&map,"customData","_customData"),"_settings","settings");
  }
  return nullptr;
}
template<class T>std::string Display(T v){if constexpr(std::is_same_v<T,bool>)return v?"True":"False";else {std::ostringstream s;s<<v;return s.str();}}
template<class T>bool Field(Plan& p,Json const* group,char const* key,char const* label,T& field){
  auto* value=Find(group,key);if(!value)return false;T next{};
  if constexpr(std::is_same_v<T,bool>){if(!value->IsBool())return false;next=value->GetBool();}
  else if constexpr(std::is_integral_v<T>){if(!value->IsInt()||value->GetInt()<0||value->GetInt()>1000)return false;next=static_cast<T>(value->GetInt());}
  else {if(!value->IsNumber()||!std::isfinite(value->GetDouble())||std::abs(value->GetDouble())>1000)return false;next=static_cast<T>(value->GetDouble());}
  if(field==next)return false;p.rows.push_back({label,Display(field),Display(next)});field=next;return true;
}
template<class T>bool EnumField(Plan& p,Json const* group,char const* key,char const* label,T& field,std::initializer_list<std::pair<char const*,int>> names){
  auto* value=Find(group,key);if(!value)return false;auto next=field.value__;std::string before="Unknown ("+std::to_string(next)+")",after;
  for(auto [name,n]:names){if(n==field.value__)before=name;if((value->IsString()&&Str(value)==name)||(value->IsInt()&&value->GetInt()==n)){next=n;after=name;}}
  if(after.empty()||next==field.value__)return false;p.rows.push_back({label,before,after});field.value__=next;return true;
}
void Restore(){if(active&&active->graphicsChanged&&active->manager){auto& q=active->manager->__cordl_internal_get_settings().quality;auto const& a=active->previous;auto const& b=active->requested;
  MapSettingsPolicy::Restore(q,a,b);
    if(active->gameApplied&&!active->menuApplied&&active->applicator){
      // The game can reuse the same settings SO instead of invoking a fresh menu apply.
      // Restore only the native setting fields we changed; use the live manager for everything else.
      try{auto settings=active->manager->__cordl_internal_get_settings();
        active->applicator->ApplyGraphicSettings(byref(settings),SceneType::Menu);
      }catch(...){}
    }
  }active.reset();sawGameplay=false;}
void Resolve(bool accept){
  if(!prompt || prompt->cancelled || prompt->choice)return;
  prompt->choice=accept;
  prompt->dismissalDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
  // Begin the fade while the settings page is still visible. Dismissal is
  // deferred until the screen is black; the normal song browser never flashes.
  BeginPreparation();
}
}
std::shared_ptr<Plan> Read(SinglePlayerLevelSelectionFlowCoordinator* flow,std::string const& folder,std::string const& characteristic,int difficulty,bool vivifyMap){
  try{
    std::ifstream in(std::filesystem::path(folder)/"Info.dat",std::ios::binary);if(!in){in.clear();in.open(std::filesystem::path(folder)/"info.dat",std::ios::binary);}if(!in)return {};
    in.seekg(0,std::ios::end);auto size=in.tellg();if(size<=0||size>4*1024*1024)return {};in.seekg(0);std::string text(static_cast<size_t>(size),'\0');if(!in.read(text.data(),size))return {};
    rapidjson::Document doc;doc.Parse(text.data(),text.size());if(doc.HasParseError())return {};
    auto* settings=Settings(doc,characteristic,difficulty);if(!settings||!settings->IsObject())return {};
    auto p=std::make_shared<Plan>();p->levelId=std::string(flow->get_selectedBeatmapKey().levelId);p->characteristic=characteristic;p->difficulty=difficulty;auto* model=UnityEngine::Object::FindObjectOfType<PlayerDataModel*>();if(model)p->data=model->get_playerData();
    auto* player=flow->get_playerSettings();auto* mods=flow->get_gameplayModifiers();
    auto* po=Find(settings,"_playerOptions");auto* mo=Find(settings,"_modifiers");auto* gr=Find(settings,"_graphics");
    if(po&&player){p->player=PlayerSpecificSettings::New_ctor(
      player->get_leftHanded(),player->get_playerHeight(),player->get_automaticPlayerHeight(),player->get_sfxVolume(),
      player->get_reduceDebris(),player->get_noTextsAndHuds(),player->get_noFailEffects(),player->get_advancedHud(),
      player->get_autoRestart(),player->get_saberTrailIntensity(),player->get_noteJumpDurationTypeSettings(),
      player->get_noteJumpFixedDuration(),player->get_noteJumpStartBeatOffset(),player->get_hideNoteSpawnEffect(),
      player->get_adaptiveSfx(),player->get_arcsHapticFeedback(),player->get_arcVisibility(),
      player->get_environmentEffectsFilterDefaultPreset(),player->get_environmentEffectsFilterExpertPlusPreset(),player->get_headsetHapticIntensity());if(p->player){auto& x=*p->player.ptr();
#define P(key,label) p->playerChanged|=Field(*p,po,#key,"[Player Options] " label,x.___##key)
      P(_leftHanded,"Left Handed Mode");P(_playerHeight,"Player Height");P(_automaticPlayerHeight,"Automatic Player Height");P(_sfxVolume,"SFX Volume");P(_reduceDebris,"Reduce Debris");P(_noTextsAndHuds,"No Texts & HUDs");P(_noFailEffects,"No Fail Effects");P(_advancedHud,"Advanced HUD");P(_autoRestart,"Auto Restart on Fail");P(_saberTrailIntensity,"Trail Intensity");P(_noteJumpFixedDuration,"Jump Duration");P(_noteJumpStartBeatOffset,"Note Jump Offset");P(_hideNoteSpawnEffect,"Hide Note Spawning Effect");P(_adaptiveSfx,"Adaptive SFX");
#undef P
      p->playerChanged|=EnumField(*p,po,"_noteJumpDurationTypeSettings","[Player Options] Jump Duration Type",x.____noteJumpDurationTypeSettings,{{"Dynamic",0},{"Static",1}});
      p->playerChanged|=EnumField(*p,po,"_environmentEffectsFilterDefaultPreset","[Player Options] Environment Effects",x.____environmentEffectsFilterDefaultPreset,{{"AllEffects",0},{"StrobeFilter",1},{"NoEffects",10}});
      p->playerChanged|=EnumField(*p,po,"_environmentEffectsFilterExpertPlusPreset","[Player Options] Expert+ Environment Effects",x.____environmentEffectsFilterExpertPlusPreset,{{"AllEffects",0},{"StrobeFilter",1},{"NoEffects",10}});
    }}
    if(mo&&mods){p->mods=GameplayModifiers::New_ctor(mods->get_energyType(),mods->get_noFailOn0Energy(),mods->get_instaFail(),
      mods->get_failOnSaberClash(),mods->get_enabledObstacleType(),mods->get_noBombs(),mods->get_fastNotes(),
      mods->get_strictAngles(),mods->get_disappearingArrows(),mods->get_songSpeed(),mods->get_noArrows(),
      mods->get_ghostNotes(),mods->get_proMode(),mods->get_zenMode(),mods->get_smallCubes());if(p->mods){auto& x=*p->mods.ptr();
#define M(key,label) p->modsChanged|=Field(*p,mo,#key,"[Modifiers] " label,x.___##key)
      M(_noFailOn0Energy,"No Fail");M(_instaFail,"1 Life");M(_failOnSaberClash,"Fail on Saber Clash");M(_fastNotes,"Fast Notes");M(_strictAngles,"Strict Angles (beta)");M(_disappearingArrows,"Disappearing Arrows");M(_ghostNotes,"Ghost Notes");M(_noBombs,"No Bombs");M(_noArrows,"No Arrows");M(_proMode,"Pro Mode (beta)");M(_zenMode,"Zen Mode");M(_smallCubes,"Small Notes (beta)");
#undef M
      p->modsChanged|=EnumField(*p,mo,"_energyType","[Modifiers] Energy Type",x.____energyType,{{"Bar",0},{"Battery",1}});
      p->modsChanged|=EnumField(*p,mo,"_enabledObstacleType","[Modifiers] Enabled Obstacles",x.____enabledObstacleType,{{"All",0},{"FullHeightOnly",1},{"NoObstacles",2}});
      p->modsChanged|=EnumField(*p,mo,"_songSpeed","[Modifiers] Song Speed",x.____songSpeed,{{"Normal",0},{"Faster",1},{"Slower",2},{"SuperFast",3}});
    }}
    if(p->data){
      if(auto* group=Find(settings,"_environments")){
        auto* current=p->data->get_overrideEnvironmentSettings();
        if(current){bool value=current->get_overrideEnvironments();if(Field(*p,group,"_overrideEnvironments","[Environments] Override Default Environments",value)){
          p->environment=OverrideEnvironmentSettings::New_ctor();p->environment->____data=current->____data;p->environment->____overrideEnvironments=value;
        }}
      }
      if(auto* group=Find(settings,"_colors")){
        auto* current=p->data->get_colorSchemesSettings();
        if(current){bool value=current->get_overrideDefaultColors();if(Field(*p,group,"_overrideDefaultColors","[Colors] Override Default Colors",value)){
          p->colors=current;p->colorChanged=true;p->colorValue=value;
        }}
      }
    }
    if(gr){auto* helper=UnityEngine::Object::FindObjectOfType<MenuTransitionsHelper*>();if(helper&&helper->____settingsManager){p->manager=helper->____settingsManager;
      if(auto* center=UnityEngine::Object::FindObjectOfType<VRCenterAdjust*>();center&&center->____settingsManager==p->manager.ptr()&&center->____settingsApplicator)p->applicator=center->____settingsApplicator.unsafePtr();
      p->previous=p->manager->__cordl_internal_get_settings().quality;p->requested=p->previous;auto& q=p->requested;
      p->graphicsChanged|=EnumField(*p,gr,"_mirrorGraphicsSettings","[Graphics] Mirror Quality",q.mirror,{{"0",0},{"1",1},{"2",2},{"3",3}});
      if(Field(*p,gr,"_smokeGraphicsSettings","[Graphics] Smoke",q.smokeGraphics)){q.depthTexture=q.smokeGraphics;p->graphicsChanged=true;}
      p->graphicsChanged|=Field(*p,gr,"_burnMarkTrailsEnabled","[Graphics] Burn Mark Trails Enabled",q.burnMarkTrails);
      p->graphicsChanged|=Field(*p,gr,"_screenDisplacementEffectsEnabled","[Graphics] Screen Distortion Effects",q.screenDisplacementEffects);
      p->graphicsChanged|=Field(*p,gr,"_maxShockwaveParticles","[Graphics] Max Shockwave Particles",q.maxShockwaveParticles);
      // Never modify quality.mainEffect or the player's native Bloom setting.
    }}
    if(vivifyMap && GetAllowMapBloomRequests() && gr){
      auto* request=Find(gr,"_mainEffectGraphicsSettings");
      std::optional<bool> value;
      if(request){if(request->IsBool())value=request->GetBool();else if(request->IsInt()&&(request->GetInt()==0||request->GetInt()==1))value=request->GetInt()!=0;}
      if(value.value_or(false)){
        p->bloom=true;
        p->rows.push_back({"[Graphics] Vivify Bloom",Display(false),Display(true)});
      }
    }
    return p->rows.empty()?nullptr:p;
  }catch(...){return {};}
}
bool Show(SinglePlayerLevelSelectionFlowCoordinator* flow,std::shared_ptr<Plan> p,std::function<bool(bool)> cb){
  if(!p||p->rows.empty()||!flow)return false;
  if(prompt)return true;
  try {
    prompt=std::make_unique<Prompt>();auto& state=*prompt;
    state.flow=flow;state.oldTitle=std::string(flow->get_title());state.levelId=std::string(flow->get_selectedBeatmapKey().levelId);state.decision=std::move(cb);
    state.view=BSML::Helpers::CreateViewController<HMUI::ViewController*>();
    if(!state.view){prompt.reset();return false;}
    auto* parent=state.view->get_transform().unsafePtr();
    // No implicit BSML anchors/layout for the root: use the screen's own rect.
    auto* root=BSML::Lite::CreateVerticalLayoutGroup(parent);
    root->set_enabled(false);
    if(auto* fit=root->get_gameObject()->GetComponent<UnityEngine::UI::ContentSizeFitter*>())fit->set_enabled(false);
    auto* rootRect=reinterpret_cast<UnityEngine::RectTransform*>(root->get_transform().unsafePtr());
    Rect(rootRect,.025f,.03f,.975f,.97f);
    // Only the list has a round-rect background. Header and actions are outside it.
    Text(rootRect,"This map recommends these settings, do you want to change to them?\n(Your settings will be restored after the map.)",4,TMPro::TextAlignmentOptions::Center,.025f,.86f,.975f,1.03f);
    auto* listPanel=BSML::Lite::CreateVerticalLayoutGroup(rootRect);
    listPanel->set_enabled(false);
    if(auto* fit=listPanel->get_gameObject()->GetComponent<UnityEngine::UI::ContentSizeFitter*>())fit->set_enabled(false);
    auto* listRect=reinterpret_cast<UnityEngine::RectTransform*>(listPanel->get_transform().unsafePtr());
    const auto bounds=MapSettingsLayout::ForRows(p->rows.size());
    Rect(listRect,bounds.panelLeft,bounds.panelBottom,bounds.panelRight,bounds.panelTop);
    if(auto* bg=listRect->get_gameObject()->GetComponent<BSML::Backgroundable*>())bg->ApplyBackground(u"round-rect-panel");
    auto* content=BSML::Lite::CreateScrollView(listRect);
    if(!content){DisposePrompt();return false;}
    auto* external=content->GetComponent<BSML::ExternalComponents*>();
    auto* scrollRect=external?external->Get<UnityEngine::RectTransform*>():nullptr;
    if(!scrollRect){DisposePrompt();return false;}
    Rect(scrollRect,.015f,.02f,.985f,.98f);
    auto* layout=content->GetComponent<UnityEngine::UI::VerticalLayoutGroup*>();
    if(!layout){DisposePrompt();return false;}
    layout->set_childControlHeight(true);layout->set_childControlWidth(true);
    layout->set_childForceExpandWidth(true);layout->set_childForceExpandHeight(false);
    auto* contentParent=content->get_transform().unsafePtr();
    for(auto const& r:p->rows){
      auto* row=BSML::Lite::CreateHorizontalLayoutGroup(contentParent);
      row->set_enabled(false);
      if(auto* fit=row->get_gameObject()->GetComponent<UnityEngine::UI::ContentSizeFitter*>())fit->set_enabled(false);
      auto* rect=reinterpret_cast<UnityEngine::RectTransform*>(row->get_transform().unsafePtr());
      auto* el=row->get_gameObject()->GetComponent<UnityEngine::UI::LayoutElement*>();
      if(!el)el=row->get_gameObject()->AddComponent<UnityEngine::UI::LayoutElement*>();
      el->set_minHeight(6.f);el->set_preferredHeight(6.f);el->set_preferredWidth(100.f);
      Text(rect,r.label,4,TMPro::TextAlignmentOptions::Left,.02f,0,.62f,1);
      Text(rect,r.oldValue+" -> "+r.newValue,4,TMPro::TextAlignmentOptions::Right,.63f,0,.98f,1);
    }
    auto* decline=BSML::Lite::CreateUIButton(rootRect,u"Decline","PracticeButton",{0,0},{24,10},[]{Resolve(false);});
    auto* confirm=BSML::Lite::CreateUIButton(rootRect,u"Accept","PlayButton",{0,0},{24,10},[]{Resolve(true);});
    if(!decline||!confirm){DisposePrompt();return false;}
    Rect(reinterpret_cast<UnityEngine::RectTransform*>(decline->get_transform().unsafePtr()),.31f,bounds.buttonBottom,.49f,bounds.buttonTop);
    Rect(reinterpret_cast<UnityEngine::RectTransform*>(confirm->get_transform().unsafePtr()),.51f,bounds.buttonBottom,.69f,bounds.buttonTop);
    return true; // TickPrompt waits for the current HMUI transition to settle.
  }catch(...){if(prompt && !prompt->presented)DisposePrompt();else CancelPrompt();return false;}
}
void CancelPrompt(){
  if(!prompt)return;
  prompt->cancelled=true;prompt->decision={};
  if(prompt->choice)EndPreparation();
  if(!prompt->presented)DisposePrompt();
}
bool HandleBack(SinglePlayerLevelSelectionFlowCoordinator* flow,HMUI::ViewController* top){
  if(!prompt||!prompt->flow||prompt->flow.ptr()!=flow||!prompt->view||prompt->view.ptr()!=top)return false;
  if(!prompt->choice)CancelPrompt(); // ignore double input after acceptance/fade starts
  return true;
}
bool HasPrompt(){return static_cast<bool>(prompt);}
bool PreserveClosingPrompt(std::string_view levelId){
  // HMUI presentation/dismissal may refresh the same song selection. The
  // launch closure still rechecks the exact characteristic/difficulty.
  return prompt && !prompt->cancelled && prompt->levelId==levelId;
}
void Launch(std::shared_ptr<Plan> const& p,std::function<void()> const& start){
  Restore();if(!p){start();return;}active=p;sawGameplay=false;deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
  if(p->graphicsChanged&&p->manager){auto& q=p->manager->__cordl_internal_get_settings().quality;
#define APPLY(field) if(p->previous.field!=p->requested.field){p->previous.field=q.field;q.field=p->requested.field;}
    if(p->previous.mirror.value__!=p->requested.mirror.value__){p->previous.mirror=q.mirror;q.mirror=p->requested.mirror;}APPLY(smokeGraphics);APPLY(depthTexture);APPLY(burnMarkTrails);APPLY(screenDisplacementEffects);APPLY(maxShockwaveParticles);
#undef APPLY
  }
  // The actual scene-setup hooks replace copied parameters for this exact map.
  // Do not write to PlayerData (including colors/environment), even temporarily:
  // other mods and game UI can save it synchronously on property changes.
  launching=true;
  try{start();}catch(...){launching=false;Restore();throw;}
  launching=false;
}
void Tick(bool inMenu){
  try{TickPrompt(inMenu);}catch(...){CancelPrompt();EndPreparation();}
  if(!active)return;
  if(inMenu){if(sawGameplay||std::chrono::steady_clock::now()>=deadline)Restore();return;}
  sawGameplay=true;
  // Some platform launch paths reuse graphics settings without calling the
  // applicator. Apply once after a real gameplay audio controller exists.
  if(!active->graphicsChanged||active->gameApplied||!active->manager||active->graphicsAttempts>=8)return;
  int frame=UnityEngine::Time::get_frameCount();if(frame<active->nextGraphicsAttempt)return;
  active->nextGraphicsAttempt=frame+60;++active->graphicsAttempts;
  try{
    auto* audio=UnityEngine::Object::FindObjectOfType<AudioTimeSyncController*>();if(!audio)return;
    if(!active->applicator){auto* center=UnityEngine::Object::FindObjectOfType<VRCenterAdjust*>();
      if(center&&center->____settingsManager==active->manager.ptr()&&center->____settingsApplicator)active->applicator=center->____settingsApplicator.unsafePtr();}
    if(active->applicator){auto settings=active->manager->__cordl_internal_get_settings();
      active->applicator->ApplyGraphicSettings(byref(settings),SceneType::Game);
      active->gameApplied=true;
    }
  }catch(...){}
}
PlayerSpecificSettings* LaunchPlayer(){return launching&&active&&active->playerChanged&&active->player?active->player.ptr():nullptr;}
GameplayModifiers* LaunchModifiers(){return launching&&active&&active->modsChanged&&active->mods?active->mods.ptr():nullptr;}
std::optional<bool> BloomRequest(){return active?active->bloom:std::nullopt;}
void MarkGraphicsApplied(SettingsApplicatorSO* applicator,bool game){
  if(!active||!active->graphicsChanged)return;
  if(applicator)active->applicator=applicator;
  if(game){active->gameApplied=true;active->menuApplied=false;}else active->menuApplied=true;
}
void OverrideLaunchParameters(BeatmapKey& key,PlayerSpecificSettings*& player,GameplayModifiers*& modifiers,
                              OverrideEnvironmentSettings*& environment,ColorScheme*& color){
  if(!active||std::string(key.levelId)!=active->levelId||key.difficulty.value__!=active->difficulty||
    !key.beatmapCharacteristic||std::string(key.beatmapCharacteristic->get_serializedName())!=active->characteristic)return;
  // Apply to the actual scene setup arguments even when another mod or the game
  // has cached menu parameters before StartLevel, including restart of this map.
  if(active->playerChanged&&active->player)player=active->player.ptr();
  if(active->modsChanged&&active->mods)modifiers=active->mods.ptr();
  if(active->environment)environment=active->environment.ptr();
  if(active->colorChanged&&active->colors)color=active->colorValue?active->colors->GetSelectedColorScheme():nullptr;
}
bool OverrideQuality(BeatSaber::Settings::Settings& settings,bool game){
  if(!active||!active->graphicsChanged)return false;
  MapSettingsPolicy::Merge(settings.quality,active->previous,active->requested,game);
  return true;
}
std::optional<bool> LeftHanded(){if(active&&active->playerChanged&&active->player)return active->player->get_leftHanded();return {};}
std::optional<bool> ReduceDebris(){if(active&&active->playerChanged&&active->player)return active->player->get_reduceDebris();return {};}
}
