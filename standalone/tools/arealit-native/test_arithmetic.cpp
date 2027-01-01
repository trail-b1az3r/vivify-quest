#include "VivifyAreaLitArithmetic.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <filesystem>
int main(int argc,char** argv){
 using Vivify::AreaLitArithmetic::Apply;
 std::string original="  ivec3 sel_movc4904 = r4.zzz;\n  ivec3 set_movc4904 = r13.xyz;\n  ivec3 clr_movc4904 = r8.xyz;\n  r8.xyz = ivec3((sel_movc4904.x != 0) ? set_movc4904.x : clr_movc4904.x, (sel_movc4904.y != 0) ? set_movc4904.y : clr_movc4904.y, (sel_movc4904.z != 0) ? set_movc4904.z : clr_movc4904.z);\n";
 auto copy=original;assert(Apply("Custom/AreaLit",copy)==0&&copy==original);assert(Apply("AreaLit/Standard",copy)==1&&copy=="  r8.xyz = (r4.z != 0) ? r13.xyz : r8.xyz;\n");assert(Apply("AreaLit/Standard",copy)==0);
 copy=original;copy.replace(copy.find("r4.zzz"),6,"r4.xyz");auto old=copy;assert(Apply("AreaLit/Standard",copy)==0&&copy==old);
 copy=original;copy.replace(copy.find("set_movc4904.y"),14,"set_movc4904.x");old=copy;assert(Apply("AreaLit/Standard",copy)==0&&copy==old);
 unsigned total=0,files=0;for(int i=1;i<argc;++i){std::filesystem::path path(argv[i]);auto name=path.filename().string();std::ifstream in(path);std::string text((std::istreambuf_iterator<char>(in)),{});std::string shader=name.starts_with("AreaLit_Standard_")?"AreaLit/Standard":name.starts_with("AreaLit_Projector_")?"AreaLit/Projector":name.starts_with("AreaLit_LightMesh_")?"AreaLit/LightMesh":"unknown";auto n=Apply(shader,text);if(n){++files;total+=n;}assert(!Apply(shader,text));}
 std::cout<<files<<" actual programs changed, "<<total<<" scalar-predicate vector selects folded\n";
}
