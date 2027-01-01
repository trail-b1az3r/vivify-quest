#include "VivifyShaderPerformanceR138.hpp"
#include "VivifyVideoRecoveryR133.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::ShaderPerformanceR138;
int main(){unsigned n=0; auto check=[&](bool v){++n;if(!v)std::cerr<<"failed "<<n<<"\n";assert(v);};
std::string code="#version 300 es\nprecision highp float;\nvoid main() {\n  ivec4 r0, r1;\n  r0.x = floatBitsToInt(2.0);\n  r0.y = floatBitsToInt(intBitsToFloat(r0.x) * 2.0);\n  while (true) {\n    if (r1.x != 0) {\n      r0.z = floatBitsToInt(intBitsToFloat(r0.y) * 3.0);\n      r0.w = floatBitsToInt(intBitsToFloat(r0.z) + 1.0);\n    } else {\n      r0.z = floatBitsToInt(intBitsToFloat(r0.y) * 4.0);\n      r0.w = floatBitsToInt(intBitsToFloat(r0.z) + 2.0);\n    }\n    if (r1.x != 0) break;\n    r1.x = 1;\n  }\n  r1.y = int(intBitsToFloat(r0.w));\n  return;\n}\n";
auto old=code;check(OptimizeLoopBlocks(code)==0&&code==old);check(OptimizeLoopBlocks(code,true)>0);check(code.find("} else {")!=code.npos);check(code.find("if (r1.x != 0) break;")!=code.npos);check(code.find("r0.w = floatBitsToInt(")!=code.npos);check(OptimizeLoopBlocks(code,true)==0);code=old;code.replace(code.find("} else {"),8,"} else { /*unknown*/");old=code;check(OptimizeLoopBlocks(code,true)==0&&code==old);
using Vivify::VideoRecoveryR133::WaitForFirstFrame;check(WaitForFirstFrame(true,true,true,false,-1,1,0));check(WaitForFirstFrame(true,true,true,false,-1,1,2));check(!WaitForFirstFrame(true,true,true,false,-1,2,2));check(!WaitForFirstFrame(true,true,true,false,0,1,2));check(!WaitForFirstFrame(false,true,true,false,-1,1,2));check(!WaitForFirstFrame(true,false,true,false,-1,1,2));check(!WaitForFirstFrame(true,true,false,false,-1,1,2));check(!WaitForFirstFrame(true,true,true,true,-1,1,2));std::cout<<n<<" R142 policy checks passed\n";}
