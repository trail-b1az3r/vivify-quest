// Rebuild only Vivify's private depth-copy shader; preserve the serialized
// binding ABI, program indices and positive-index raw branch.
#include "VivifySerializedFile.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using namespace SerializedFileParse;
static void replace_once(std::string& code, std::string const& from, std::string const& to) {
  auto p=code.find(from);
  if(p==std::string::npos || code.find(from,p+from.size())!=std::string::npos) throw std::runtime_error("unexpected depth shader expression");
  code.replace(p,from.size(),to);
}
int main(int argc,char** argv) try {
  if(argc!=3) return 2;
  std::ifstream in(argv[1],std::ios::binary);
  std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),{});
  auto report=InspectSerializedFile(bytes.data(),bytes.size());
  std::vector<ObjectEdit> edits;
  int count=0;
  for(auto const& shader:report.shaders) {
    if(shader.name!="VivifyInternal/DepthBlitArraySlice") continue;
    auto decoded=DecodeShaderPrograms(bytes.data(),bytes.size(),shader);
    if(!decoded.ok) throw std::runtime_error("decode failed");
    for(auto& p:decoded.programs) {
      if(p.raw) continue;
      std::string code(p.code.begin(),p.code.end());
      if(code.find("r0.z = floatBitsToInt(_ArraySliceIndex);")==std::string::npos) continue;
      // This is an explicit slice blit, NOT a world-space stereo draw. Both
      // program variants must cover the entire destination, even when Unity's
      // stereo VP still describes the gameplay camera.
      auto vstart=code.find("void main() {");
      auto vend=code.find("\n}\n#endif",vstart);
      if(vstart==std::string::npos || vend==std::string::npos || code.find("#ifdef FRAGMENT",vend)==std::string::npos)
        throw std::runtime_error("unexpected vertex shader body");
      code.replace(vstart,vend-vstart,"void main() {\n  gl_Position = vec4(in_TEXCOORD0.xy * 2.0 - 1.0, 0.0, 1.0);\n  vs_TEXCOORD0 = in_TEXCOORD0;\n  return;");
      replace_once(code,"r0.z = floatBitsToInt(_ArraySliceIndex);",
          "r0.z = floatBitsToInt(_ArraySliceIndex < 0.0 ? -1.0 - _ArraySliceIndex : mod(_ArraySliceIndex, 2.0));");
      replace_once(code,"SV_Target0.xyzw = texture(_CameraDepthTexture, intBitsToFloat(r0.xyz)).xyzw;",
          "highp vec4 rawDepth = texture(_CameraDepthTexture, intBitsToFloat(r0.xyz));\n"
          "  if (_ArraySliceIndex >= 4.0) {\n"
          "    SV_Target0 = vec4(64.0, 128.0, 192.0, 255.0) / 255.0;\n"
          "  } else if (_ArraySliceIndex >= 2.0) {\n"
          "    highp float d = rawDepth.x;\n"
          "    if (isnan(d) || isinf(d) || d < 0.0 || d > 1.0) { SV_Target0 = vec4(0.0,0.0,1.0,1.0); }\n"
          "    else { highp float n = floor(d * 65535.0 + 0.5); SV_Target0 = vec4(floor(n/256.0), mod(n,256.0), 0.0, 255.0)/255.0; }\n"
          "  } else { SV_Target0 = _ArraySliceIndex < 0.0 ? vec4(1.0 - rawDepth.x, rawDepth.yzw) : rawDepth; }");
      p.code.assign(code.begin(),code.end()); ++count;
    }
    auto store=EncodeShaderPrograms(shader.platforms,decoded.programs,decoded.layouts);
    if(!store.ok) throw std::runtime_error(store.message);
    auto rebuilt=BuildShaderObjectBody(bytes.data(),bytes.size(),shader,shader.platforms,store);
    if(!rebuilt.ok) throw std::runtime_error(rebuilt.message);
    edits.push_back({shader.pathID,std::move(rebuilt.body)});
  }
  if(edits.size()!=1 || count!=4) throw std::runtime_error("expected four known array depth programs");
  auto result=RewriteSerializedFile(bytes.data(),bytes.size(),edits);
  if(!result.ok) throw std::runtime_error(result.message);
  std::ofstream out(argv[2],std::ios::binary);out.write(reinterpret_cast<char const*>(result.data.data()),result.data.size());
  if(!out) throw std::runtime_error("write failed");
  std::cout<<"Patched "<<count<<" array depth programs; all other objects preserved\n";
  return 0;
} catch(std::exception const& e) {std::cerr<<e.what()<<'\n';return 1;}
