#pragma once
#include <cstdint>
namespace Vivify::FastRuntimeR129 {
inline constexpr bool Strict() noexcept { return false; }
inline constexpr int NativeAuditFrames=6;
inline constexpr int ProbeDiscoveryFrames=12;
struct ProofStamp {
  int frame=-1;uintptr_t camera=0;uint32_t mask=0;bool noShadows=false;
  constexpr void Invalidate() {frame=-1;camera=0;}
  constexpr bool Reusable(int now,uintptr_t cam,uint32_t layers,bool shadows) const {
    return frame>=0 && now>=frame && now-frame<NativeAuditFrames && camera==cam && cam!=0 && mask==layers && noShadows==shadows;
  }
  constexpr void Commit(int now,uintptr_t cam,uint32_t layers,bool shadows) {frame=now;camera=cam;mask=layers;noShadows=shadows;}
};
constexpr bool Due(int now,int last,int cadence) {return last<0 || now<last || now-last>=cadence;}
}
