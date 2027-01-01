#pragma once
#include "VivifyInstanceContractR126.hpp"
#include "VivifySerializedFile.hpp"
#include <string>
namespace Vivify::ParticleContractR128 {
inline constexpr char Marker[]="vivify:r128-standard-particle-contract";
inline constexpr char Block[]="layout(std430, binding = 0) readonly buffer unity_ParticleInstanceData { unity_ParticleInstanceData_type unity_ParticleInstanceData_buf[]; };";
inline bool VerifyStage(std::string const& stage, SerializedFileParse::ProgramParameters const& params, bool requireBuffer) {
  bool const has = stage.find(Block)!=std::string::npos;
  if (requireBuffer && !has) return false;
  if (stage.find("unity_ParticleInstanceData_block")!=std::string::npos) return false;
  if (!has) return stage.find("unity_ParticleInstanceData_buf")==std::string::npos;
  if (stage.find("struct unity_ParticleInstanceData_type { uint value[14]; };")==std::string::npos || params.buffers.size()!=1 ||
      params.buffers[0].name!="unity_ParticleInstanceData" || params.buffers[0].index!=0 || !params.uavs.empty()) return false;
  return true;
}
inline bool Apply(std::string& linked,int version,SerializedFileParse::ProgramParameters const& vp,SerializedFileParse::ProgramParameters const* fp) {
  if (version<310 || linked.find("#ifdef GEOMETRY")!=std::string::npos || linked.find("#ifdef HULL")!=std::string::npos) return false;
  std::string const vtag="#ifdef VERTEX\n",ftag="#ifdef FRAGMENT\n";
  auto fstart=linked.find(ftag),vend=linked.rfind("#endif",fstart),fend=linked.rfind("#endif");
  if(!linked.starts_with(vtag)||!fp||fstart==std::string::npos||vend==std::string::npos||fend==std::string::npos||vend<vtag.size()||fend<fstart+ftag.size())return false;
  auto v=linked.substr(vtag.size(),vend-vtag.size()),f=linked.substr(fstart+ftag.size(),fend-fstart-ftag.size());
  if(v.find("gl_InstanceID")==std::string::npos||v.find("unity_ParticleInstanceData_buf[")==std::string::npos || !VerifyStage(v,vp,true)||!VerifyStage(f,*fp,false))return false;
  if(!InstanceContractR126::IntegerInstanceVarying(v,f))return false;
  // Ordinary UBO conversion is deliberately not applied to procedural
  // shaders. Their matrix setup is already in DXBC, and their data is SSBO.
  linked=vtag+v+"#endif\n"+ftag+f+"#endif\n// "+Marker+"\n";return true;
}
}
