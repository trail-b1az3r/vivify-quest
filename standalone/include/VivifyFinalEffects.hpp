#pragma once
#include <string>
#include <string_view>
#include <regex>
namespace Vivify::FinalEffects {
// ComputeGrabScreenPos was flipped to GLES when translating the vertex
// program. The authored Mochie depth-UV conversion still undoes D3D's Y
// inversion. Flip that reconstructed depth coordinate only when the exact
// consumer is a depth sample. Keep grab color, depth reconstruction, fog,
// reflections and every other shader unchanged.
inline unsigned RepairWaterGrabDepthY(std::string_view shader, bool grab, bool multiview, std::string& code) {
  if (shader != "Mochie/Water" || !grab || !multiview) return 0;
  static const std::regex pattern(
      R"((r[0-9]+\.[xyzw]) = floatBitsToInt\(\(_ProjectionParams\.x \* 0\.5 \+ 0\.5\)\);\n([ ]*)(r[0-9]+)\.([xyzw]) = floatBitsToInt\(\(\(-intBitsToFloat\((r[0-9]+\.[xyzw])\)\) \* _ProjectionParams\.x \+ intBitsToFloat\(\1\)\)\);\n)" );
  unsigned changed=0;
  std::string result;
  size_t cursor=0;
  for (std::sregex_iterator it(code.begin(),code.end(),pattern), end; it!=end; ++it) {
    auto const& m=*it;
    size_t const start=static_cast<size_t>(m.position()), after=start+static_cast<size_t>(m.length());
    // The sample may be on the next line, or follow a stereo layer write.
    size_t stop=after;
    for(int i=0;i<2;++i){auto n=code.find('\n',stop);stop=n==std::string::npos?code.size():n+1;}
    std::string_view next(code.data()+after,stop-after);
    auto const reg=m[3].str(), lane=m[4].str();
    if(next.find(reg+"."+lane+" = floatBitsToInt(1.0 - intBitsToFloat(")!=std::string_view::npos) continue;
    auto sample=next.find("textureLod(_CameraDepthTexture, intBitsToFloat("+reg+".");
    if(sample==std::string_view::npos) continue;
    size_t const swizzle=sample+std::string("textureLod(_CameraDepthTexture, intBitsToFloat(").size()+reg.size()+1;
    if(swizzle+1>=next.size()||next[swizzle+1]!=lane[0])continue;
    result.append(code,cursor,after-cursor);
    result+=m[2].str()+reg+"."+lane+" = floatBitsToInt(1.0 - intBitsToFloat("+reg+"."+lane+"));\n";
    cursor=after;++changed;
  }
  if(changed){result.append(code,cursor,std::string::npos);code=std::move(result);}
  return changed;
}
inline unsigned Repair(std::string_view shader, bool /*rainGrab*/, std::string& code) {
  if (shader == "AreaLit/LightMeshClear") {
    // Match the six authored AreaLit bit-plane depth clears. GLES is forward Z.
    unsigned n = 0;
    for (auto mask : {1,2,4,8,16,32}) {
      auto prefix = "r0.x = r0.x & " + std::to_string(mask) + ";\n  gl_FragDepth = ";
      auto before = prefix + "intBitsToFloat(((r0.x != 0) ? 1065353216 : 0));";
      auto p = code.find(before);
      if (p == std::string::npos) continue;
      code.replace(p, before.size(), prefix + "((r0.x != 0) ? 0.0 : 1.0);");
      ++n;
    }
    return n;
  }
  // Preserve the original Mochie/Water depth path. The clip-W repair
  // caused missing water on Quest.
  return 0;
}
}
