#include "VivifyParticleApi.hpp"
#include <cassert>
using namespace Vivify::ParticleApi;
struct Missing {};
struct Partial { int get_cullingMode() { return 0; } };
struct Main {
  enum class Mode { Automatic, AlwaysSimulate };
  Mode mode = Mode::Automatic;
  bool loop = true, playOnAwake = true;
  Mode get_cullingMode() { return mode; }
  void set_cullingMode(Mode v) { mode = v; }
  bool get_loop() { return loop; }
  bool get_playOnAwake() { return playOnAwake; }
};
struct Emitter {
  bool enabled = true;
  bool get_enabled() { return enabled; }
};
struct Particle {
  Emitter emitter;
  bool playing = false;
  int plays = 0;
  Emitter get_emission() { return emitter; }
  bool get_isPlaying() { return playing; }
  void Play(bool children) { assert(!children); ++plays; }
};
struct Renderer {
  bool occlusion = true;
  void set_allowOcclusionWhenDynamic(bool b) { occlusion = b; }
};
int main() {
  Missing missing; Partial partial; Main main; Particle p; Renderer r;
  TryAlwaysSimulate(missing); TryAlwaysSimulate(partial); TryAlwaysSimulate(main);
  assert(main.mode == Main::Mode::AlwaysSimulate);
  assert(!IsContinuous(missing)); assert(IsContinuous(main));
  main.loop = false; assert(!IsContinuous(main));
  assert(!HasEnabledEmission(&missing)); assert(HasEnabledEmission(&p));
  TryDisableDynamicOcclusion(&missing); TryDisableDynamicOcclusion(&r); assert(!r.occlusion);
  int next = 0; RecoverIfStopped(&missing, 0, next); assert(next == 0);
  RecoverIfStopped(&p, 0, next); assert(p.plays == 1 && next == 30);
  RecoverIfStopped(&p, 29, next); assert(p.plays == 1);
  p.playing = true; RecoverIfStopped(&p, 30, next); assert(p.plays == 1);
  p.playing = false; p.emitter.enabled = false; RecoverIfStopped(&p, 30, next); assert(p.plays == 1);
  p.emitter.enabled = true; RecoverIfStopped(&p, 30, next); assert(p.plays == 2 && next == 60);
}
