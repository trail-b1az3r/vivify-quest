#pragma once
#include <algorithm>
#include <cmath>
#include <string_view>
namespace Vivify::FluxOutroPolicy {
// Supplied song.egg is 157.878s; complete fade before the scene transition.
inline float FinalFade(float songTime){
  if(!std::isfinite(songTime))return 0.f;
  float t=std::clamp((songTime-156.45f)/1.15f,0.f,1.f);
  return t*t*(3.f-2.f*t);
}
inline bool BloomTarget(std::string_view n){
  return n=="_ScreenTex"||n=="_Half"||n=="_Quarter"||n=="_Eigth"||n=="_Sixteenth"||n=="_EigthUp"||n=="_QuarterUp"||n=="_HalfUp";
}
}
