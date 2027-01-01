#include "VivifyFluxR100Policy.hpp"
#include "VivifyParticleApi.hpp"
#include <cassert>
#include <iostream>
struct Particle {
  bool emission=true, autoplay=true;
  struct Emission { bool& enabled; void set_enabled(bool v){enabled=v;} };
  struct Main { bool& play; void set_playOnAwake(bool v){play=v;} };
  Emission get_emission(){return {emission};}
  Main get_main(){return {autoplay};}
};
struct Missing {};
int main(){using namespace Vivify::FluxR100Policy;
  auto low="triangle-r100f-r102f-r134-r136-123.r94f.vivify";
  auto normal="triangle-r133-full-r136-123.r94f.vivify";
  assert(CompactBundle(low)&&!FullBundle(low)&&PreparedBundle(low));
  assert(FullBundle(normal)&&!CompactBundle(normal)&&PreparedBundle(normal));
  assert(PreparedBundle("triangle-r133-full-123.r94f.vivify"));
  assert(!PreparedBundle("triangle-r133-full-r136-123.r94f.vivify.stage"));
  assert(!PreparedBundle("triangle-r119-sweet-corners-123.r94f.vivify"));
  assert(!PreparedBundle("bundleAndroid2021.vivify"));
  assert(Slots(false)==12&&Slots(true)==3);
  assert(Note("assets/morenotefucky/geodissolvenote.prefab"));
  assert(Note("assets/morenotefucky/geodissolvenotenoarrow.prefab"));
  assert(Debris("assets/morenotefucky/geodissolvenotedebris.prefab"));
  assert(!Note("assets/morenotefucky/geodissolvenotedebris.prefab"));
  assert(!Note("assets/other.prefab")&&!Debris("assets/other.prefab"));
  Particle p;Vivify::ParticleApi::DisableEmissionAndAutoplay(&p);assert(!p.emission&&!p.autoplay);
  Missing m;Vivify::ParticleApi::DisableEmissionAndAutoplay(&m);
  std::cout<<"R136F quality and optional particle bindings: 13 assertions passed\n";
}
