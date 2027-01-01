#pragma once
#include <cmath>
#include <string_view>
namespace Vivify::FluxBloomPolicy {
// Both supplied Flux charts assign GeometryDissolve notes at beat 528 (140.8s
// at 225 BPM). Set up the compatible game effect a little before that event.
inline bool Wanted(int bloomMode, bool nativeFlux, bool loweredBundle, bool gameplay,
                   bool blitsDisabled, float songTime) {
  return bloomMode==0 && nativeFlux && loweredBundle && gameplay && !blitsDisabled &&
         std::isfinite(songTime) && songTime>=138.0f;
}
inline bool OptedOut(std::string_view mode) { return mode=="off"; }
inline bool UseSetup(bool wanted, bool optedOut, bool currentEffectValid, bool gameHasPost) {
  return wanted && !optedOut && currentEffectValid && !gameHasPost;
}
}
