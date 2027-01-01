#include "VivifyAreaLitNativePrecision.hpp"
#include <cassert>
#include <iostream>
using Vivify::AreaLitNativePrecision::Apply;
int main(){
 std::string source="uniform highp sampler2D _MainTex;\nuniform highp sampler2D _LightMesh;\nuniform highp sampler2DArray _LightTex3;\nuniform highp sampler2DArray _ShadowMapTexture;\nuniform highp samplerCube unity_SpecCube1;\nuniform highp samplerCube unity_SpecCube0;\nuniform highp sampler2D _LightTex0_other;";
 auto copy=source;assert(Apply("Custom/AreaLit",copy)==0&&copy==source);
 assert(Apply("AreaLit/Standard",copy)==3);assert(copy.find("uniform mediump sampler2D _MainTex;")!=std::string::npos);assert(copy.find("uniform highp sampler2D _LightMesh;")!=std::string::npos);assert(copy.find("uniform highp sampler2DArray _ShadowMapTexture;")!=std::string::npos);assert(copy.find("uniform highp samplerCube unity_SpecCube1;")!=std::string::npos);assert(Apply("AreaLit/Standard",copy)==0);
 copy=source;assert(Apply("AreaLit/Projector",copy)==2);assert(copy.find("uniform highp samplerCube unity_SpecCube0;")!=std::string::npos);
 copy=source;assert(Apply("AreaLit/LightMeshClear",copy)==0&&copy==source);
 std::cout<<"native sampler contract, exact-name gates, idempotency, precision exclusions passed\n";
}
