#pragma once
#include <optional>
namespace Vivify::MapSettingsPolicy {
// This does not read or write native game Bloom; it selects the existing
// Vivify runtime effect override. nullopt preserves the global preference.
inline int BloomMode(int global,std::optional<bool> request,bool vivify) noexcept {
  // Map acceptance must use the same initialized Vivify path as the mod setting.
  return request ? (*request?(vivify?1:2):0) : global;
}
inline bool BloomForced(int global,bool vivify) noexcept {
  return global==2 || (global==1 && vivify);
}
template<class Quality,class Fn> void Visit(Quality& live,Quality const& original,Quality const& requested,Fn fn){
  fn(live.mirror.value__,original.mirror.value__,requested.mirror.value__);
  fn(live.smokeGraphics,original.smokeGraphics,requested.smokeGraphics);
  fn(live.depthTexture,original.depthTexture,requested.depthTexture);
  fn(live.burnMarkTrails,original.burnMarkTrails,requested.burnMarkTrails);
  fn(live.screenDisplacementEffects,original.screenDisplacementEffects,requested.screenDisplacementEffects);
  fn(live.maxShockwaveParticles,original.maxShockwaveParticles,requested.maxShockwaveParticles);
}
template<class Quality> void Merge(Quality& live,Quality const& original,Quality const& requested,bool game){
  Visit(live,original,requested,[&](auto& value,auto before,auto after){if(before!=after)value=game?after:before;});
}
template<class Quality> void Restore(Quality& live,Quality const& original,Quality const& requested){
  Visit(live,original,requested,[](auto& value,auto before,auto after){if(before!=after&&value==after)value=before;});
}
}
