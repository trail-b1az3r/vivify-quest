// Compare full compact R102 and R104 native bundles (extracted CABs).
// The only allowed shader delta is the exact floor stereo Fresnel correction.
#include "VivifySerializedFile.hpp"
#include "VivifyNativeFluxRepair.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <algorithm>
using namespace SerializedFileParse;
using namespace Vivify::NativeFluxRepair;
static auto Read(char const* path){std::ifstream f(path,std::ios::binary);assert(f);return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
 assert(argc==3||argc==4);auto a=Read(argv[1]),b=Read(argv[2]);
 auto x=InspectSerializedFile(a.data(),a.size(),true),y=InspectSerializedFile(b.data(),b.size(),true);
 assert(x.parsed&&y.parsed&&x.objectCount==y.objectCount&&x.shaders.size()==y.shaders.size()&&x.meshes.size()==y.meshes.size());
 size_t changed=0,unchanged=0;
 for(auto const& s:x.shaders){
  auto it=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const& n){return n.pathID==s.pathID;});assert(it!=y.shaders.end());
  if(s.name!="Library/ReflectiveFogPortal"){
   assert(s.bodySize==it->bodySize&&std::equal(a.begin()+s.bodyFileOffset,a.begin()+s.bodyFileOffset+s.bodySize,b.begin()+it->bodyFileOffset));++unchanged;continue;
  }
  auto p=DecodeShaderPrograms(a.data(),a.size(),s),q=DecodeShaderPrograms(b.data(),b.size(),*it);assert(p.ok&&q.ok&&p.programs.size()==q.programs.size());
  for(auto const& e:p.programs){auto n=std::find_if(q.programs.begin(),q.programs.end(),[&](auto const& z){return z.platform==e.platform&&z.groupIndex==e.groupIndex&&z.blobIndex==e.blobIndex;});assert(n!=q.programs.end());
   assert(e.raw==n->raw&&e.rawBytes==n->rawBytes&&e.trailing==n->trailing&&e.stats==n->stats&&e.keywords==n->keywords&&e.localKeywords==n->localKeywords&&e.programType==n->programType);
   if(e.code==n->code)continue;
   assert(!e.raw&&e.platform==kShaderPlatformGLES3Plus);std::string code(e.code.begin(),e.code.end());assert(RepairLibraryFloorStereo(code)==2&&code==std::string(n->code.begin(),n->code.end()));++changed;
   if(argc==4){std::ofstream out(argv[3]);out<<code;}
  }
 }
 for(auto const& m:x.meshes){auto it=std::find_if(y.meshes.begin(),y.meshes.end(),[&](auto const& n){return n.pathID==m.pathID;});assert(it!=y.meshes.end()&&m.bodySize==it->bodySize&&std::equal(a.begin()+m.bodyOffset,a.begin()+m.bodyOffset+m.bodySize,b.begin()+it->bodyOffset));}
 assert(changed==1);std::cout<<changed<<" stereo floor program changed; "<<unchanged<<" other shader bodies and "<<x.meshes.size()<<" mesh bodies byte-identical to compact R102F\n";
 assert(FullOutroBundle("a.r104f-floor-12275.vivify")&&FullOutroBundle("a.r98f-outro-4083.vivify")&&!FullOutroBundle("a.r104f-floor-12274.vivify"));
}
