// Actual native shader roundtrip, using unpacked SerializedFiles. Optional
// output dir receives all lowered GLES programs for Mesa compile/link tests.
#include "VivifyNativeGeometryLowering.hpp"
#include "VivifySerializedFile.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <tuple>
using namespace SerializedFileParse;
static auto Read(char const* path){std::ifstream f(path,std::ios::binary);assert(f);return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};}
static auto Ref(ParsedProgramRef const& r){return std::tuple(r.subShader,r.pass,r.stage,r.player,r.list,r.index,r.blobIndex,r.gpuProgramType,r.hardwareTier,r.keywordIndices,r.hasParameterBlob,r.parameterBlobIndex);}
int main(int argc,char**argv){assert(argc>=3&&argc<=5);bool r100=argc==5&&std::string_view(argv[4])=="r100";bool r99=r100||(argc==5&&std::string_view(argv[4])=="r99");bool fast=r99||(argc==5&&std::string_view(argv[4])=="fast");auto a=Read(argv[1]),b=Read(argv[2]);auto x=InspectSerializedFile(a.data(),a.size(),true),y=InspectSerializedFile(b.data(),b.size(),true);assert(x.parsed&&y.parsed&&x.objectCount==y.objectCount&&x.shaders.size()==y.shaders.size());size_t changed=0,unchanged=0,shaders=0,meshes=0,skip=0,debris=0,early=0,noise=0,finite=0,compact=0,staticBody=0,staticGlow=0;
 for(auto const& s:x.shaders){auto t=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const& z){return z.pathID==s.pathID;});assert(t!=y.shaders.end()&&s.platforms==t->platforms&&s.keywordNames==t->keywordNames&&s.programRefs.size()==t->programRefs.size());for(size_t i=0;i<s.programRefs.size();++i)assert(Ref(s.programRefs[i])==Ref(t->programRefs[i]));auto p=DecodeShaderPrograms(a.data(),a.size(),s),q=DecodeShaderPrograms(b.data(),b.size(),*t);assert(p.ok&&q.ok&&p.programs.size()==q.programs.size());bool edited=false;
  for(auto const& e:p.programs){auto it=std::find_if(q.programs.begin(),q.programs.end(),[&](auto const& n){return std::tie(e.platform,e.groupIndex,e.blobIndex)==std::tie(n.platform,n.groupIndex,n.blobIndex);});assert(it!=q.programs.end());auto const& n=*it;assert(e.raw==n.raw&&e.rawBytes==n.rawBytes&&e.stats==n.stats&&e.programType==n.programType&&e.keywords==n.keywords&&e.localKeywords==n.localKeywords);if(e.code==n.code){assert(e.trailing==n.trailing);++unchanged;continue;}
   assert(!e.raw&&e.platform==kShaderPlatformGLES3Plus);bool stereo=false;for(auto const& r:s.programRefs)if(r.blobIndex==static_cast<uint32_t>(e.blobIndex)&&r.gpuProgramType==e.programType)for(auto k:r.keywordIndices)if(k<s.keywordNames.size()&&s.keywordNames[k]=="STEREO_MULTIVIEW_ON")stereo=true;
   auto source=Vivify::NativeGeometry::Lower(std::string(e.code.begin(),e.code.end()),stereo,fast,r99,r100);assert(source.ok&&source.source==std::string(n.code.begin(),n.code.end()));assert(n.trailing==std::vector<uint8_t>({0xf7,0x0f,0,0,0,0,0,0}));assert(source.source.find("#ifdef GEOMETRY")==std::string::npos);if(source.source.find("vivify:r98f-uncut-slot-skip")!=std::string::npos)++skip;if(source.source.find("vivify:r98f-debris-density")!=std::string::npos)++debris;if(source.source.find("vivify:r99f-early-uncut")!=std::string::npos)++early;if(source.source.find("vivify:r99f-note-two-octave")!=std::string::npos)++noise;if(source.source.find("1e-12))")!=std::string::npos)++finite;if(source.source.find("vivify:r100f-compact-3slots")!=std::string::npos)++compact;if(source.source.find("vivify:r100f-static-body")!=std::string::npos)++staticBody;if(source.source.find("vivify:r100f-static-note-glow")!=std::string::npos)++staticGlow;if(argc>=4){std::filesystem::create_directories(argv[3]);std::ofstream(std::filesystem::path(argv[3])/(std::to_string(changed)+".glsl"))<<source.source;}
   ++changed;edited=true;
  }
  if(edited){++shaders;for(auto const& [_,at]:t->programMaskOffsets)assert(b[at]==6);}else assert(s.bodySize==t->bodySize&&std::equal(a.begin()+s.bodyFileOffset,a.begin()+s.bodyFileOffset+s.bodySize,b.begin()+t->bodyFileOffset));
 }
 for(auto const& m:x.meshes){auto it=std::find_if(y.meshes.begin(),y.meshes.end(),[&](auto const& z){return z.pathID==m.pathID;});assert(it!=y.meshes.end());if(m.readable!=it->readable||m.streamSize!=it->streamSize){assert(it->readable&&!it->streamSize);++meshes;}else assert(m.bodySize==it->bodySize&&std::equal(a.begin()+m.bodyOffset,a.begin()+m.bodyOffset+m.bodySize,b.begin()+it->bodyOffset));}
 if(r100){assert(compact==28&&staticBody==28&&staticGlow==4&&early==0&&noise==0);std::cout<<"R100 compact="<<compact<<" static body="<<staticBody<<" static glow="<<staticGlow<<"\n";}
 if(r99&&!r100){std::cout<<"R99 early="<<early<<" note noise="<<noise<<" finite direction="<<finite<<"\n";assert(early==28&&noise==4&&finite==28);}
 if(fast&&!r100){assert(skip==28&&debris==28);std::cout<<"R98F: 28 uncut and debris branches verified\n";}
 assert(shaders==2&&changed==28&&meshes==3);std::cout<<shaders<<" shaders; "<<changed<<" lowered and "<<unchanged<<" unchanged program/opaque entries; "<<meshes<<" meshes; references, parameter blobs and unrelated bodies preserved\n";
}
