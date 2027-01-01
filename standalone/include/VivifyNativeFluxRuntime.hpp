#pragma once
#include <string_view>
namespace Vivify::NativeFluxRuntime {
// Request one read-only render-thread capability probe. Unknown is not support.
void TickGeometryProbe();
bool GeometrySupported();
bool NativeTriangleSupported();
int GeometryProbeStatus();
}
