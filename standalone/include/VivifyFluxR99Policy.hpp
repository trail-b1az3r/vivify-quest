#pragma once
#include <cmath>
#include <string_view>
namespace Vivify::FluxR99Policy {
inline bool Enabled(std::string_view mode) { return mode!="r98" && mode!="off"; }
inline bool Library(float time) { return std::isfinite(time) && time>=115.2f && time<490.f*60.f/225.f; }
inline bool StripRouting(std::string_view mode) { return Enabled(mode)&&mode!="nostripe"; }
inline bool SkipDepthNormals(std::string_view mode) { return Enabled(mode)&&mode!="nodepth"; }
inline bool NoteShader(std::string_view mode) { return Enabled(mode)&&mode!="nonotes"; }
// R104F: separate comfort/diagnostic modes from the quiet-note policy.
inline bool SkipLibraryOutline(std::string_view mode) { return mode=="nooutline" || mode=="comfort"; }
inline bool SkipLibraryChroma(std::string_view mode) { return mode=="nochroma" || mode=="comfort"; }
// Ground is visible and writes its authored depth; only the outline ignores it.
inline bool GroundMask(std::string_view mode) { return Enabled(mode) && mode!="nomask" && mode!="grounddepth" && mode!="noground" && !SkipLibraryOutline(mode); }
inline bool OutlineWindow(float time) { return Library(time) && time<464.f*60.f/225.f; }
inline bool LibraryTerrain(std::string_view prefab,std::string_view object,std::string_view material,std::string_view shader) {
 return prefab=="assets/libary/libraryscene2.prefab" && object=="desertHighRes" && material=="SandFog" && shader=="Desert/SandFog";
}
struct XRStamp {
 int width=0,height=0,stereo=0;
 float viewport=0.f;
 bool valid() const { return width>0&&height>0&&std::isfinite(viewport)&&viewport>0.f; }
 bool operator==(XRStamp const&) const = default;
};
}
