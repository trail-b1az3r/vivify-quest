#include "VivifyFluxR99Policy.hpp"
#include <cassert>
#include <limits>
int main(){using namespace Vivify::FluxR99Policy;
assert(!Library(115.19f)&&Library(115.2f)&&Library(130.f)&&!Library(490.f*60.f/225.f));
assert(!Library(std::numeric_limits<float>::quiet_NaN()));
assert(Enabled("")&&!Enabled("r98")&&!Enabled("off"));
assert(!StripRouting("nostripe")&&SkipDepthNormals("nostripe")&&NoteShader("nostripe"));
assert(!SkipDepthNormals("nodepth")&&StripRouting("nodepth"));
assert(!NoteShader("nonotes")&&StripRouting("nonotes"));
assert(SkipLibraryOutline("comfort")&&SkipLibraryChroma("comfort"));
assert(SkipLibraryOutline("nooutline")&&!SkipLibraryChroma("nooutline"));
assert(!SkipLibraryOutline("nochroma")&&SkipLibraryChroma("nochroma"));
assert(!SkipLibraryOutline("")&&!SkipLibraryChroma(""));
assert(GroundMask("")&&!GroundMask("grounddepth")&&!GroundMask("noground")&&!GroundMask("nooutline")&&!GroundMask("comfort")&&!GroundMask("nomask"));
assert(!OutlineWindow(115.19f)&&OutlineWindow(115.2f)&&OutlineWindow(123.7f)&&!OutlineWindow(464.f*60.f/225.f));
assert(LibraryTerrain("assets/libary/libraryscene2.prefab","desertHighRes","SandFog","Desert/SandFog"));
assert(!LibraryTerrain("assets/libary/libraryscene2.prefab","Floor","SandFog","Desert/SandFog"));
XRStamp a{1344,1408,3,0.8f},b{1344,1408,3,1.f},c{1500,1600,3,0.8f};
assert(a.valid()&&b.valid()&&!(a==b)&&!(a==c)&&a==a&&!XRStamp{}.valid());
}
