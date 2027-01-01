#include "VivifyNativeGrabFix.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::NativeGrabFix;
int main(){
 int cases=0;
 for(auto shader:{"Swifter/GlassTerrain","Swifter/VFX/ShockwaveParticle","Vivify/Grab Pass/CircDist","Vivify/Grab Pass/InvertColors","Vivify/Grab Pass/Distort","Silent/Clear Water","Mochie/Water","SunMirrors/Ocean","BlackHole","Other"}){
  bool expected=std::string_view(shader).starts_with("Vivify/Grab Pass/");
  for(auto grab:{"_GrabTexture1","_GrabTextureWater","_GrabTexture","_MWGrab","__VivifyMono__/_GrabTexture1",""}){assert(Candidate(shader,grab)==(expected&&std::string_view(grab)=="_GrabTexture1"));++cases;}
 }
 for(int x=0;x<64;++x){assert(Own(x&1,x&2,x&4,x&8,x&16,x&32)==(x==7||x==15));++cases;}
 for(bool msaa:{false,true})for(bool offscreen:{false,true}){Flags f{msaa,offscreen};assert(Target(true,f)==f);assert(Target(false,f)==Resolved);cases+=2;}
 auto names=BindingNames({"_GrabTexture1"});assert(names.size()==5&&names.contains("_GrabTexture1")&&names.contains("_GrabTexture1__VivifyEye0")&&names.contains("_GrabTexture1__VivifyEye1")&&names.contains(ResolvedEyeName("_GrabTexture1",0))&&names.contains(ResolvedEyeName("_GrabTexture1",1)));++cases;
 // The source is the exact aligned form seen in the uploaded 2019 donor.
 auto makeString=[](std::string_view value){std::vector<uint8_t> b{uint8_t(value.size()),0,0,0};b.insert(b.end(),value.begin(),value.end());while(b.size()%4)b.push_back(0);return b;};
 for(int eye:{0,1}){
   auto orig=makeString("_GrabTexture1");auto alias=ResolvedEyeName("_GrabTexture1",eye);
   auto expected=makeString(alias);auto tail=makeString("_Other");
   orig.insert(orig.end(),tail.begin(),tail.end());expected.insert(expected.end(),tail.begin(),tail.end());
   assert(RenameEmbeddedBinding(orig,"_GrabTexture1",alias)==1&&orig==expected);++cases;
   assert(RenameEmbeddedBinding(orig,"_GrabTexture1",alias)==0&&orig==expected);++cases;
   auto near=makeString("_GrabTexture10");auto prior=near;
   assert(RenameEmbeddedBinding(near,"_GrabTexture1",alias)==0&&near==prior);++cases;
 }
 for(auto shader:{"Swifter/GlassTerrain","Swifter/VFX/ShockwaveParticle","Mochie/Water"})for(auto grab:{"_GrabTexture1","_MWGrab"}) {
  assert(AuthoredGlass(shader,grab)==(std::string_view(shader)=="Swifter/GlassTerrain"&&std::string_view(grab)=="_GrabTexture1"));++cases;
 }
 for(auto name:{"_GrabTexture1__VivifyGlassTerrain","_GrabTexture1__VivifyGlassTerrain__VivifyEye0","_GrabTexture1__VivifyGlassTerrain__VivifyEye1","_GrabTexture1","_GrabTexture1__VivifyResolvedEye0","_MWGrab"}) {
  assert(AuthoredCaptureName(name)==(std::string_view(name).find("__VivifyGlassTerrain")!=std::string_view::npos));++cases;
 }
 std::cout<<cases<<" native grab compatibility assertions passed\n";
}
