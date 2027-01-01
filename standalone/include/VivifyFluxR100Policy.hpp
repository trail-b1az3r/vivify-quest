#pragma once
#include <string_view>
namespace Vivify::FluxR100Policy {
inline bool Enabled(std::string_view mode) { return mode!="r98" && mode!="off" && mode!="r99" && mode!="nonotes"; }
// R102F: the quiet path is the default, independent of resolution and of
// whether the full scenery repair succeeded. Explicit legacy modes remain A/B options.
inline bool SuppressNoteEffects(std::string_view mode) { return Enabled(mode); }
inline bool CompactBundle(std::string_view path) { return path.find("triangle-r100f-r102f-")!=std::string_view::npos && path.ends_with(".r94f.vivify"); }
inline bool FullBundle(std::string_view path) { return path.find("triangle-r133-full-")!=std::string_view::npos && path.ends_with(".r94f.vivify"); }
inline bool PreparedBundle(std::string_view path) { return CompactBundle(path)||FullBundle(path); }
inline bool StockFallback(std::string_view mode, bool compactReady) { return Enabled(mode) && (mode=="stocknotes" || !compactReady); }
inline bool Note(std::string_view asset) { return asset=="assets/morenotefucky/geodissolvenote.prefab" || asset=="assets/morenotefucky/geodissolvenotenoarrow.prefab"; }
inline bool Debris(std::string_view asset) { return asset=="assets/morenotefucky/geodissolvenotedebris.prefab"; }
inline bool CompactShader(std::string_view name) { return name=="Vilar/GeometryDissolve" || name=="Vilar/GeometryDissolveOutline"; }
inline constexpr unsigned Slots(bool compact) { return compact?3u:12u; }
}
