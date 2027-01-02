#pragma once

// Geometry-stage routing diagnostics (Geometry CPU Patch V4).
//
// Every shader variant with a geometry stage takes exactly one route through
// the converter. The converter appends a route tag -- one GLSL comment line
// -- to every program it links for such a variant, so the converted bundle
// itself records why it draws the way it does, cached conversions included:
//
//   // vivify:geometry-route route=cpu-v4 patch=v4 variant=s0.p1.k2,5 reason=in=triangles out=triangle_strip max=4
//
// The bundle scan collects the tags; the runtime resolves the converter's
// "kept" route into native or Separate-Eye for the level, and logs one table
// per level. tools/geometry-compare reads the same tags to compare V3 and V4.
//
// Nothing here touches Unity.

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Vivify::GeometryRouting {

enum class Route {
  Native,         // the translated geometry stage, linked into the two-eye program as is
  CpuV3,          // V3: triangle-in, exactly-three-vertex stage in the vertex stage
  CpuV4,          // V4: generalized CPU lowering on a per-primitive mesh
  Kept,           // V4: outside the CPU subset, translated stage kept for native / Separate-Eye
  SingleView,     // linked single-view: the stage only draws in orthographic cameras
  PerspectiveEmpty,  // donor: provably draws nothing in a perspective camera
  Flat,           // the stage dropped: the plain mesh with the pass's own shading
  FlatGated,      // flat, keeping the stage's uniform-only opening return
  Refused,        // left on DirectX: stand-in or refusal
};

// Resolved at run time from the converter's route for one level.
enum class RuntimeRoute { Native, NativeLeftEyeOnly, Cpu, SeparateEye, Flat, Other };

std::string_view Name(Route route);
std::optional<Route> ParseRoute(std::string_view name);
std::string_view Name(RuntimeRoute route);

inline constexpr std::string_view kTagPrefix = "// vivify:geometry-route ";

struct Decision {
  Route route = Route::Refused;
  int patchVersion = 3;   // the CPU Geometry Shader Patch version the variant was converted with
  std::string variant;    // "s<subShader>.p<pass>.k<keyword indices>"
  std::string reason;     // why this route: the lowering layout, or why an earlier route was refused
};

// One line, ending in '\n'. Newlines and control characters in the reason
// are replaced, so the tag stays a single comment line.
std::string Tag(Decision const& decision);
// Every tag in a GLSL source, in order.
std::vector<Decision> ParseTags(std::string_view source);

// The route a level's converted variant takes on the headset.
//   separateEye: the Separate-Eye Renderer is on for the level.
//   nativeMultiviewGeometry: the driver runs a geometry stage under
//     multiview (EXT_multiview_tessellation_geometry_shader); the Quest's
//     does not, so a kept stage outside Separate-Eye draws the left eye only.
RuntimeRoute Resolve(Route route, bool separateEye, bool nativeMultiviewGeometry);

// shader name -> its decisions, for a per-level report.
using Table = std::map<std::string, std::vector<Decision>>;
// A readable multi-line report: one line per shader and route, with variant
// counts and up to three distinct reasons.
std::string Describe(Table const& table, bool separateEye, bool nativeMultiviewGeometry);

// Default migration for the CPU Geometry Shader Patch version.
//
// The config stores the version and who chose it. A version the user picked
// stays. One that came from the build's default follows the build's default,
// so flipping the default moves everyone who never chose. One the geometry
// watchdog set (it tripped under V4) stays at 3 until the user picks again.
// Unknown values fall back to the default.
inline constexpr std::string_view kVersionSourceDefault = "default";
inline constexpr std::string_view kVersionSourceUser = "user";
inline constexpr std::string_view kVersionSourceWatchdog = "watchdog";

// The geometry patch versions. 3 and 4 are the CPU patches, chosen in the
// settings. V2.5 is what Vivify did by default up to 0.16.9: no CPU patch, the
// map's geometry shaders run on the GPU, with a copy of their output drawn for
// the right eye. No setting offers it and a config cannot ask for it; a build
// uses it only as its default (-DVIVIFY_GEOMETRY_V25_DEFAULT).
inline constexpr int kPatchV25 = 2;
inline constexpr int kPatchV3 = 3;
inline constexpr int kPatchV4 = 4;
constexpr std::string_view VersionName(int version) {
  return version == kPatchV25 ? "V2.5" : version >= kPatchV4 ? "V4" : "V3";
}

// What a version does with geometry stages, given the two settings that V2.5
// does not listen to.
struct StagePolicy {
  bool dropStages;    // ShaderConversionOptions::dropGeometryStages
  bool rightEyeCopy;  // ShaderConversionOptions::geometryRightEyeCopy
};
constexpr StagePolicy PolicyFor(int version, bool cpuPatch, bool rightEyeCopy) {
  if (version == kPatchV25) return {false, true};
  return {cpuPatch, rightEyeCopy};
}

struct PatchVersion {
  int version = 3;
  std::string source{kVersionSourceDefault};
  bool rewrite = false;  // the stored values differ and should be saved
};
// storedVersion / storedSource: what the config holds (nullopt: absent).
// buildDefault: one of the versions above; anything else counts as V3.
PatchVersion ResolvePatchVersion(std::optional<int> storedVersion, std::optional<std::string> storedSource,
                                 int buildDefault);

}  // namespace Vivify::GeometryRouting
