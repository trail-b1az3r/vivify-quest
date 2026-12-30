#pragma once

// Beat Saber 1.45.3 and later draw with URP, which draws only shader passes
// tagged for it (or untagged). Maps are built for the old pipeline, where
// ordinary lit shaders (Standard, surface shaders, Poiyomi) tag their main pass
// "ForwardBase": URP leaves those objects out without a word. While a Vivify
// map plays, these passes are drawn too, with the light values they read.
namespace Vivify::UrpLegacyShaders {
void InstallHooks();
// Once a frame, before any camera renders.
void Update();
}  // namespace Vivify::UrpLegacyShaders
