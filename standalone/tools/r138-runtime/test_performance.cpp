#include "VivifyShaderPerformanceR138.hpp"
#include "VivifyCameraTextureUsageR138.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::ShaderPerformanceR138;
using namespace Vivify::CameraTextureUsageR138;
int main(){
  int count=0;
  auto check=[&](bool ok){++count;assert(ok);};
  auto stage=[](std::string const& body){return std::string("#version 300 es\nprecision highp float;\nvoid main() {\n  ivec4 r0, r1;\n")+body+"  return;\n}\n";};
  auto f=stage("  r0.x = floatBitsToInt(2.0);\n  r0.y = floatBitsToInt(intBitsToFloat(r0.x) * 2.0);\n  r1.x = int(intBitsToFloat(r0.y));\n");
  check(OptimizeFloatLifetimes(f)==2);check(f.find("vivify_fp_r0.x")!=f.npos);check(f.find("intBitsToFloat(r0.x)")==f.npos);
  f=stage("  r0.x = floatBitsToInt(2.0);\n  r1.x = r0.x & 7;\n  r0.x = floatBitsToInt(4.0);\n  r1.y = int(intBitsToFloat(r0.x));\n");
  check(OptimizeFloatLifetimes(f)==1);check(f.find("r0.x = floatBitsToInt(2.0)")!=f.npos);check(f.find("r0.x & 7")!=f.npos);
  f=stage("  r0.x = floatBitsToInt(2.0);\n  r0.y = 5;\n  r1.xy = floatBitsToInt(intBitsToFloat(r0.xy));\n");
  check(OptimizeFloatLifetimes(f)==0);
  f=stage("  r0.x = floatBitsToInt(2.0);\n  if (r0.x > 0) { r0.x = 0; }\n");auto old=f;check(OptimizeFloatLifetimes(f)==0&&f==old);
  f=stage("  r0.x = floatBitsToInt(2.0);\n  r1.x = customOut(r0.x);\n");old=f;check(OptimizeFloatLifetimes(f)==0&&f==old);
  f=stage("  r0.x = floatBitsToInt(2.0);\n  r0.y = floatBitsToInt(4.0);\n  r1.x = r0.y & 7;\n  r1.xy = floatBitsToInt(intBitsToFloat(r0.xy));\n");check(OptimizeFloatLifetimes(f)==0);
  std::string v="#version 300 es\nprecision highp float;\nout vec4 vs_TEXCOORD0;\nout vec4 vs_TEXCOORD1;\nflat out vec4 vs_TEXCOORD2;\nflat out highp uvec4 vs_SV_InstanceID0;\nvoid main() {\n  vs_TEXCOORD0.xyzw = vec4(1.0);\n  vs_TEXCOORD1.xyzw = vec4(2.0);\n  vs_TEXCOORD2.xyzw = vec4(3.0);\n  vs_SV_InstanceID0.xyzw = uvec4(0u);\n  gl_Position = vec4(1.0);\n  return;\n}\n";
  f="#version 300 es\nprecision highp float;\nin vec4 vs_TEXCOORD0;\nin vec4 vs_TEXCOORD1;\nflat in vec4 vs_TEXCOORD2;\nflat in highp uvec4 vs_SV_InstanceID0;\nout vec4 color;\nvoid main() {\n  color = vec4(vs_TEXCOORD0.yw, 0.0, 1.0);\n  return;\n}\n";
  check(OptimizeVaryings(v,f)==2);check(v.find("out vec2 vs_TEXCOORD0;")!=v.npos);check(f.find("vs_TEXCOORD0.xy")!=f.npos);check(v.find("vs_TEXCOORD0 = vivify_link_vs_TEXCOORD0.yw;")!=v.npos);check(f.find("in vec4 vs_TEXCOORD1;")==f.npos);check(f.find("flat in vec4 vs_TEXCOORD2;")!=f.npos);check(f.find("flat in highp uvec4 vs_SV_InstanceID0;")!=f.npos);
  check(OptimizeVaryings(v,f)==0);
  std::string unsupported="#ifdef VERTEX\n"+v+"#endif\n#ifdef GEOMETRY\nvoid main() {}\n#endif\n#ifdef FRAGMENT\n"+f+"#endif\n";old=unsupported;auto result=OptimizeLinked(unsupported);check(!result.floatDefinitions&&!result.varyings&&old==unsupported);
  check(UsedByProgram("#version 300 es\nvoid main() {}\n")==0);
  check(UsedByProgram("#ifdef FRAGMENT\nuniform sampler2D _CameraDepthTexture;\nvoid main() {}\n#endif\n")==1);
  check(UsedByProgram("#include \"unknown\"\nvoid main() {}\n")==All);
  check(UsedByProgram("#define X 0\nvoid main() {}\n")==All);
  check(UsedByProgram("malformed")==All);check(Named("_CameraOpaqueTexture _LastCameraDepthTexture")==20);
  std::cout<<count<<" performance policy assertions passed\n";
}
