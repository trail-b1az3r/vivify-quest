#pragma once
#include <regex>
#include <string>
#include <string_view>
namespace Vivify::AreaLitBounds {
// The original scan has a 64-row ceiling and an empty-row sentinel. On Quest
// the authored/runtime light mesh can be shorter. Never fetch beyond its rows.
// Match the actual row-index/first two fetch sequence, not arbitrary 64 loops.
inline unsigned Apply(std::string_view shader,std::string& code){
  if(shader!="AreaLit/Standard"&&shader!="AreaLit/Projector"&&shader!="AreaLit/LightMesh")return 0;
  static const std::regex scan(R"((r[0-9]+\.[xyzw]) = \(uint\((r[0-9]+\.[xyzw])\) >= 64u\) \? -1 : 0;\n    if \(\1 != 0\) break;\n    (r[0-9]+)\.y = \2;\n    r[0-9]+\.xyzw = floatBitsToInt\(texelFetch\(_LightMesh, ivec2\(\3\.wy\), \3\.w\)\.xyzw\);\n    r[0-9]+\.xyzw = floatBitsToInt\(texelFetchOffset\(_LightMesh, ivec2\(\3\.wy\), \3\.w, ivec2\(1, 0\)\)\.xyzw\);)");
  std::string result;size_t cursor=0;unsigned count=0;
  for(std::sregex_iterator it(code.begin(),code.end(),scan),end;it!=end;++it){
    auto const& m=*it;size_t pos=m.position();auto match=m.str();auto offset=match.find(">= 64u");
    if(offset==std::string::npos)continue;
    result.append(code,cursor,pos+offset-cursor);
    result+=">= min(64u, uint(max(textureSize(_LightMesh, 0).y, 0)))";
    cursor=pos+offset+6;++count;
  }
  if(count){result.append(code,cursor,std::string::npos);code.swap(result);}return count;
}
}
