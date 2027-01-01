#include "VivifySerializedFile.hpp"
#include "VivifyAreaLitReconstruction.hpp"
#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
using namespace SerializedFileParse;
using Vivify::AreaLitReconstruction::Repair;
static std::vector<uint8_t> Read(char const* p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char**argv){
 assert(argc==3);auto a=Read(argv[1]),b=Read(argv[2]);auto x=InspectSerializedFile(a.data(),a.size()),y=InspectSerializedFile(b.data(),b.size());
 assert(x.parsed&&y.parsed&&x.shaders.size()==y.shaders.size()&&x.meshes.size()==y.meshes.size());
 unsigned standard=0,projector=0,untouched=0;
 for(auto const& s:x.shaders){
  auto it=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const&t){return t.pathID==s.pathID;});assert(it!=y.shaders.end()&&s.name==it->name);
  if(s.name!="AreaLit/Standard"&&s.name!="AreaLit/Projector"){
   assert(s.bodySize==it->bodySize&&std::equal(a.begin()+s.bodyFileOffset,a.begin()+s.bodyFileOffset+s.bodySize,b.begin()+it->bodyFileOffset));++untouched;continue;
  }
  auto p=DecodeShaderPrograms(a.data(),a.size(),s),q=DecodeShaderPrograms(b.data(),b.size(),*it);assert(p.ok&&q.ok&&p.programs.size()==q.programs.size());
  for(auto const&e:p.programs){auto n=std::find_if(q.programs.begin(),q.programs.end(),[&](auto const&z){return z.platform==e.platform&&z.groupIndex==e.groupIndex&&z.blobIndex==e.blobIndex;});assert(n!=q.programs.end());
   assert(e.raw==n->raw&&e.rawBytes==n->rawBytes&&e.trailing==n->trailing&&e.stats==n->stats&&e.keywords==n->keywords&&e.localKeywords==n->localKeywords&&e.programType==n->programType);
   std::string expected(e.code.begin(),e.code.end());if(!e.raw&&e.platform==kShaderPlatformGLES3Plus&&Repair(s.name,expected)){if(s.name=="AreaLit/Standard")++standard;else ++projector;}
   assert(expected==std::string(n->code.begin(),n->code.end()));
  }
 }
 for(auto const&m:x.meshes){auto it=std::find_if(y.meshes.begin(),y.meshes.end(),[&](auto const&n){return m.pathID==n.pathID;});assert(it!=y.meshes.end()&&m.bodySize==it->bodySize&&std::equal(a.begin()+m.bodyOffset,a.begin()+m.bodyOffset+m.bodySize,b.begin()+it->bodyOffset));}
 assert(standard==120&&projector==8);std::cout<<standard<<" Standard, "<<projector<<" Projector programs repaired; "<<untouched<<" unrelated shader bodies and "<<x.meshes.size()<<" mesh bodies identical\n";
}
