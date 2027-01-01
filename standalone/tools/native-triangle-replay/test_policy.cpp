#include "VivifyNativeGeometryLowering.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::NativeGeometry;
int main(){
 assert(Groups("void main(){ EmitVertex(); EmitVertex(); EmitVertex(); EndPrimitive(); }"));
 assert(Groups("void main(){if(x){EmitVertex();EmitVertex();EmitVertex();EndPrimitive();}else{EmitVertex();EmitVertex();EmitVertex();EndPrimitive();}}"));
 assert(!Groups("void main(){EmitVertex();EmitVertex();EndPrimitive();}"));
 assert(!Groups("void main(){EmitVertex();EmitVertex();EmitVertex();EmitVertex();EndPrimitive();}"));
 assert(!Groups("void main(){for(int i=0;i<3;i++){EmitVertex();}EndPrimitive();}"));
 assert(!Groups("void main(){EmitVertex();if(x){EmitVertex();EmitVertex();}EndPrimitive();}"));
 assert(!Groups("void main(){EmitVertex();EmitVertex();EmitVertex();return;EndPrimitive();}"));
 assert(!Groups("void main(){EmitVertex();EmitVertex();EmitVertex();}"));
 const std::string source=R"(#ifdef VERTEX
#version 310 es
in highp vec4 in_POSITION0;
void main(){gl_Position=in_POSITION0;}
#endif
#ifdef FRAGMENT
#version 310 es
precision highp float;
layout(location=0) out vec4 c;
void main(){c=vec4(1);}
#endif
#ifdef GEOMETRY
#version 310 es
layout(triangles) in;
layout(triangle_strip) out;
layout(max_vertices = 3) out;
void main(){gl_Position=gl_in[0].gl_Position;EmitVertex();gl_Position=gl_in[1].gl_Position;EmitVertex();gl_Position=gl_in[2].gl_Position;EmitVertex();EndPrimitive();}
#endif
)";
 auto mono=Lower(source,false),stereo=Lower(source,true);
 assert(mono.ok&&stereo.ok&&mono.source.find("#ifdef GEOMETRY")==std::string::npos);
 assert(stereo.source.find("GL_OVR_multiview2 : require")!=std::string::npos&&stereo.source.find("EXT_multiview_tessellation_geometry_shader")==std::string::npos);
 assert(stereo.source.find("vivify_slot")!=std::string::npos&&stereo.source.find("93.25")!=std::string::npos);
 auto line=source;line.replace(line.find("triangle_strip"),14,"line_strip");assert(!Lower(line,true).ok);
 auto large=source;large.replace(large.find("max_vertices = 3"),16,"max_vertices = 15");assert(!Lower(large,true).ok);
 auto missing=source.substr(0,source.find("#ifdef GEOMETRY"));assert(!Lower(missing,true).ok);
 auto layered=source;layered.insert(layered.find("gl_Position=gl_in"),"gl_Layer=0;");assert(!Lower(layered,true).ok);
 std::cout<<"Native triangle replay policy: 8 group checks and 7 lowering checks passed\n";
}
