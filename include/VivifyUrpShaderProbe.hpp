#pragma once

// Beat Saber 1.45.3 and later: what the graphics driver actually holds for a
// converted map's shaders. Converted shaders were seen to draw nothing there
// while maps built for Quest drew, and no log said why. This reads, once per
// level, the matrices those shaders were given, and changes nothing.
#ifdef VIVIFY_GAME_1_45_3
namespace Vivify::UrpShaderProbe {
void Update(bool convertedBundle, float songTime);
}
#endif
