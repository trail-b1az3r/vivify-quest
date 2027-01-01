#pragma once
#include <string_view>
#include <array>
#include <cmath>
namespace Vivify::YouNotes {
inline constexpr std::string_view Portal="assets/prefabs/notes/portalnote.prefab";
inline constexpr std::string_view Glass="assets/prefabs/notes/glassnote.prefab";
inline constexpr std::string_view Chain="assets/prefabs/notes/glassnotechain.prefab";
inline constexpr std::string_view Link="assets/prefabs/notes/glassnotechainlink.prefab";
inline constexpr std::string_view Asset(bool drop,bool outro,bool other,std::string_view object){
  if(other||drop==outro)return {};
  if(object=="colorNotes")return drop?Portal:Glass;
  if(outro&&object=="burstSliders")return Chain;
  if(outro&&object=="burstSliderElements")return Link;
  return {};
}
// Both original supplied difficulties share these exact authored drop/outro
// beats. Use only if track identity has been lost, never on a different map.
inline bool AtBeat(float beat,std::string_view object,bool drop){
  if(!std::isfinite(beat))return false;
  if(object=="colorNotes"){
    constexpr std::array<float,24> portal{112.5f,114.25f,116.f,117.75f,119.5f,121.25f,123.f,124.75f,125.5f,125.75f,126.25f,126.5f,128.25f,130.f,131.75f,133.5f,135.25f,137.f,138.75f,139.75f,140.f,140.25f,140.5f,140.75f};
    constexpr std::array<float,9> glass{144.75f,148.75f,152.75f,156.75f,160.75f,164.75f,168.75f,171.75f,172.75f};
    if(drop){for(float b:portal)if(std::abs(beat-b)<0.002f)return true;}
    else for(float b:glass)if(std::abs(beat-b)<0.002f)return true;
  }else if(!drop&&(object=="burstSliders"||object=="burstSliderElements")){
    for(float start:{148.75f,156.75f,164.75f}){
      if(object=="burstSliders"&&std::abs(beat-start)<0.002f)return true;
      if(object=="burstSliderElements"&&beat>=start-0.002f&&beat<=start+0.064f)return true;
    }
  }
  return false;
}
inline constexpr bool GlassAsset(std::string_view asset){return asset==Glass||asset==Chain||asset==Link;}
inline constexpr bool OwnedAsset(std::string_view asset){return asset==Portal||GlassAsset(asset);}
}
