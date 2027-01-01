#pragma once
#include <algorithm>
#include <cmath>
#include <string_view>
namespace Vivify::BorrowedModelPolicy {
inline constexpr bool Markerless(std::string_view stem) {
  return stem.ends_with("noarrow")||stem.ends_with("arrowless")||stem.ends_with("nomarker");
}
inline float Visibility(float cutout) {
  return std::isfinite(cutout)?1.f-std::clamp(cutout,0.f,1.f):1.f;
}
inline float Scale(float visibility) {
  return std::isfinite(visibility)?std::clamp(visibility,0.0001f,1.f):1.f;
}
inline bool Chromatic(float r,float g,float b) {
  return std::isfinite(r)&&std::isfinite(g)&&std::isfinite(b)&&std::max({r,g,b})-std::min({r,g,b})>.06f;
}
inline bool SameHue(float r,float g,float b,float x,float y,float z) {
  if(!Chromatic(r,g,b)||!Chromatic(x,y,z))return false;
  float a=std::max({r,g,b}),c=std::max({x,y,z});
  return a>.0001f&&c>.0001f&&std::abs(r/a-x/c)<.12f&&std::abs(g/a-y/c)<.12f&&std::abs(b/a-z/c)<.12f;
}
}
