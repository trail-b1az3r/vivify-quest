// R142F.5: launch-scoped VR fade and progress display. Never use modal UI fade.
#include "VivifyMapSettings.hpp"
#include "bsml/shared/BSML.hpp"
#include "bsml/shared/Helpers/utilities.hpp"
#include "GlobalNamespace/OVRScreenFade.hpp"
#include "HMUI/CurvedTextMeshPro.hpp"
#include "HMUI/ImageView.hpp"
#include "TMPro/FontStyles.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/Canvas.hpp"
#include "UnityEngine/RenderMode.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/Color.hpp"
#include "beatsaber-hook/shared/utils/typedefs-wrappers.hpp"
#include <algorithm>
#include <chrono>
#include <memory>
#include <vector>

namespace Vivify::MapSettings {
namespace {
using Clock=std::chrono::steady_clock;
using namespace UnityEngine;
struct Loading {
  SafePtrUnity<GameObject> root;
  SafePtrUnity<GlobalNamespace::OVRScreenFade> fade;
  SafePtrUnity<Material> fadeMaterial;
  SafePtrUnity<HMUI::ImageView> backdrop,bar;
  SafePtrUnity<HMUI::CurvedTextMeshPro> title,percentText,status;
  std::vector<SafePtrUnity<Material>> materials;
  Color previousColor{};
  float previousAlpha=0.f,lastAlpha=0.f;
  int previousQueue=-1;
  bool ownsFade=false,ownsQueue=false;
  int blackFrame=-1,completionFrame=-1,percent=-1;
  std::string stage;
  Clock::time_point started=Clock::now(),handoffDeadline{};
};
std::unique_ptr<Loading> screen;
constexpr int kFadeQueue=3999,kProgressQueue=5000;
void Rect(RectTransform* r,float l,float b,float right,float t){
  r->set_anchorMin({l,b});r->set_anchorMax({right,t});r->set_offsetMin({0,0});r->set_offsetMax({0,0});
}
Material* OverlayMaterial(Loading& s,Material* source){
  if(!source)return nullptr;
  auto* material=Material::New_ctor(source);s.materials.emplace_back(material);
  material->set_renderQueue(kProgressQueue);
  // Preserve the actual game UI/TMP shaders, but make this private instance
  // draw independently of menu depth when the shader exposes a depth test.
  if(material->HasProperty(u"_ZTest"))material->SetInt(u"_ZTest",8);
  if(material->HasProperty(u"_ZTestMode"))material->SetInt(u"_ZTestMode",8);
  if(material->HasProperty(u"unity_GUIZTestMode"))material->SetInt(u"unity_GUIZTestMode",8);
  return material;
}
HMUI::CurvedTextMeshPro* Text(Loading& s,Transform* parent,StringW text,float size,float l,float b,float r,float t){
  auto* out=BSML::Lite::CreateText(parent,text,TMPro::FontStyles::Normal,size);
  Rect(reinterpret_cast<RectTransform*>(out->get_transform().unsafePtr()),l,b,r,t);
  out->set_alignment(TMPro::TextAlignmentOptions::Center);out->set_enableWordWrapping(true);
  out->set_enableAutoSizing(true);out->set_fontSizeMin(size*.7f);out->set_fontSizeMax(size);
  out->set_color(Color(1,1,1,1));out->set_raycastTarget(false);
  if(auto* material=OverlayMaterial(s,out->get_fontSharedMaterial().unsafePtr()))out->set_fontSharedMaterial(material);
  return out;
}
HMUI::ImageView* Image(Loading& s,Transform* parent,Color color,float l,float b,float r,float t,bool blocker=false){
  auto* out=BSML::Lite::CreateImage(parent,BSML::Utilities::ImageResources::GetWhitePixel());
  Rect(out->get_rectTransform().unsafePtr(),l,b,r,t);out->set_color(color);out->set_raycastTarget(blocker);
  if(auto* material=OverlayMaterial(s,out->get_material().unsafePtr()))out->set_material(material);
  return out;
}
void SetFade(Loading& s,float alpha){
  if(s.ownsFade && s.fade){
    s.fade->___fadeColor=Color(0,0,0,1);
    s.fade->SetExplicitFade(std::max(s.previousAlpha,alpha));
    s.lastAlpha=std::max(s.previousAlpha,alpha);
  }
  // A large, head-relative UI quad also blocks interaction with the invisible
  // song browser and provides a fallback if the native fade is unavailable.
  if(s.backdrop)s.backdrop->set_color(Color(0,0,0,alpha));
}
}
void BeginPreparation(){
  if(screen)return;
  screen=std::make_unique<Loading>();auto& s=*screen;
  try{
    auto native=GlobalNamespace::OVRScreenFade::get_instance();
    if(native){
      s.fade=native.unsafePtr();s.previousAlpha=s.fade->___explicitFadeAlpha;
      s.lastAlpha=s.previousAlpha;s.previousColor=s.fade->___fadeColor;s.ownsFade=true;
      if(s.fade->___fadeMaterial){s.fadeMaterial=s.fade->___fadeMaterial.unsafePtr();
        s.previousQueue=s.fadeMaterial->get_rawRenderQueue();s.ownsQueue=true;
        s.fadeMaterial->set_renderQueue(kFadeQueue);
      }
    }
    auto camera=Camera::get_main();
    // Use the active headset camera (or the native VR fade transform).
    Transform* anchor=camera?camera->get_transform().unsafePtr():(s.fade?s.fade->get_transform().unsafePtr():nullptr);
    if(anchor){
      s.root=BSML::Lite::CreateCanvas();
      s.root->set_name(u"Vivify Launch Progress");
      auto* canvas=s.root->GetComponent<Canvas*>();
      canvas->set_renderMode(RenderMode::WorldSpace);canvas->set_overrideSorting(true);canvas->set_sortingOrder(32760);
      if(camera)canvas->set_worldCamera(camera.unsafePtr());
      auto* rect=s.root->GetComponent<RectTransform*>();
      rect->SetParent(anchor,false);rect->set_localPosition({0,0,.70f});rect->set_localRotation(Quaternion(0,0,0,1));
      rect->set_localScale({.005f,.005f,.005f});rect->set_sizeDelta({100,60});
      auto* parent=s.root->get_transform().unsafePtr();
      // Large solid-black backdrop behind the progress content: no view of
      // the song list even if a platform has different fade sorting rules.
      s.backdrop=Image(s,parent,Color(0,0,0,0),-8,-8,9,9,true);
      s.title=Text(s,parent,u"Preparing map",6,.05f,.70f,.95f,.91f);
      s.percentText=Text(s,parent,u"0%",7,.05f,.47f,.95f,.70f);
      Image(s,parent,Color(.16f,.16f,.18f,1),.10f,.40f,.90f,.44f);
      s.bar=Image(s,parent,Color(0,.68f,1,1),.10f,.40f,.10f,.44f);
      s.status=Text(s,parent,u"Checking compatibility...",4,.04f,.08f,.96f,.35f);
    }
    SetFade(s,0.f);
  }catch(...){
    // Do not strand a user on a black screen if a particular game UI asset is
    // unavailable. Release all state; the ordinary readiness gates still work.
    EndPreparation();
  }
}
bool HasPreparation(){return static_cast<bool>(screen);}
void TickPreparation(bool inMenu){
  if(!screen)return;
  if(!inMenu || (screen->completionFrame>=0 && Clock::now()>=screen->handoffDeadline)){
    EndPreparation();return;
  }
  auto& s=*screen;
  try{
    if(s.blackFrame<0){
      float elapsed=std::chrono::duration<float>(Clock::now()-s.started).count();
      float alpha=std::clamp(elapsed/.18f,0.f,1.f);
      SetFade(s,alpha);
      if(alpha>=1.f)s.blackFrame=Time::get_frameCount();
    }
  }catch(...){EndPreparation();}
}
bool PreparationReady(){
  // At least two Update frames after setting fully opaque, so a rendered
  // black frame is submitted before the first synchronous bundle operation.
  return !screen || (screen->blackFrame>=0 && Time::get_frameCount()>=screen->blackFrame+2);
}
void PreparationStatus(int percent,std::string const& stage){
  if(!screen || screen->completionFrame>=0)return;
  auto& s=*screen;
  percent=std::clamp(percent,std::max(0,s.percent),100);
  try{
    if(percent!=s.percent){s.percent=percent;
      if(s.percentText)s.percentText->set_text(StringW(std::to_string(percent)+"%"));
      if(s.bar)Rect(s.bar->get_rectTransform().unsafePtr(),.10f,.40f,.10f+.80f*percent/100.f,.44f);
    }
    if(stage!=s.stage){s.stage=stage;if(s.status)s.status->set_text(StringW(stage));}
  }catch(...){EndPreparation();}
}
bool PreparationComplete(){
  if(!screen)return true;
  if(screen->completionFrame<0){
    PreparationStatus(100,"Starting gameplay...");
    if(!screen)return true;
    screen->completionFrame=Time::get_frameCount();
    screen->handoffDeadline=Clock::now()+std::chrono::seconds(15);
    return false;
  }
  return Time::get_frameCount()>=screen->completionFrame+2;
}
void PreparationSceneWillDismiss(){
  // On successful launch keep black until the active scene leaves MainMenu.
  // Ordinary scene changes and cancellations must release our fade.
  if(screen && screen->completionFrame<0)EndPreparation();
}
void EndPreparation(){
  if(!screen)return;
  auto retired=std::move(screen); // re-entrancy safe, including scene teardown
  try{if(retired->root){retired->root->SetActive(false);Object::Destroy(retired->root.ptr());}}catch(...){}
  try{if(retired->ownsFade && retired->fade){
    retired->fade->___fadeColor=retired->previousColor;
    // Restore only the explicit channel we owned. Leave game animation/UI
    // fade channels untouched, including a scene transition's normal fade.
    if(retired->fade->___explicitFadeAlpha==retired->lastAlpha)
      retired->fade->SetExplicitFade(retired->previousAlpha);
  }}catch(...){}
  try{if(retired->ownsQueue && retired->fadeMaterial && retired->fadeMaterial->get_rawRenderQueue()==kFadeQueue)
    retired->fadeMaterial->set_renderQueue(retired->previousQueue);}catch(...){}
  for(auto& material:retired->materials){try{if(material)Object::Destroy(material.ptr());}catch(...){}}
}
}
