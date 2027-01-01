#include "VivifyFinalEffects.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::FinalEffects;
int main(){
 unsigned tests=0;
 const std::string clear="r0.x = r0.x & 8;\n  gl_FragDepth = intBitsToFloat(((r0.x != 0) ? 1065353216 : 0));";
 for(auto shader:{"AreaLit/LightMeshClear","AreaLit/LightMesh","Silent/Clear Water"}){auto code=clear;auto n=Repair(shader,false,code);assert(n==(std::string_view(shader)=="AreaLit/LightMeshClear"));assert((code!=clear)==(n!=0));assert(!Repair(shader,false,code));++tests;}
 for(auto reg:{"r4.z","r7.w","r12.x","r0.y"})for(auto ind:{"  ","    "})for(bool grab:{false,true})for(bool malformed:{false,true}){
  std::string r=reg,i=ind;
  std::string code="in vec4 vs_TEXCOORD2;\nuniform sampler2D _CameraDepthTexture;\n"+i+r+" = floatBitsToInt((vs_TEXCOORD2.z / _ProjectionParams.y));\n"+i+r+" = floatBitsToInt(((-intBitsToFloat("+r+")) + 1.0));\n"+i+r+" = floatBitsToInt((intBitsToFloat("+r+") * _ProjectionParams.z));\n"+i+r+" = floatBitsToInt(max(intBitsToFloat("+r+"), "+(malformed?"1.0":"0.0")+"));\n";
  auto before=code;assert(!Repair("Mochie/Water",grab,code));assert(code==before);++tests;
 }
 const std::string water = "r5.z = floatBitsToInt((_ProjectionParams.x * 0.5 + 0.5));\n  r8.z = floatBitsToInt(((-intBitsToFloat(r3.w)) * _ProjectionParams.x + intBitsToFloat(r5.z)));\n  r8.w = floatBitsToInt(float(floatBitsToUint(vs_TEXCOORD12.z)));\n  r3.w = floatBitsToInt(textureLod(_CameraDepthTexture, intBitsToFloat(r8.xzw), 0.0).x);\n";
 for(auto shader:{"Mochie/Water","Silent/Clear Water","Swifter/GlassTerrain"})for(bool grab:{false,true})for(bool multi:{false,true}) {
  auto code=water; bool expected=std::string_view(shader)=="Mochie/Water"&&grab&&multi;
  assert(RepairWaterGrabDepthY(shader,grab,multi,code)==unsigned(expected));
  assert((code!=water)==expected);assert(!RepairWaterGrabDepthY(shader,grab,multi,code));++tests;
 }
 auto bad=water;bad.replace(bad.find("r8.xzw"),7,"r8.xwz");assert(!RepairWaterGrabDepthY("Mochie/Water",true,true,bad));++tests;
 std::cout<<tests<<"/"<<tests<<" final-effects policy checks passed\n";
}
