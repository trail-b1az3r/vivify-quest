#pragma once
// R117F: narrowly lower the exact native Sweet Memories / To Tempt kernels.
// All authored fragment calculations are retained; only geometry is replaced.
#include "VivifyNativeGeometryLowering.hpp"
#include <array>
#include <cstdint>
#include <string_view>
namespace Vivify::NativeWireframe117 {
inline constexpr char Marker[]="vivify:r117-native-wireframe";
inline uint64_t Hash(std::string_view s){uint64_t h=14695981039346656037ull;for(unsigned char c:s){h^=c;h*=1099511628211ull;}return h;}
inline uint64_t Hash(std::vector<uint8_t> const& s){return Hash(std::string_view(reinterpret_cast<char const*>(s.data()),s.size()));}
inline constexpr uint64_t SimpleCode[]={1358201644341556827ull,9244466277810725808ull,12031139265961202197ull,8453505105082158984ull};
inline constexpr uint64_t SimpleParams[]={1302482524696776250ull,14972608776470253214ull,10037921195563304464ull,9570481819729565169ull};
inline constexpr uint64_t SpatialParams=231641316950185616ull;
inline bool Spatial(std::string_view n){return n=="VR/SpatialMapping/Wireframe"||n=="Custom/SpatialMapping/Wireframe";}
inline bool SweetCornersBundle(std::string_view p){return p.find("triangle-r119-sweet-corners-")!=std::string_view::npos&&p.ends_with(".r94f.vivify");}
inline bool SweetBundle(std::string_view p){return SweetCornersBundle(p)||(p.find("triangle-r118-sweet-wireframe-")!=std::string_view::npos&&p.ends_with(".r94f.vivify"));}
inline bool Bundle(std::string_view p){return SweetBundle(p)||(p.find("triangle-r117-wireframe-")!=std::string_view::npos&&p.ends_with(".r94f.vivify"));}
inline std::string StereoBlock(){return R"(layout(binding=0,std140) uniform UnityStereoGlobals {
vec4 hlslcc_mtx4x4unity_StereoMatrixP[8];
vec4 hlslcc_mtx4x4unity_StereoMatrixV[8];
vec4 hlslcc_mtx4x4unity_StereoMatrixInvV[8];
vec4 hlslcc_mtx4x4unity_StereoMatrixVP[8];
vec4 hlslcc_mtx4x4unity_StereoCameraProjection[8];
vec4 hlslcc_mtx4x4unity_StereoCameraInvProjection[8];
vec4 hlslcc_mtx4x4unity_StereoWorldToCamera[8];
vec4 hlslcc_mtx4x4unity_StereoCameraToWorld[8];
vec3 unity_StereoWorldSpaceCameraPos[2];
vec4 unity_StereoScaleOffset[2];
};
)";}
// Exact native Unity 2021 GLES inline parameter format, as read from the
// supplied bundles. The block layout matches Sweet Memories' own native
// stereo record (1088 bytes). Never rewrite any other parameter record.
inline std::vector<uint8_t> SpatialStereoParameters(){
 std::vector<uint8_t> b; auto u=[&](uint32_t x){for(int i=0;i<4;i++)b.push_back(uint8_t(x>>(8*i)));};
 auto s=[&](std::string_view x){u(x.size());b.insert(b.end(),x.begin(),x.end());while(b.size()%4)b.push_back(0);};
 auto group=[&](std::string_view n,uint32_t bytes,uint32_t count){s(n);u(bytes);u(count);};
 auto param=[&](std::string_view n,int rows,int cols,int matrix,int array,int off){s(n);u(0);u(rows);u(cols);u(matrix);u(array);u(off);};
 u(202012090);u(4);group("",0,0);u(0);
 group("$Globals",64,1);param("unity_ObjectToWorld",4,4,1,0,0);u(0);
 group("$Globals",4,1);param("_WireThickness",1,1,0,0,0);u(0);
 group("UnityStereoGlobals",1088,10);
 param("unity_StereoWorldSpaceCameraPos",1,3,0,2,1024);param("unity_StereoScaleOffset",1,4,0,2,1056);
 constexpr std::string_view names[]={"unity_StereoMatrixP","unity_StereoMatrixV","unity_StereoMatrixInvV","unity_StereoMatrixVP","unity_StereoCameraProjection","unity_StereoCameraInvProjection","unity_StereoWorldToCamera","unity_StereoCameraToWorld"};
 for(int i=0;i<8;i++)param(names[i],4,4,1,2,i*128);u(0);u(1);s("UnityStereoGlobals");u(1);u(0);u(0);return b;
}
inline NativeGeometry::Result Lower(std::string_view name,std::string const& src,bool stereo,bool instanced,bool realCorners=false){
 auto fail=[](std::string why){return NativeGeometry::Result{false,{},std::move(why)};};
 bool spatial=Spatial(name);int variant=(stereo?1:0)+(instanced?2:0);auto hash=Hash(src);
 if(spatial){if(stereo||instanced||hash!=(name=="VR/SpatialMapping/Wireframe"?16674869489118918225ull:18028301562947042412ull))return fail("unknown native spatial kernel");stereo=true;}
 else if(name!="Wireframe (Geometry Shader)"||hash!=SimpleCode[variant])return fail("unknown native corner kernel");
 auto f=NativeGeometry::Stage(src,"FRAGMENT","GEOMETRY");if(f.empty())return fail("missing native fragment");
 if(spatial){
   auto at=f.find("#version 310 es\n");if(at==std::string::npos)return fail("fragment version");
   f.insert(at+16,"#extension GL_OVR_multiview2 : require\n");
   // Match the native HLSLCC whitespace as stored, not its diagnostic dump.
   std::regex camera(R"(uniform\s+vec3\s+_WorldSpaceCameraPos\s*;)");
   if(!std::regex_search(f,camera))return fail("native camera binding not found");
   f=std::regex_replace(f,camera,StereoBlock());
   f=NativeGeometry::Token(f,"_WorldSpaceCameraPos","unity_StereoWorldSpaceCameraPos[int(gl_ViewID_OVR)]");
 }
 std::string v="#version 310 es\n";
 if(stereo)v+="#extension GL_OVR_multiview2 : require\nlayout(num_views=2) in;\n";
 v+="precision highp float;\nprecision highp int;\n// "+std::string(NativeGeometry::Marker)+"\n// "+Marker+"\n";
 v+="in highp vec4 in_POSITION0;\nin highp vec4 in_TEXCOORD1;\nin highp vec4 in_TEXCOORD2;\nin highp vec4 in_TEXCOORD3;\n";
 if(stereo)v+=StereoBlock();else v+="uniform vec4 hlslcc_mtx4x4unity_MatrixVP[4];\n";
 if(instanced){v+=R"(#ifndef UNITY_RUNTIME_INSTANCING_ARRAY_SIZE
#define UNITY_RUNTIME_INSTANCING_ARRAY_SIZE 2
#endif
uniform int unity_BaseInstanceID;
struct unity_Builtins0Array_Type { vec4 hlslcc_mtx4x4unity_ObjectToWorldArray[4]; vec4 hlslcc_mtx4x4unity_WorldToObjectArray[4]; };
)";v+="layout(binding="+std::to_string(stereo?1:0)+",std140) uniform UnityInstancing_PerDraw0 { unity_Builtins0Array_Type unity_Builtins0Array[UNITY_RUNTIME_INSTANCING_ARRAY_SIZE]; };\n";}
 else v+="uniform vec4 hlslcc_mtx4x4unity_ObjectToWorld[4];\n";
 if(spatial)v+="uniform float _WireThickness;\nlayout(location=0) out highp vec4 gs_TEXCOORD0;\nlayout(location=1) out highp vec4 gs_TEXCOORD1;\n";
 else v+="layout(location=0) out highp vec2 gs_TEXCOORD0;\n";
 v+="mat4 objectMatrix(){\n";
 std::string m=instanced?"unity_Builtins0Array[unity_BaseInstanceID+gl_InstanceID].hlslcc_mtx4x4unity_ObjectToWorldArray":"hlslcc_mtx4x4unity_ObjectToWorld";
 v+="return mat4("+m+"[0],"+m+"[1],"+m+"[2],"+m+"[3]);}\nmat4 viewProjection(){\n";
 if(stereo)v+="int e=4*int(gl_ViewID_OVR);return mat4(hlslcc_mtx4x4unity_StereoMatrixVP[e],hlslcc_mtx4x4unity_StereoMatrixVP[e+1],hlslcc_mtx4x4unity_StereoMatrixVP[e+2],hlslcc_mtx4x4unity_StereoMatrixVP[e+3]);}\n";
 else v+="return mat4(hlslcc_mtx4x4unity_MatrixVP[0],hlslcc_mtx4x4unity_MatrixVP[1],hlslcc_mtx4x4unity_MatrixVP[2],hlslcc_mtx4x4unity_MatrixVP[3]);}\n";
 v+=R"(float safeW(float w){return abs(w)>1e-7?w:(w<0.0?-1e-7:1e-7);}
void main(){
 gl_Position=vec4(2.0,2.0,2.0,1.0);
 gs_TEXCOORD0=)";v+=spatial?"vec4(0.0);gs_TEXCOORD1=vec4(0.0);\n":"vec2(0.0);\n";
 v+=R"( if(in_TEXCOORD1.w!=93.25) return;
 int slot=int(in_TEXCOORD1.z+0.5);if(slot<0||slot>2)return;
 mat4 model=objectMatrix();mat4 vp=viewProjection();
)";
 if(realCorners&&!spatial)v+=" vec4 world=model*vec4(in_POSITION0.xyz,1.0);\n gl_Position=vp*world;\n";
 else v+=R"( vec4 a=model*vec4(in_POSITION0.xyz,1.0),b=model*vec4(in_TEXCOORD2.xyz,1.0),c=model*vec4(in_TEXCOORD3.xyz,1.0);
 vec4 world=slot==0?a:(slot==1?b:c);
 gl_Position=vp*world;
)";
 if(spatial)v+=R"( vec4 ca=vp*a,cb=vp*b,cc=vp*c;
 vec2 pa=ca.xy/safeW(ca.w),pb=cb.xy/safeW(cb.w),pc=cc.xy/safeW(cc.w);
 vec2 ab=pb-pa,ac=pc-pa;
 float area=abs(ab.x*ac.y-ab.y*ac.x);
 vec3 heights=area/max(vec3(length(pc-pb),length(ac),length(ab)),vec3(1e-7));
 vec3 corner=slot==0?vec3(1,0,0):(slot==1?vec3(0,1,0):vec3(0,0,1));
 gs_TEXCOORD0=world;
 gs_TEXCOORD1=vec4(corner*heights*(800.0-_WireThickness)*gl_Position.w,1.0/safeW(gl_Position.w));
)";
 else v+="gs_TEXCOORD0=vec2(slot==1?1.0:0.0,slot==2?1.0:0.0);\n";
 v+="}\n";
 return {true,"#ifdef VERTEX\n"+v+"#endif\n#ifdef FRAGMENT\n"+f+"\n#endif\n",{}};
}
}
