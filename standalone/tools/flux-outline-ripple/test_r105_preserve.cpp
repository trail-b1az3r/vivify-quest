// Real compact R104 -> R105 bundles: only terrain marker and Outline consumer.
#include "VivifySerializedFile.hpp"
#include "VivifyNativeFluxRepair.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <filesystem>
using namespace SerializedFileParse;
using namespace Vivify::NativeFluxRepair;
static auto Read(char const* path){std::ifstream f(path,std::ios::binary);assert(f);return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
 assert(argc==4);auto a=Read(argv[1]),b=Read(argv[2]);
 auto x=InspectSerializedFile(a.data(),a.size(),true),y=InspectSerializedFile(b.data(),b.size(),true);
 assert(x.parsed&&y.parsed&&x.objectCount==y.objectCount&&x.shaders.size()==y.shaders.size()&&x.meshes.size()==y.meshes.size());
 size_t marked=0,masked=0,unchanged=0;
 std::filesystem::create_directories(argv[3]);
 for(auto const& s:x.shaders){
  auto it=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const& n){return n.pathID==s.pathID;});assert(it!=y.shaders.end());
  if(s.name!="Desert/SandFog"&&s.name!="PostProcessing/Outline"){
   assert(s.bodySize==it->bodySize&&std::equal(a.begin()+s.bodyFileOffset,a.begin()+s.bodyFileOffset+s.bodySize,b.begin()+it->bodyFileOffset));++unchanged;continue;
  }
  auto p=DecodeShaderPrograms(a.data(),a.size(),s),q=DecodeShaderPrograms(b.data(),b.size(),*it);assert(p.ok&&q.ok&&p.programs.size()==q.programs.size());
  for(auto const& e:p.programs){auto n=std::find_if(q.programs.begin(),q.programs.end(),[&](auto const& z){return z.platform==e.platform&&z.groupIndex==e.groupIndex&&z.blobIndex==e.blobIndex;});assert(n!=q.programs.end());
   assert(e.raw==n->raw&&e.rawBytes==n->rawBytes&&e.trailing==n->trailing&&e.stats==n->stats&&e.keywords==n->keywords&&e.localKeywords==n->localKeywords&&e.programType==n->programType);
   if(e.code==n->code)continue;
   assert(!e.raw&&e.platform==kShaderPlatformGLES3Plus);std::string code(e.code.begin(),e.code.end());
   if(s.name=="Desert/SandFog"){assert(MarkLibraryGround(code)==1);++marked;}else{assert(MaskLibraryGroundOutline(code)==1);++masked;}
   assert(code==std::string(n->code.begin(),n->code.end()));
   std::string name=s.name=="Desert/SandFog"?"terrain-"+std::to_string(e.blobIndex):"outline";
   std::ofstream(std::filesystem::path(argv[3])/(name+".glsl"))<<code;
   std::ofstream(std::filesystem::path(argv[3])/(name+"-old.glsl"))<<std::string(e.code.begin(),e.code.end());
  }
 }
 for(auto const& m:x.meshes){auto it=std::find_if(y.meshes.begin(),y.meshes.end(),[&](auto const& n){return n.pathID==m.pathID;});assert(it!=y.meshes.end()&&m.bodySize==it->bodySize&&std::equal(a.begin()+m.bodyOffset,a.begin()+m.bodyOffset+m.bodySize,b.begin()+it->bodyOffset));}
 assert(marked==2&&masked==1);assert(FullOutroBundle("a.r105f-mask-28659.vivify"));
 std::cout<<marked<<" terrain programs + "<<masked<<" outline program changed; "<<unchanged<<" other shader bodies and "<<x.meshes.size()<<" mesh bodies byte-identical to compact R104F\n";
}
