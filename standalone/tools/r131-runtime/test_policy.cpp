#include "VivifyGeometryDonorPolicyR131.hpp"
#include "VivifyGrabLifecycle.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::GeometryDonorR131;
int main(){
 std::vector<std::string> native{"unknown/Geometry","ordinary","Wireframe (Geometry Shader)","empty","AreaLit/LightMesh","Vilar/GeometryDissolve","Vilar/GeometryDissolveOutline","duplicate","duplicate","notPresentInPC"};
 std::set<std::string> stage{"unknown/Geometry","AreaLit/LightMesh","Vilar/GeometryDissolve","Vilar/GeometryDissolveOutline","duplicate","notPresentInPC"};
 auto candidate=NativeCandidates(native,stage,{"empty"},true);
 assert(candidate==std::set<std::string>({"unknown/Geometry","Wireframe (Geometry Shader)","empty","notPresentInPC"}));
 auto selected=Match(candidate,{"unknown/Geometry","ordinary","Wireframe (Geometry Shader)","empty"},{"unknown/Geometry","ordinary","Wireframe (Geometry Shader)"});
 assert(selected==std::set<std::string>({"unknown/Geometry","Wireframe (Geometry Shader)"}));
 Intersect(selected,{"unknown/Geometry"});assert(selected==std::set<std::string>({"unknown/Geometry"}));
 Intersect(selected,{"Wireframe (Geometry Shader)"});assert(selected.empty());
 assert(NativeCandidates(native,stage,{"empty"},false).contains("Vilar/GeometryDissolve"));
 assert(Match(candidate,{"unknown/Geometry","unknown/Geometry"},{"unknown/Geometry"}).empty());
 assert(!Vivify::WireframePolicy::Shader("Vilar/GeometryDissolve"));
 assert(!Vivify::GrabLifecycle::ReferenceProjection(false)&&Vivify::GrabLifecycle::ReferenceProjection(true));
 std::cout<<"R131 geometry selection, exact matching, partial donor intersection, native-note protection passed\n";
}
