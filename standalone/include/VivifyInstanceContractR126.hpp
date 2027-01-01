#pragma once
#include <string>
#include <regex>
#include <array>
namespace Vivify::InstanceContractR126 {
inline void ReplaceAll(std::string& text, std::string const& from, std::string const& to) {
  for (size_t p=0; (p=text.find(from,p))!=std::string::npos; p+=to.size()) text.replace(p,from.size(),to);
}
// Keep DXBC register arithmetic, but transmit instance IDs as integer bits
// through the rasterizer. Original return paths stay inside the wrapper.
inline bool IntegerInstanceVarying(std::string& vertex, std::string& fragment) {
  std::string const name="vs_SV_InstanceID0";
  if(vertex.find(name)==std::string::npos && fragment.find(name)==std::string::npos) return true;
  auto replaceDeclaration=[&](std::string& stage,bool output) {
    std::string dir=output?"out":"in";
    std::string decl=dir+" vec4 "+name+";";
    size_t at=stage.find(decl);
    if(at==std::string::npos) return false;
    if(at>=5 && stage.substr(at-5,5)=="flat ") decl="flat "+decl;
    auto main=stage.find("void main()");
    if(main==std::string::npos || stage.find("void vivify_instance_main()")!=std::string::npos) return false;
    std::string replacement="flat "+dir+" highp uvec4 "+name+";\nvec4 vivify_instance_register;";
    ReplaceAll(stage,name,"vivify_instance_register");
    ReplaceAll(decl,name,"vivify_instance_register");
    at=stage.find(decl); if(at==std::string::npos) return false;
    stage.replace(at,decl.size(),replacement);
    main=stage.find("void main()");
    stage.replace(main,11,"void vivify_instance_main()");
    stage += output ? "\nvoid main() {\n  vivify_instance_register=vec4(0.0);\n  vivify_instance_main();\n  vs_SV_InstanceID0=floatBitsToUint(vivify_instance_register);\n}\n" :
                      "\nvoid main() {\n  vivify_instance_register=uintBitsToFloat(vs_SV_InstanceID0);\n  vivify_instance_main();\n}\n";
    return true;
  };
  if(!replaceDeclaration(vertex,true)) return false;
  if(fragment.find(name)!=std::string::npos && !replaceDeclaration(fragment,false)) return false;
  return true;
}
// Exact native 1088-byte stereo layout. Leave other block layouts alone.
inline bool NamedStereo(std::string& stage) {
  if(stage.find("vivify_cb_UnityStereoGlobals")==std::string::npos) return true;
  static const std::regex decl(R"(layout\(std140, binding = ([0-9]+)\) uniform UnityStereoGlobals \{ vec4 vivify_cb_UnityStereoGlobals\[68\]; \};)");
  std::smatch m;
  if(!std::regex_search(stage,m,decl)) return false;
  static constexpr std::array<char const*,8> matrices={"unity_StereoMatrixP","unity_StereoMatrixV","unity_StereoMatrixInvV","unity_StereoMatrixVP","unity_StereoCameraProjection","unity_StereoCameraInvProjection","unity_StereoWorldToCamera","unity_StereoCameraToWorld"};
  std::string text="layout(std140, binding = "+m[1].str()+") uniform UnityStereoGlobals {\n";
  for(auto name:matrices) text+="  vec4 hlslcc_mtx4x4"+std::string(name)+"[8];\n";
  text+="  vec3 unity_StereoWorldSpaceCameraPos[2];\n  vec4 unity_StereoScaleOffset[2];\n};\nvec4 vivify_stereo_row(int row) {\n";
  for(size_t i=0;i<matrices.size();++i) text+="  if (row < "+std::to_string((i+1)*8)+") return hlslcc_mtx4x4"+matrices[i]+"[row - "+std::to_string(i*8)+"];\n";
  text+="  if (row < 66) return vec4(unity_StereoWorldSpaceCameraPos[row - 64], 0.0);\n  return unity_StereoScaleOffset[row - 66];\n}";
  stage.replace(m.position(),m.length(),text);
  std::string const from="vivify_cb_UnityStereoGlobals[";
  for(size_t at=0;(at=stage.find(from,at))!=std::string::npos;) {
    size_t start=at+from.size(),end=start;int depth=1;
    for(;end<stage.size();++end) { if(stage[end]=='[')++depth;else if(stage[end]==']'&&!--depth)break; }
    if(end==stage.size())return false;
    auto index=stage.substr(start,end-start);
    auto repl="vivify_stereo_row("+index+")";
    stage.replace(at,end-at+1,repl); at+=repl.size();
  }
  return stage.find("vivify_cb_UnityStereoGlobals")==std::string::npos;
}
inline bool Apply(std::string& linked) {
  if(linked.find("vivify:named-instancing-layout")==std::string::npos || linked.find("vivify:r123-explicit-instance-bindings")==std::string::npos || linked.find("#ifdef GEOMETRY")!=std::string::npos || linked.find("#ifdef HULL")!=std::string::npos) return false;
  std::string const vtag="#ifdef VERTEX\n", ftag="#ifdef FRAGMENT\n";
  auto vstart=linked.find(vtag),fstart=linked.find(ftag);
  if(vstart!=0||fstart==std::string::npos) return false;
  auto vend=linked.rfind("#endif",fstart),fend=linked.rfind("#endif");
  if(vend==std::string::npos||fend==std::string::npos||vend<=vtag.size()||fend<=fstart+ftag.size())return false;
  auto v=linked.substr(vtag.size(),vend-vtag.size());
  auto f=linked.substr(fstart+ftag.size(),fend-fstart-ftag.size());
  if(!IntegerInstanceVarying(v,f)||!NamedStereo(v)||!NamedStereo(f))return false;
  linked=vtag+v+"#endif\n"+ftag+f+"#endif\n// vivify:r123-explicit-instance-bindings\n// vivify:r126-native-instance-contract\n";
  return true;
}
}
