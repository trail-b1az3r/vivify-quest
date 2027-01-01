#pragma once
#include "VivifyDxbc.hpp"
#include <sstream>
#include <regex>
namespace Vivify::GrassLowering {
inline constexpr char Marker[]="vivify:baked-uniform-grass-v2";
inline void Replace(std::string& s,std::string const& a,std::string const& b){for(size_t i=0;(i=s.find(a,i))!=std::string::npos;i+=b.size())s.replace(i,a.size(),b);}
// Only the verified three-vertex Roystan-style kernel. Execute the actual
// original compiled geometry program up to this vertex's selected emission.
inline bool Lower(Dxbc::GlslResult const& vs,Dxbc::GlslResult const& gs,Dxbc::GlslResult& out){
  auto const& v=vs.source; auto const& g=gs.source;
  if(g.find("layout(triangles) in;")==std::string::npos||g.find("layout(triangle_strip, max_vertices = 3) out;")==std::string::npos||g.find("_WindDistortionMap")==std::string::npos||g.find("_BladeHeight")==std::string::npos||g.find("_BladeWidth")==std::string::npos||g.find("_CullingDistanceStart")==std::string::npos)return false;
  auto vm=v.find("void main() {");auto gm=g.find("void main() {");if(vm==std::string::npos||gm==std::string::npos)return false;
  // The upstream vertex stage must only forward position/basis and instance ID.
  auto vb=v.substr(vm+14); std::istringstream vin(vb); std::string line, instance; bool p=false,n=false,t=false;
  while(std::getline(vin,line)){
    if(line.empty()||line=="}"||line=="  return;")continue;
    if(line=="  gl_Position.xyzw = in_POSITION0.xyzw;")p=true;
    else if(line=="  vs_NORMAL0.xyz = in_NORMAL0.xyz;")n=true;
    else if(line=="  vs_TANGENT0.xyzw = in_TANGENT0.xyzw;")t=true;
    else if(line.starts_with("  ivec4 vInstanceID = "))instance+=line+"\n";
    else if(line=="  vs_SV_InstanceID0.x = intBitsToFloat(vInstanceID.x);")instance+="  vivify_instance.x = intBitsToFloat(vInstanceID.x);\n";
    else return false;
  }
  if(!p||!n||!t)return false;
  std::string declarations;std::istringstream gin(g.substr(0,gm));
  while(std::getline(gin,line)){
    if(line.empty()||line.starts_with("#version")||line.starts_with("#extension GL_OVR_multiview2")||line.starts_with("#extension GL_EXT_multiview_tessellation_geometry_shader")||line=="#ifdef GL_EXT_multiview_tessellation_geometry_shader"||line=="layout(num_views = 2) in;"||line=="#endif"||line.starts_with("precision ")||line.starts_with("layout(triangles)")||line.starts_with("layout(triangle_strip")||line=="in vec4 vs_NORMAL0[];"||line=="in vec4 vs_TANGENT0[];"||line=="in vec4 vs_SV_InstanceID0[];")continue;
    if(line.starts_with("in ")||line.starts_with("flat in "))return false;
    declarations+=line+"\n";
  }
  // Instancing translator emits conditional array definitions; preserve their
  // #endif rather than dropping it with the geometry-only preamble.
  if(declarations.find("#if")!=std::string::npos){declarations.clear();std::istringstream again(g.substr(0,gm));bool viewBlock=false;while(std::getline(again,line)){
    if(line=="#ifdef GL_EXT_multiview_tessellation_geometry_shader"){viewBlock=true;continue;}if(viewBlock){if(line=="#endif")viewBlock=false;continue;}
    if(line.empty()||line.starts_with("#version")||line.starts_with("#extension GL_OVR_multiview2")||line.starts_with("#extension GL_EXT_multiview_tessellation_geometry_shader")||line.starts_with("precision ")||line.starts_with("layout(triangles)")||line.starts_with("layout(triangle_strip")||line=="in vec4 vs_NORMAL0[];"||line=="in vec4 vs_TANGENT0[];"||line=="in vec4 vs_SV_InstanceID0[];")continue;declarations+=line+"\n";
  }}
  auto body=g.substr(gm+14); // strip only the proven distance thinning branch
  std::regex cull(R"(  if \(r0\.[xyz] != 0\) \{\n    return;\n  \}\n)");
  auto begin=std::sregex_iterator(body.begin(),body.end(),cull);if(std::distance(begin,std::sregex_iterator())!=1)return false;
  body=std::regex_replace(body,cull,"");
  Replace(body,"gl_in[0].gl_Position","in_POSITION0");Replace(body,"vs_NORMAL0[0]","in_NORMAL0");Replace(body,"vs_TANGENT0[0]","in_TANGENT0");
  if(body.find("vs_SV_InstanceID0[0]")!=std::string::npos&&instance.empty())return false;
  Replace(body,"vs_SV_InstanceID0[0]","vivify_instance");
  body=std::regex_replace(body,std::regex(R"(  gl_Layer = [^\n]*;\n)"),"");
  body=std::regex_replace(body,std::regex(R"(  EndPrimitive\(\);\n)"),"");
  for(int i=0;i<3;i++){auto at=body.find("EmitVertex();");if(at==std::string::npos)return false;body.replace(at,13,"if (vivify_corner == "+std::to_string(i)+") return;");}
  if(body.find("EmitVertex")!=std::string::npos||body.find("gl_in[")!=std::string::npos||body.find("gl_Layer")!=std::string::npos||body.find("gl_PrimitiveID")!=std::string::npos||body.find("vs_NORMAL0[")!=std::string::npos||body.find("vs_TANGENT0[")!=std::string::npos)return false;
  std::string head=v.substr(0,vm);head=std::regex_replace(head,std::regex(R"(out vec4 vs_(NORMAL0|TANGENT0|SV_InstanceID0);\n)"),"");
  // UV4 has the marker and corner selection; no original UV channel touched.
  // Unity's channel mapping for this additional input is written by converter.
  out=vs;out.source=head+"in vec2 in_TEXCOORD4;\n"+declarations+"// "+Marker+"\nvoid main() {\n  if (in_TEXCOORD4.y < 0.5) { gl_Position = vec4(2.0,2.0,2.0,1.0); return; }\n  int vivify_corner = int(in_TEXCOORD4.x + 0.5);\n  vec4 vivify_instance = vec4(0.0);\n"+instance+body;
  // The geometry emitter may require ES 3.10 arithmetic (bitfieldInsert,
  // etc.). Its stage-only ES 3.20 requirement is removed by lowering.
  out.version=std::max(vs.version,std::min(gs.version,310));out.renamedVaryings=gs.renamedVaryings;return true;
}
}
