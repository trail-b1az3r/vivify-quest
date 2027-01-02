#pragma once

// Beat Saber 1.45.3 and later draw with URP, which never calls the camera
// messages the old pipeline did (OnPreCull, OnPreRender, OnPostRender,
// Camera.onPreCull, Camera.onPostRender). URP has its own pair of events: one
// before a camera decides what it sees, one after its frame has been handed
// over. Everything Vivify does around a camera runs from those two here.
namespace Vivify::UrpCameraEvents {
// Once a frame; subscribes the first time it is called.
void Update();
}  // namespace Vivify::UrpCameraEvents
