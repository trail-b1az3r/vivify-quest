#pragma once
#include <string>
#include <string_view>
namespace Vivify::ClearWaterDepth {
// This shader's perspective depth reconstruction was compiled for reversed-Z
// Direct3D. GLES supplies its own projection matrices and _ZBufferParams.
// Match the complete known three chains atomically; leave other shaders and
// unrecognized variants unchanged. No changes to the projected grab UVs.
inline bool Repair(std::string_view shader,bool namedWater,std::string& glsl){
  if(shader!="Silent/Clear Water"||!namedWater||glsl.find("uniform vec4 _ZBufferParams;")==std::string::npos||
     glsl.find("uniform float _WaveReflectionDistortion;")==std::string::npos||glsl.find("texture(_CameraDepthTexture,")==std::string::npos)return false;
  for(int variant:{0,1,2}){
    bool stereo=variant==0;
    std::string scene=stereo?"r3.y":"r3.x",surface=stereo?"r3.x":"r2.w",eyeDepth=variant==1?"r3.y":"r3.z";
    std::string sample=stereo?"r5.x":"r3.x",clip=stereo?"r5.z":"r4.z";
    std::string projection=variant==0?"vivify_cb_UnityStereoGlobals[r0.x + 3].z":variant==1?"hlslcc_mtx4x4glstate_matrix_projection[3].z":"vivify_cb_UnityStereoGlobals[r3.y + 3].z";
    auto reconstruction=[&](std::string const& dest,std::string const& value){return
      "  "+dest+" = floatBitsToInt((intBitsToFloat("+value+") / "+projection+"));\n"+
      "  "+dest+" = floatBitsToInt((intBitsToFloat("+dest+") + vs_TEXCOORD4.x));\n"+
      "  "+dest+" = floatBitsToInt((1.0 / intBitsToFloat("+dest+")));\n";};
    auto a=reconstruction(scene,sample),b=reconstruction(surface,clip);
    auto c="  "+eyeDepth+" = floatBitsToInt((vs_TEXCOORD3.z / _ProjectionParams.y));\n"+
      "  "+eyeDepth+" = floatBitsToInt(((-intBitsToFloat("+eyeDepth+")) + 1.0));\n"+
      "  "+eyeDepth+" = floatBitsToInt((intBitsToFloat("+eyeDepth+") * _ProjectionParams.z));\n"+
      "  "+eyeDepth+" = floatBitsToInt(max(intBitsToFloat("+eyeDepth+"), 0.0));\n";
    auto unique=[&](std::string const& x){auto at=glsl.find(x);return at!=std::string::npos&&glsl.find(x,at+x.size())==std::string::npos;};
    if(!unique(a)||!unique(b)||!unique(c)||glsl.find(a)>=glsl.find(b)||glsl.find(b)>=glsl.find(c))continue;
    // Unity LinearEyeDepth(rawDepth) is valid with the current API's
    // _ZBufferParams. Perspective clip W is positive view-space depth.
    glsl.replace(glsl.find(a),a.size(),"  "+scene+" = floatBitsToInt((1.0 / (_ZBufferParams.z * intBitsToFloat("+sample+") + _ZBufferParams.w)));\n");
    glsl.replace(glsl.find(b),b.size(),"  "+surface+" = floatBitsToInt(vs_TEXCOORD3.w);\n");
    glsl.replace(glsl.find(c),c.size(),"  "+eyeDepth+" = floatBitsToInt(max(vs_TEXCOORD3.w, 0.0));\n");
    return true;
  }
  return false;
}
}
