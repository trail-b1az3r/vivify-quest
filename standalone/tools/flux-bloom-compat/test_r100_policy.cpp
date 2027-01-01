#include "VivifyFluxR100Policy.hpp"
#include <cassert>
int main(){using namespace Vivify::FluxR100Policy;
assert(Enabled("")&&!Enabled("r98")&&!Enabled("r99")&&!Enabled("off")&&!Enabled("nonotes"));
assert(Note("assets/morenotefucky/geodissolvenote.prefab")&&Note("assets/morenotefucky/geodissolvenotenoarrow.prefab"));
assert(!Note("assets/note/note_arrow_left.prefab")&&!Note("assets/morenotefucky/geodissolvenotedebris.prefab"));
assert(Debris("assets/morenotefucky/geodissolvenotedebris.prefab")&&!Debris("assets/morenotefucky/geodissolvenote.prefab"));
assert(CompactShader("Vilar/GeometryDissolve")&&CompactShader("Vilar/GeometryDissolveOutline")&&!CompactShader("PostProcessing/Outline"));
assert(Slots(true)==3&&Slots(false)==12);
assert(SuppressNoteEffects("")&&SuppressNoteEffects("quietnotes")&&Enabled("quietnotes"));
assert(SuppressNoteEffects("nooutline")&&!SuppressNoteEffects("r98"));
assert(CompactBundle("/cache/triangle-r100f-r102f-123.r94f.vivify"));
assert(!CompactBundle("/cache/triangle-r100f-123.r94f.vivify")&&!CompactBundle("/cache/triangle-r99f-123.r94f.vivify"));
assert(StockFallback("",false)&&!StockFallback("",true)&&StockFallback("stocknotes",true));
assert(!StockFallback("r99",false)&&!StockFallback("r98",false));
}
