#pragma once

#include <type_traits>

namespace Vivify::ParticleApi {
// bs-cordl only emits bindings retained by the target game's IL2CPP metadata.
// Do not include or name a generated enum which may not exist on 1.40.8.
template<class Main>
void TryAlwaysSimulate(Main& main) {
  if constexpr (requires { main.get_cullingMode(); }) {
    using Mode = std::remove_cvref_t<decltype(main.get_cullingMode())>;
    if constexpr (requires { main.set_cullingMode(Mode::AlwaysSimulate); })
      main.set_cullingMode(Mode::AlwaysSimulate);
  }
}

template<class Main>
bool IsContinuous(Main& main) {
  if constexpr (requires { main.get_loop(); main.get_playOnAwake(); })
    return main.get_loop() && main.get_playOnAwake();
  return false;
}

template<class Particle>
bool HasEnabledEmission(Particle* particle) {
  if constexpr (requires { particle->get_emission().get_enabled(); })
    return particle->get_emission().get_enabled();
  return false;
}

// Only used for deliberately suppressed Flux outro note particles.
template<class Particle>
void DisableEmissionAndAutoplay(Particle* particle) {
  if constexpr (requires { particle->get_emission(); }) {
    auto emission=particle->get_emission();
    if constexpr (requires { emission.set_enabled(false); }) emission.set_enabled(false);
  }
  if constexpr (requires { particle->get_main(); }) {
    auto main=particle->get_main();
    if constexpr (requires { main.set_playOnAwake(false); }) main.set_playOnAwake(false);
  }
}

template<class Renderer>
void TryDisableDynamicOcclusion(Renderer* renderer) {
  if constexpr (requires { renderer->set_allowOcclusionWhenDynamic(false); })
    renderer->set_allowOcclusionWhenDynamic(false);
}

template<class Particle>
void RecoverIfStopped(Particle* particle, int frame, int& nextRecoveryFrame) {
  if constexpr (requires { particle->get_isPlaying(); particle->Play(false); }) {
    if (frame >= nextRecoveryFrame && !particle->get_isPlaying() && HasEnabledEmission(particle)) {
      nextRecoveryFrame = frame + 30;
      particle->Play(false);
    }
  }
}
}
