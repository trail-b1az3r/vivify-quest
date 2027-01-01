#pragma once
#include <cstddef>

namespace Vivify::MapSettingsLayout {
// Restore the original R142F.8 horizontal span; retain the approved fixed
// height and R142F.12 upward positioning for every row count.
struct Bounds {
    float panelLeft, panelBottom, panelRight, panelTop;
    float buttonBottom, buttonTop;
};
constexpr Bounds ForRows(std::size_t) {
    return {.025f, .19f, .975f, .84f, .04f, .17f};
}
}
