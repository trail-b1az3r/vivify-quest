#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
namespace Vivify::CameraTextureUsageR138 {
using Mask=uint16_t;
inline constexpr std::array<char const*,5> Names={"_CameraDepthTexture","_CameraDepthNormalsTexture","_CameraOpaqueTexture","_CameraMotionVectorsTexture","_LastCameraDepthTexture"};
inline constexpr Mask All=(Mask(1)<<Names.size())-1;
constexpr bool Needs(Mask mask,size_t i){return i<Names.size()&&(mask&(Mask(1)<<i))!=0;}
inline Mask Named(std::string_view text){Mask mask=0;for(size_t i=0;i<Names.size();++i)if(text.find(Names[i])!=text.npos)mask|=Mask(1)<<i;return mask;}
inline Mask UsedByProgram(std::string_view text){
  // Only fully generated GLSL with ordinary stage macros. Unknown includes,
  // token concatenation, string escaping and unrecognized preprocessor paths
  // keep every camera binding. A declaration counts as use (conservative).
  if(text.find("void main()") == text.npos || text.find('\\')!=text.npos || text.find('"')!=text.npos || text.find("##")!=text.npos)return All;
  for(size_t p=text.find('#');p!=text.npos;p=text.find('#',p+1)){
    auto line=text.substr(p,text.find('\n',p)==text.npos?text.size()-p:text.find('\n',p)-p);
    if(line.starts_with("#version ")||line.starts_with("#extension ")||line=="#endif"||line=="#ifdef VERTEX"||line=="#ifdef FRAGMENT"||line=="#ifdef GEOMETRY"||line=="#ifdef HULL"||line=="#ifdef DOMAIN"||line=="#ifndef UNITY_RUNTIME_INSTANCING_ARRAY_SIZE"||line=="#define UNITY_RUNTIME_INSTANCING_ARRAY_SIZE 2")continue;
    return All;
  }
  return Named(text);
}
}
