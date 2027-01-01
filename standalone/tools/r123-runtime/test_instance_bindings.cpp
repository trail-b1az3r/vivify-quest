#include "VivifyInstanceBindingsR123.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::InstanceBindingsR123;
using namespace SerializedFileParse;
static ProgramParameter Binding(std::string name,int index){ProgramParameter p;p.name=name;p.index=index;return p;}
int main(){
 ProgramParameters v,f;v.constantBufferBindings={Binding("UnityStereoGlobals",1),Binding("UnityInstancing_PerDraw0",3)};
 std::string source="#ifdef VERTEX\n#version 300 es\n// vivify:named-instancing-layout\nlayout(std140) uniform UnityStereoGlobals { vec4 x[68]; };\nlayout(std140) uniform UnityInstancing_PerDraw0 { vec4 y[8]; };\n#endif\n#ifdef FRAGMENT\n#version 300 es\n#endif\n";
 auto test=source;int ver=300;assert(Apply(test,ver,v,&f));assert(ver==310);assert(test.find("layout(std140, binding = 1) uniform UnityStereoGlobals")!=std::string::npos);assert(test.find("layout(std140, binding = 3) uniform UnityInstancing_PerDraw0")!=std::string::npos);assert(test.find("#version 300 es")==std::string::npos);
 test=source;ver=300;v.constantBufferBindings[1].index=1;assert(!Apply(test,ver,v,&f)&&test==source&&ver==300);
 v.constantBufferBindings[1].index=3;test=source;test.replace(test.find("#ifdef FRAGMENT"),std::string::npos,"#ifdef FRAGMENT\n#version 300 es\nlayout(std140) uniform UnityInstancing_PerDraw0 { vec4 y[8]; };\n#endif\n");auto before=test;f.constantBufferBindings={Binding("UnityInstancing_PerDraw0",2)};assert(!Apply(test,ver,v,&f)&&test==before&&ver==300);f.constantBufferBindings[0].index=3;assert(Apply(test,ver,v,&f));
 test=source;ver=300;v.constantBufferBindings.pop_back();assert(!Apply(test,ver,v,&f)&&test==source);
 std::cout<<"R123F binding tests: distinct slots, stage agreement, collision and missing binding rejection passed\n";
}
