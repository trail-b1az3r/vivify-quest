#include "VivifyCompatibilityR132.hpp"
#include <cassert>
#include <cmath>
#include <random>
#include <iostream>
using namespace Vivify::CompatibilityR132;
int main(){
 int cases=0;
 for(auto n:{"Swifter/GlassTerrain","Swifter/Aether/GlassTerrain","Swifter/NotGlass","Custom/GlassTerrain"})for(auto grab:{"_GrabTexture1","_GrabTexture",""}){assert(GlassCapture(n,grab)==(GlassShader(n)&&std::string_view(grab)=="_GrabTexture1"));++cases;}
 for(int i=0;i<8;i++){assert(AuthoredOnly(i&1,i&2,i&4)==(i==1));assert(AutomaticSceneEyes(i&1,i&2,i&4)==((i&1)&&((i&2)||(i&4))));cases+=2;}
 assert(OrderedGeometry("Swifter/Aether/TriangleExplosion"));assert(!OrderedGeometry("Vilar/GeometryDissolve"));cases+=2;
 for(int q:{1000,2000,2001,2002,3000})for(bool pc:{false,true}){assert(RenderQueue("nasafrasa/Stars","Stars",q,pc)==(q==2000?3000:q));assert(RenderQueue("Custom/Unlit","PalmTreeReflection",q,pc)==(pc&&q==2001?2002:q));assert(RenderQueue("Custom/Unlit","Road",q,pc)==q);assert(RenderQueue("Other","PalmTreeReflection",q,pc)==q);cases+=4;}
 assert(AreaLighting({"AreaLit/LightMeshClear","AreaLit/LightMesh","AreaLit/Standard"}));assert(AreaLighting({"AreaLit/LightMeshClear","AreaLit/LightMesh","AreaLit/Projector"}));assert(!AreaLighting({"AreaLit/LightMeshClear","AreaLit/Standard"}));assert(!AreaLighting({"AreaLit/LightMesh"}));cases+=4;
 std::mt19937 rng(132);std::uniform_real_distribution<float>d(0,8);
 for(int i=0;i<10000;i++){float old=8,newSq=64;for(int j=0;j<9;j++){auto sq=d(rng);old=std::min(old,std::sqrt(sq));newSq=std::min(newSq,sq);}assert(old==std::sqrt(newSq));++cases;}
 std::cout<<cases<<" capability, queue and distance checks passed\n";
}
