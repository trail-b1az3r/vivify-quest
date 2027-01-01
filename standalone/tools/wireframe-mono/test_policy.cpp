#include "VivifyWireframePolicy.hpp"
using namespace Vivify::WireframePolicy;
static_assert(Shader("Wireframe (Geometry Shader)") && Shader("VR/SpatialMapping/Wireframe") && Shader("Custom/SpatialMapping/Wireframe"));
static_assert(!Shader("Mawntee/Beat Saber Wireframe 3D-Noise"));
static_assert(MonoSceneDonor(true,true,true,0,false,false,"VR/SpatialMapping/Wireframe"));
static_assert(MonoSceneDonor(true,true,true,1,false,false,"VR/SpatialMapping/Wireframe"));
static_assert(!MonoSceneDonor(false,true,true,0,false,false,"VR/SpatialMapping/Wireframe"));
static_assert(!MonoSceneDonor(true,false,true,0,false,false,"VR/SpatialMapping/Wireframe"));
static_assert(!MonoSceneDonor(true,true,false,0,false,false,"VR/SpatialMapping/Wireframe"));
static_assert(!MonoSceneDonor(true,true,true,-1,false,false,"VR/SpatialMapping/Wireframe"));
static_assert(!MonoSceneDonor(true,true,true,0,true,false,"VR/SpatialMapping/Wireframe"));
static_assert(!MonoSceneDonor(true,true,true,0,false,true,"VR/SpatialMapping/Wireframe"));
int main() {}
