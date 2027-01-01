#pragma once
#include <cmath>
#include <algorithm>
#include <cstddef>
namespace Vivify::DepthContract {
enum class Polarity { Unknown=0, Forward=1, Reversed=2 };
struct Stats {
  unsigned valid=0, invalid=0, zero=0, one=0, middle=0;
  float minimum=1.0f, maximum=0.0f;
  void Add(float x) {
    if (!std::isfinite(x) || x < -0.00001f || x > 1.00001f) {++invalid;return;}
    ++valid;minimum=std::min(minimum,x);maximum=std::max(maximum,x);
    if(x<=0.00001f) ++zero; else if(x>=0.99999f) ++one; else ++middle;
  }
  Polarity ClearPolarity() const {
    if(valid<16 || invalid>valid/4) return Polarity::Unknown;
    if(zero*3u>=valid*2u) return Polarity::Reversed;
    if(one*3u>=valid*2u) return Polarity::Forward;
    return Polarity::Unknown;
  }
};
// auto (0), raw (1), scene-only (2), both (3), note-only (4); inputs are only raw-depth
// comparators, not shaders using Unity's linearization helpers.
struct Decision {bool scene=false,note=false;};
inline Decision Select(int mode, bool forwardScene, Polarity note) {
  if(mode==1)return {};
  if(mode==2)return {true,false};
  if(mode==3)return {true,true};
  if(mode==4)return {false,true};
  return {forwardScene,note==Polarity::Forward || (note==Polarity::Unknown && forwardScene)};
}
// A shader that checks only note depth > 0 expects a zero far-clear value.
// It must never receive a substituted scene depth, even in manual modes.
inline Decision SelectNoteMask(int mode, bool forwardScene, Polarity note) {
  auto d=Select(mode,forwardScene,note);
  return {false,d.note};
}

}
