// Build with: g++ -std=c++20 -O0 -Iinclude tools/r124-runtime/audit_donor.cpp -o audit
// Usage: audit original-PC.cab left-donor.cab [native-Android.cab]
#include "../../src/VivifySerializedFile.cpp"
#include "VivifyWireframePolicy.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
using namespace SerializedFileParse;
static auto Read(char const* path){std::ifstream f(path,std::ios::binary);assert(f);return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){assert(argc==3||argc==4);auto a=Read(argv[1]),b=Read(argv[2]);Layout l,m;assert(ParseLayout(a.data(),a.size(),l)&&ParseLayout(b.data(),b.size(),m));assert(l.objects.size()==m.objects.size());
 auto x=InspectSerializedFile(a.data(),a.size()),y=InspectSerializedFile(b.data(),b.size());assert(x.parsed&&y.parsed&&x.shaders.size()==y.shaders.size());std::set<int64_t> allowed;size_t programs=0;
 for(auto const& s:x.shaders){if(!Vivify::WireframePolicy::Shader(s.name))continue;allowed.insert(s.pathID);auto t=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const& z){return z.pathID==s.pathID;});assert(t!=y.shaders.end()&&Vivify::WireframePolicy::DonorShader(t->name));auto alias="assets/__vivify_internal__/render/"+std::to_string(s.pathID);assert(std::search(b.begin(),b.end(),alias.begin(),alias.end())!=b.end());
 auto q=DecodeShaderPrograms(b.data(),b.size(),*t);assert(q.ok);bool geometry=false;for(auto const& p:q.programs)if(!p.raw&&p.programType==2){std::string code(p.code.begin(),p.code.end());if(code.find("#ifdef GEOMETRY")!=std::string::npos&&code.find("EmitVertex()")!=std::string::npos){geometry=true;++programs;}}assert(geometry);std::cout<<t->name<<" alias="<<alias<<"\n";}
 size_t changed=0,unchanged=0,container=0;for(size_t i=0;i<l.objects.size();++i){auto const& u=l.objects[i];auto const& v=m.objects[i];assert(u.pathID==v.pathID&&u.typeIndex==v.typeIndex);auto a0=a.begin()+l.dataOffset+u.byteStart,b0=b.begin()+m.dataOffset+v.byteStart;bool same=u.byteSize==v.byteSize&&std::equal(a0,a0+u.byteSize,b0);if(!same){if(l.types[u.typeIndex].classID==142)++container;else {assert(allowed.contains(u.pathID));++changed;}}else ++unchanged;}
 assert(changed==3&&container==1&&allowed.size()==3);std::cout<<changed<<" shader bodies changed, "<<container<<" alias container changed, "<<unchanged<<" other bodies byte-identical; "<<programs<<" geometry-linked GLES programs\n";
 if(argc==4){auto c=Read(argv[3]);Layout k;assert(ParseLayout(c.data(),c.size(),k));std::map<int,int> counts;for(auto const&o:k.objects)++counts[k.types[o.typeIndex].classID];std::cout<<"Native Android cameras="<<counts[20]<<" reflection probes="<<counts[215]<<"\n";for(auto const& o:k.objects){auto const& t=k.types[o.typeIndex];if(t.classID!=215)continue;Reader rd(c.data()+k.dataOffset+o.byteStart,o.byteSize);for(size_t child=1;child<t.nodes.size()&&t.nodes[child].level!=0;){auto name=NodeName(t,t.nodes[child]);auto at=rd.position();WalkNode(rd,t,child,nullptr,1);if(name=="m_Mode"||name=="m_RefreshMode"||name=="m_Enabled"){uint32_t val=0;std::memcpy(&val,c.data()+k.dataOffset+o.byteStart+at,std::min<size_t>(4,rd.position()-at));std::cout<<name<<"="<<val<<" ";}size_t next=child+1;while(next<t.nodes.size()&&t.nodes[next].level>t.nodes[child].level)++next;child=next;}std::cout<<"\n";}}
}
