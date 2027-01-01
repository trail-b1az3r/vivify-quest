// Caller supplies two decoded CAB files: identical conversion profile before/after.
#include "VivifySerializedFile.hpp"
#include "VivifyAreaLitNativePrecision.hpp"
#include <fstream>
#include <iostream>
#include <cassert>
#include <map>
#include <algorithm>
using namespace SerializedFileParse;
static auto Read(char const* path){std::ifstream f(path,std::ios::binary);return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char**argv){assert(argc==3);auto a=Read(argv[1]),b=Read(argv[2]);auto x=InspectSerializedFile(a.data(),a.size()),y=InspectSerializedFile(b.data(),b.size());assert(x.shaders.size()==y.shaders.size());unsigned changed=0,decl=0,unchanged=0;
 for(auto const& s:x.shaders){auto i=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const& t){return s.pathID==t.pathID;});assert(i!=y.shaders.end()&&s.name==i->name);auto p=DecodeShaderPrograms(a.data(),a.size(),s),q=DecodeShaderPrograms(b.data(),b.size(),*i);assert(p.ok&&q.ok&&p.programs.size()==q.programs.size());unsigned local=0;
 for(size_t n=0;n<p.programs.size();++n){auto& old=p.programs[n];auto& now=q.programs[n];assert(old.raw==now.raw&&old.blobIndex==now.blobIndex&&old.programType==now.programType&&old.trailing==now.trailing&&old.rawBytes==now.rawBytes);if(old.code==now.code)continue;std::string c(old.code.begin(),old.code.end());auto count=Vivify::AreaLitNativePrecision::Apply(s.name,c);assert(count&&std::vector<uint8_t>(c.begin(),c.end())==now.code);++local;decl+=count;}
 if(local){changed+=local;std::cout<<s.name<<": "<<local<<" changed program entries\n";}else {++unchanged;assert(s.bodySize==i->bodySize&&std::equal(a.begin()+s.bodyFileOffset,a.begin()+s.bodyFileOffset+s.bodySize,b.begin()+i->bodyFileOffset));}}
 std::cout<<changed<<" changed entries, "<<decl<<" sampler declarations, "<<unchanged<<" unrelated shader bodies identical\n";
}
