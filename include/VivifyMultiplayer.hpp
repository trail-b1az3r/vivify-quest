#pragma once

// Multiplayer. Every connected player has a beatmap data copy and a callbacks
// controller of their own, and all of them run map events in this game.
namespace GlobalNamespace {
class BeatmapCallbacksController;
}

namespace Vivify::Multiplayer {
void InstallHooks();
// Whether this controller plays the map for the person wearing the headset.
// Always true outside multiplayer.
bool IsLocalPlayer(GlobalNamespace::BeatmapCallbacksController* controller);
// Forget the controllers seen so far (a level ended).
void Reset();
}  // namespace Vivify::Multiplayer
