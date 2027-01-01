// Run on the original and repaired SerializedFile CABs (not UnityFS containers).
#include "VivifySerializedFile.hpp"
#include "VivifyNativeFluxRepair.hpp"
#include <cassert>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <tuple>
using namespace SerializedFileParse;
using namespace Vivify::NativeFluxRepair;
static std::vector<uint8_t> Read(const char* path) {
  std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};
}
static auto RefKey(ParsedProgramRef const& r) {
  return std::tuple(r.subShader,r.pass,r.stage,r.player,r.list,r.index,r.blobIndex,r.gpuProgramType,r.hardwareTier,r.keywordIndices,r.hasParameterBlob,r.parameterBlobIndex);
}
int main(int argc,char** argv) {
  assert(argc==4);auto a=Read(argv[1]),b=Read(argv[2]);unsigned flags=std::stoul(argv[3]);
  auto x=InspectSerializedFile(a.data(),a.size()),y=InspectSerializedFile(b.data(),b.size());
  assert(x.parsed&&y.parsed&&x.objectCount==y.objectCount&&x.shaders.size()==y.shaders.size());
  size_t changed=0,unchanged=0,shadows=0,ripples=0,geometries=0,changedShaders=0,rippleViews=0,rippleExact=0,outlines=0,rippleStable=0,blackHole=0,outlineGuard=0,outlineFast=0,portal=0,outroFog=0,planar=0,floor=0,groundMark=0,groundMask=0;
  for(auto const& s:x.shaders) {
    auto t=std::find_if(y.shaders.begin(),y.shaders.end(),[&](auto const& z){return z.pathID==s.pathID;});
    assert(t!=y.shaders.end()&&s.name==t->name&&s.platforms==t->platforms&&s.keywordNames==t->keywordNames);
    assert(s.programRefs.size()==t->programRefs.size());
    for(size_t j=0;j<s.programRefs.size();++j)assert(RefKey(s.programRefs[j])==RefKey(t->programRefs[j]));
    auto p=DecodeShaderPrograms(a.data(),a.size(),s),q=DecodeShaderPrograms(b.data(),b.size(),*t);assert(p.ok&&q.ok&&p.programs.size()==q.programs.size());
    std::map<std::tuple<int,int,int>,ShaderSubProgram const*> lookup;
    for(auto const& e:q.programs)lookup.emplace(std::tuple(e.platform,e.groupIndex,e.blobIndex),&e);
    bool shaderChanged=false;
    for(auto const& e:p.programs) {
      auto it=lookup.find(std::tuple(e.platform,e.groupIndex,e.blobIndex));assert(it!=lookup.end());auto const& n=*it->second;
      assert(e.programType==n.programType&&e.raw==n.raw&&e.rawBytes==n.rawBytes&&e.stats==n.stats&&e.keywords==n.keywords&&e.localKeywords==n.localKeywords&&e.trailing==n.trailing);
      if(e.code==n.code){++unchanged;continue;}
      assert(!e.raw&&e.platform==kShaderPlatformGLES3Plus);++changed;shaderChanged=true;
      std::string expected(e.code.begin(),e.code.end());size_t count=0;
      if((flags&Shadow)&&ShadowShader(s.name)){count=RepairShadow(expected);shadows+=count;if((flags&OutroFast)&&s.name=="PostProcessing/VolumetricFog"){auto f=RepairOutroFog(expected);outroFog+=f;count+=f;}}
      else if((flags&Ripple)&&s.name=="Podium/ReflectiveWet"){count=RepairRipple(expected);ripples+=count;if(count&&(flags&RippleExact)){auto e=RepairRippleExact(expected);assert(e);rippleExact+=e;count+=e;}if(count&&(flags&RippleStable)){auto v=RepairRippleStable(expected);assert(v);rippleStable+=v;count+=v;}if(count&&(flags&RippleView)){auto v=RepairRippleView(expected);rippleViews+=v;count+=v;}}
      else if((flags&OutlineStereo)&&s.name=="PostProcessing/Outline"){count=RepairOutlineStereo(expected);outlines+=count;if(count&&(flags&OutlineGuard)){auto g=GuardOutlineStereo(expected);assert(g);outlineGuard+=g;count+=g;if(flags&OutlineFast){auto f=RepairOutlineFast(expected);assert(f);outlineFast+=f;count+=f;if(flags&OutlinePlanarGuard){auto g=GuardOutlinePlanar(expected);assert(g);planar+=g;count+=g;}}}}
      else if((flags&BlackHoleStereo)&&s.name=="BlackHole/BlackHole"){count=RepairBlackHoleStereo(expected);blackHole+=count;}
      else if((flags&PortalHighlight)&&s.name=="Library/PortalPeek"){count=RepairPortalHighlight(expected);portal+=count;}
      else if((flags&LibraryFloorStereo)&&s.name=="Library/ReflectiveFogPortal"){count=RepairLibraryFloorStereo(expected);floor+=count;}
      else if((flags&Geometry)&&GeometryShader(s.name)){
        bool stereo=false,mono=false;
        for(auto const& r:s.programRefs)if(r.blobIndex==static_cast<uint32_t>(e.blobIndex)&&r.gpuProgramType==e.programType){
          bool mv=false;for(auto k:r.keywordIndices)if(k<s.keywordNames.size()&&s.keywordNames[k]=="STEREO_MULTIVIEW_ON")mv=true;
          if(mv)stereo=true;else mono=true;
        }
        assert(stereo&&!mono);count=RepairGeometry(expected);geometries+=count;
        assert(expected.find("gl_ViewID_OVR")!=std::string::npos);
      }
      if((flags&GroundOutlineMask)&&s.name=="Desert/SandFog"){auto g=MarkLibraryGround(expected);groundMark+=g;count+=g;}
      if((flags&GroundOutlineMask)&&s.name=="PostProcessing/Outline"&&expected.find("vivify:r98f-library-nine-tap")!=std::string::npos){auto g=MaskLibraryGroundOutline(expected);groundMask+=g;count+=g;}
      assert(count&&std::string(n.code.begin(),n.code.end())==expected);
    }
    if(shaderChanged)++changedShaders;
    else assert(s.bodySize==t->bodySize&&std::equal(a.begin()+s.bodyFileOffset,a.begin()+s.bodyFileOffset+s.bodySize,b.begin()+t->bodyFileOffset));
  }
  assert(shadows==((flags&Shadow)?194:0));assert(ripples==((flags&Ripple)?24:0));assert(geometries==((flags&Geometry)?986:0));assert(rippleViews==((flags&RippleView)?4:0));assert(rippleExact==((flags&RippleExact)?56:0));
  assert(outlines==((flags&OutlineStereo)?18:0));assert(rippleStable==((flags&RippleStable)?8:0));assert(blackHole==((flags&BlackHoleStereo)?22:0));assert(outlineGuard==((flags&OutlineGuard)?14:0));
  assert(outlineFast==((flags&OutlineFast)?5:0));assert(portal==((flags&PortalHighlight)?2:0));assert(outroFog==((flags&OutroFast)?2:0));assert(planar==((flags&OutlinePlanarGuard)?1:0));assert(floor==((flags&LibraryFloorStereo)?2:0));
  assert(groundMark==((flags&GroundOutlineMask)?2:0));assert(groundMask==((flags&GroundOutlineMask)?1:0));
  std::cout<<"R105 ground tag="<<groundMark<<" mask="<<groundMask<<"\n";
  std::cout<<"R98 edits: outline="<<outlineFast<<" portal="<<portal<<" fog="<<outroFog<<" planar="<<planar<<"\n";
  std::cout<<"Native round-trip: "<<changedShaders<<" shaders, "<<changed<<" changed and "<<unchanged<<" unchanged program/opaque entries; "<<shadows<<" shadow, "<<ripples<<" ripple, "<<geometries<<" geometry substitutions, "<<rippleViews<<" ripple visual diagnostics, "<<outlines<<" outline substitutions, "<<rippleStable<<" stable ripple edits, "<<blackHole<<" black hole edits, "<<outlineGuard<<" outline guard edits. All shader references and untouched bodies preserved.\n";
}
