// Inspect a decompressed serialized CAB, not a Unity runtime draw count.
#include "../../src/VivifySerializedFile.cpp"
#include <iostream>
#include <fstream>
using namespace SerializedFileParse;
int main(int argc,char**argv){if(argc!=2)return 2;std::ifstream in(argv[1],std::ios::binary);std::vector<uint8_t> data{std::istreambuf_iterator<char>(in),{}};Layout l;if(!ParseLayout(data.data(),data.size(),l))return 1;auto file=InspectSerializedFile(data.data(),data.size(),true);std::map<int64_t,std::string> names;std::map<int64_t,bool> flags;std::map<int64_t,std::string> shaders;
for(auto const& s:file.shaders)shaders[s.pathID]=s.name;
for(auto const& obj:l.objects){auto const& t=l.types[obj.typeIndex];if(t.classID!=1&&t.classID!=21&&t.classID!=43)continue;auto start=l.dataOffset+obj.byteStart;Reader r(data.data()+start,obj.byteSize);for(auto c:ChildIndices(t.nodes,0)){auto n=NodeName(t,t.nodes[c]);auto a=r.position();WalkNode(r,t,c,nullptr,1);auto b=r.position();if(!r.ok())break;if(n=="m_Name"&&b-a>=4){uint32_t len;std::memcpy(&len,data.data()+start+a,4);if(len<=b-a-4)names[obj.pathID]=std::string((char*)data.data()+start+a+4,len);}if(n=="m_EnableInstancingVariants"&&b>a)flags[obj.pathID]=data[start+a]!=0;}}
std::map<std::tuple<int64_t,int64_t>,std::vector<int64_t>> groups;
for(auto const& [go,link]:file.renderLinks)for(auto m:link.materials)groups[{link.mesh,m}].push_back(go);
for(auto const& [pair,gos]:groups){auto [mesh,m]=pair;auto sh=shaders[file.materialShaders[m]];if(sh.empty())continue;std::cout<<gos.size()<<"\t"<<sh<<"\t"<<names[m]<<"\tinst="<<flags[m]<<"\tmesh="<<names[mesh]<<"("<<mesh<<")\t";for(size_t i=0;i<gos.size()&&i<6;i++)std::cout<<names[gos[i]]<<";";std::cout<<"\n";}
}
