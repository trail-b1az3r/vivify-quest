// Run against CABs unpacked from the original Android and repaired bundles.
// Include the parser implementation to audit every object body, not just shaders.
#include "../../src/VivifySerializedFile.cpp"
#include "VivifyNativeWireframe117.hpp"
#include "VivifyWireframePolicy.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
using namespace SerializedFileParse;
using namespace Vivify::NativeWireframe117;
static auto Read(char const* path){std::ifstream f(path,std::ios::binary);assert(f);return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};}
static auto Ref(ParsedProgramRef const& r){return std::tuple(r.subShader,r.pass,r.stage,r.player,r.list,r.index,r.blobIndex,r.gpuProgramType,r.hardwareTier,r.keywordIndices,r.hasParameterBlob,r.parameterBlobIndex);}
int main(int argc,char** argv){assert(argc==4);bool corners=std::string_view(argv[3])=="sweet-corners";bool focused=corners||std::string_view(argv[3])=="sweet-focused";bool sweet=focused||std::string_view(argv[3])=="sweet";auto a=Read(argv[1]),b=Read(argv[2]);Layout l,m;assert(ParseLayout(a.data(),a.size(),l)&&ParseLayout(b.data(),b.size(),m));assert(l.objects.size()==m.objects.size());
 auto x=InspectSerializedFile(a.data(),a.size(),true),y=InspectSerializedFile(b.data(),b.size(),true);assert(x.parsed&&y.parsed&&x.shaders.size()==y.shaders.size());std::set<int64_t> allowed;size_t programs=0,raw=0;
 for(auto const& s:x.shaders){if(!Vivify::WireframePolicy::Shader(s.name)||(focused&&s.name!="Wireframe (Geometry Shader)"))continue;allowed.insert(s.pathID);auto t=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const& z){return z.pathID==s.pathID;});assert(t!=y.shaders.end()&&s.platforms==t->platforms&&s.keywordNames==t->keywordNames&&s.programRefs.size()==t->programRefs.size());for(size_t i=0;i<s.programRefs.size();++i)assert(Ref(s.programRefs[i])==Ref(t->programRefs[i]));for(auto const& [_,at]:t->programMaskOffsets)assert(b[at]==6);
 auto p=DecodeShaderPrograms(a.data(),a.size(),s),q=DecodeShaderPrograms(b.data(),b.size(),*t);assert(p.ok&&q.ok&&p.programs.size()==q.programs.size());for(size_t i=0;i<p.programs.size();++i){auto const& e=p.programs[i];auto const& n=q.programs[i];assert(e.platform==n.platform&&e.groupIndex==n.groupIndex&&e.blobIndex==n.blobIndex&&e.raw==n.raw&&e.stats==n.stats&&e.programType==n.programType&&e.keywords==n.keywords&&e.localKeywords==n.localKeywords);
 if(e.rawBytes!=n.rawBytes){assert(Spatial(s.name)&&e.raw&&e.platform==9&&Hash(e.rawBytes)==SpatialParams&&n.rawBytes==SpatialStereoParameters());ProgramParameters params;assert(ParseParameterBlob(s.parameterSchema,n.rawBytes.data(),n.rawBytes.size(),params));assert(params.constantBufferBindings.size()==1&&params.constantBufferBindings[0].name=="UnityStereoGlobals"&&params.constantBufferBindings[0].index==0);auto cb=std::find_if(params.constantBuffers.begin(),params.constantBuffers.end(),[](auto const& z){return z.name=="UnityStereoGlobals";});assert(cb!=params.constantBuffers.end()&&cb->size==1088&&cb->matrices.size()==8&&cb->vectors.size()==2);assert(std::any_of(cb->matrices.begin(),cb->matrices.end(),[](auto const& z){return z.name=="unity_StereoMatrixVP"&&z.index==384&&z.arraySize==2;}));++raw;}
 if(e.code==n.code){assert(e.trailing==n.trailing);continue;}assert(!e.raw&&e.platform==9);bool stereo=false,inst=false;for(auto const& r:s.programRefs)if(r.blobIndex==static_cast<uint32_t>(e.blobIndex)&&r.gpuProgramType==e.programType)for(auto k:r.keywordIndices)if(k<s.keywordNames.size()){stereo|=s.keywordNames[k]=="STEREO_MULTIVIEW_ON";inst|=s.keywordNames[k]=="INSTANCING_ON";}
 auto expected=Lower(s.name,std::string(e.code.begin(),e.code.end()),stereo,inst,corners);assert(expected.ok&&expected.source==std::string(n.code.begin(),n.code.end()));assert(expected.source.find("#ifdef GEOMETRY")==std::string::npos);assert(n.trailing==std::vector<uint8_t>({0xf7,0x0f,0,0,0,0,0,0}));++programs;
 }}
 assert(allowed.size()==(focused?1:sweet?3:1)&&programs==(focused?4:sweet?6:1)&&raw==(focused?0:sweet?2:1));if(sweet)allowed.insert(8461210893971098967ll);
 size_t changed=0,unchanged=0;for(size_t i=0;i<l.objects.size();++i){auto const& u=l.objects[i];auto const& v=m.objects[i];assert(u.pathID==v.pathID&&u.typeIndex==v.typeIndex);auto a0=a.begin()+l.dataOffset+u.byteStart,b0=b.begin()+m.dataOffset+v.byteStart;bool same=u.byteSize==v.byteSize&&std::equal(a0,a0+u.byteSize,b0);if(!same){assert(allowed.contains(u.pathID));++changed;}else ++unchanged;}
 assert(changed==allowed.size());if(sweet){auto mesh=std::find_if(y.meshes.begin(),y.meshes.end(),[](auto const& z){return z.pathID==8461210893971098967ll;});assert(mesh!=y.meshes.end()&&mesh->readable&&!mesh->streamSize);}
 std::cout<<argv[3]<<": "<<programs<<" programs, "<<raw<<" parameter records, "<<changed<<" changed and "<<unchanged<<" byte-identical object bodies\n";
}
