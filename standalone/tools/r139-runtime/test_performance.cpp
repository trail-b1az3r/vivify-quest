#include "VivifyShaderPerformanceR138.hpp"
#include "VivifyRenderPerformanceR139.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::ShaderPerformanceR138;
using namespace Vivify::RenderPerformanceR139;
int main(){
 int n=0; auto check=[&](bool v){++n;assert(v);};
 auto stage=[](std::string const& body){return std::string("#version 300 es\nprecision highp float;\nvoid main() {\n  ivec4 r0, r1;\n")+body+"  return;\n}\n";};
 auto f=stage("  r0.x = floatBitsToInt(2.0);\n  r0.y = floatBitsToInt(intBitsToFloat(r0.x) * 2.0);\n  r1.x = 0;\n  while (true) {\n    if (r1.x != 0) break;\n    r0.z = floatBitsToInt(intBitsToFloat(r0.y) * 3.0);\n    r0.w = floatBitsToInt(intBitsToFloat(r0.z) + 1.0);\n    r1.x = 1;\n  }\n  r1.y = int(intBitsToFloat(r0.w));\n");
 check(OptimizeLoopBlocks(f)>0);check(f.find("vivify_fp_b0_r0.x")!=f.npos);check(f.find("r0.x = floatBitsToInt(vivify_fp_b0_r0.x)")!=f.npos);check(f.find("if (r1.x != 0) break;")!=f.npos);check(f.find("r1.x = 1;")!=f.npos);check(f.find("r0.w")!=f.npos);check(OptimizeLoopBlocks(f)==0);
 f=stage("  r0.x = floatBitsToInt(1.0);\n  while (true) {\n    if (r0.x != 0) { break; }\n  }\n");auto old=f;check(OptimizeLoopBlocks(f)==0&&f==old);
 f=stage("  r0.x = floatBitsToInt(1.0);\n  while (true) {\n    r1.y = int(intBitsToFloat(r0.x));\n    if (r1.y != 0) break;\n  }\n");check(OptimizeLoopBlocks(f)==0);
 // No new scopes: a declaration used outside a region remains in main.
 f=stage("  ivec4 localValue = ivec4(7);\n  r0.x = floatBitsToInt(2.0);\n  r0.y = floatBitsToInt(intBitsToFloat(r0.x));\n  while (true) {\n    if (localValue.x != 0) break;\n  }\n  r1.x = localValue.x;\n");check(OptimizeLoopBlocks(f)>0);check(f.find("ivec4 localValue = ivec4(7);")!=f.npos);check(f.find("{ // vivify:r139") == f.npos);
 // Normalize only the exact signed-integer counter form. Preserve the final
 // comparison register and reject body writes to the counter.
 f=stage("  r0.x = -1;\n  while (true) {\n    r1.x = (1 < r0.x) ? -1 : 0;\n    if (r1.x != 0) break;\n    r0.y = r0.x;\n    r0.x = r0.x + 1;\n  }\n  r1.y = r1.x;\n");
 check(CanonicalizeIntegerLoops(f)==1);check(f.find("for (; r0.x <= 1; r0.x = r0.x + 1) {")!=f.npos);check(f.find("r1.x = 0;")!=f.npos);check(f.find("r1.x = -1;")!=f.npos);check(f.find("while (true)")==f.npos);
 f=stage("  r0.x = -1;\n  while (true) {\n    r1.x = (1 < r0.x) ? -1 : 0;\n    if (r1.x != 0) break;\n    r0.xy = ivec2(0);\n    r0.x = r0.x + 1;\n  }\n");old=f;check(CanonicalizeIntegerLoops(f)==0&&f==old);
 f=stage("  r0.x = 0;\n  while (true) {\n    r1.x = (intBitsToFloat(r0.x) > 1.0) ? -1 : 0;\n    if (r1.x != 0) break;\n    r0.x = floatBitsToInt(intBitsToFloat(r0.x) + 1.0);\n  }\n");old=f;check(CanonicalizeIntegerLoops(f)==0&&f==old);
 f=stage("  r0.x = -1;\n  while (true) {\n    r1.x = (1 < r0.x) ? -1 : 0;\n    if (r1.x != 0) break;\n    if (r0.y != 0) { break; }\n    r0.x = r0.x + 1;\n  }\n");old=f;check(CanonicalizeIntegerLoops(f)==0&&f==old);
 ImageContract a{100,200,5,0,4,2,2,1,1,1,1,true,true,true};auto b=a;
 check(Equivalent(a,b));b.samples=2;check(!Equivalent(a,b));b=a;b.fixed=false;check(!Equivalent(a,b));b=a;b.persistent=false;check(!Equivalent(a,b));b=a;b.filter=2;check(!Equivalent(a,b));b=a;b.format=6;check(!Equivalent(a,b));b=a;b.depthFormat=4;check(!Equivalent(a,b));b=a;b.created=false;check(!Equivalent(a,b));b=a;b.layers=1;check(!Equivalent(a,b));b=a;b.flags=2;check(!Equivalent(a,b));
 check(Select(true,false,true,true,true,true)==Boundary::PreOnly);check(Select(false,true,true,true,true,true)==Boundary::PostOnly);check(Select(true,true,true,true,true,true)==Boundary::Original);check(Select(false,false,true,true,true,true)==Boundary::Original);check(Select(true,false,false,true,true,true)==Boundary::Original);check(Select(true,false,true,false,true,true)==Boundary::Original);check(Select(true,false,true,true,false,true)==Boundary::Original);check(Select(true,false,true,true,true,false)==Boundary::Original);
 std::cout<<n<<" R139 policy checks passed\n";
}
