#pragma once

// Field Of View % through OpenXR (0.16.10). The headset's runtime hands Unity
// each eye's view angles every frame (xrLocateViews), and Unity builds the
// eye projections from them, replacing whatever a mod set on the camera: every
// 0.15.16-0.16.9 log said "the headset replaced the widened projection".
// Widening the angles the runtime returns makes the game draw more of the
// scene; telling the compositor the original angles when the frame is
// submitted (xrEndFrame) shows that wider picture in the real field of view,
// the way a flat game's FOV slider works.
namespace Vivify::XrFieldOfView {

// 100 leaves the views as the runtime gives them; 101-150 widens them. Hooks
// the runtime the first time a value above 100 is asked for. Returns false
// when the runtime could not be hooked (the reason is logged once).
bool SetPercent(int percent);

// Diagnostics for the session log: views widened and projection views given
// their original angles back since the last call.
void LogActivity();

}  // namespace Vivify::XrFieldOfView
