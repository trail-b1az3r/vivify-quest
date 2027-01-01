#pragma once
namespace UnityEngine { class RenderTexture; }
namespace Vivify::DepthCopy {
// Main thread only. Uses the original PC Vivify depth-copy materials,
// translated to GLES, including explicit per-layer array destinations.
bool Prepare();
bool Copy(UnityEngine::RenderTexture* destination, bool invert = false);
// Draw a selected global depth-array slice into a linear RGBA8 2D probe.
bool Probe(UnityEngine::RenderTexture* destination, int eye, bool calibration);
}
