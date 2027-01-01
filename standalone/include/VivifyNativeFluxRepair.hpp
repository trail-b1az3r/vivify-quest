#pragma once
#include <string>
#include <string_view>
#include <cstddef>
#include <regex>

namespace Vivify::NativeFluxRepair {
// This header is shared by the device bundle rewriter and the host tests.
inline constexpr unsigned Shadow=1u, Ripple=2u, Geometry=4u, RippleView=8u, RippleExact=16u, OutlineStereo=32u, RippleStable=64u, BlackHoleStereo=128u, OutlineGuard=256u, OutlineFast=512u, PortalHighlight=1024u, OutroFast=2048u, OutlinePlanarGuard=4096u, LibraryFloorStereo=8192u, GroundOutlineMask=16384u, NativeContracts=32768u;
// Keep cache recognition shared between runtime loading and geometry lowering.
inline bool FullOutroBundle(std::string_view path) {
  return path.ends_with(".r98f-outro-4083.vivify") || path.ends_with(".r103f-planar-8179.vivify") || path.ends_with(".r104f-floor-12275.vivify") || path.ends_with(".r105f-mask-28659.vivify");
}
inline size_t Replace(std::string& code, std::string_view old, std::string_view replacement, size_t start=0) {
  size_t count=0;
  if(old.empty()) return 0;
  while((start=code.find(old,start))!=std::string::npos) {
    code.replace(start,old.size(),replacement);start+=replacement.size();++count;
  }
  return count;
}
inline bool ShadowShader(std::string_view name) {
  return name=="PostProcessing/VolumetricFog" || name=="Podium/LitFloor" ||
         name=="Podium/ReflectiveShadow" || name=="Podium/DirtyShadow";
}
inline size_t RepairShadow(std::string& code) {
  // The authored GLES consumer already computes 1-sampledDepth before comparing
  // to a projected forward Z. Supply reversed depth just for _ShadowTex reads.
  // Do not touch the main _CameraDepthTexture or Unity shadow samplers.
  size_t count=0,start=0;
  while((start=code.find("texture(_ShadowTex, ",start))!=std::string::npos) {
    auto end=code.find(").x",start);
    if(end==std::string::npos || code.find('\n',start)<end) break;
    end+=3;
    auto sample=code.substr(start,end-start);
    auto replacement="(1.0 - "+sample+")";
    code.replace(start,end-start,replacement);start+=replacement.size();++count;
  }
  return count;
}
inline size_t RepairRipple(std::string& code) {
  // Asset material declares a 4 x 4 atlas in m_Floats, but the GLES program
  // consumes uint dimensions. Preserve valid uniforms; prevent undefined
  // integer/float divisions when the upload is zero or out of range.
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("uint _ColumnsX;",frag)==std::string::npos ||
     code.find("uint _RowsY;",frag)==std::string::npos || code.find("texture(_RippleTex,",frag)==std::string::npos) return 0;
  auto main=code.find("void main()",frag);
  auto brace=main==std::string::npos?main:code.find('{',main);
  if(brace==std::string::npos) return 0;
  size_t count=Replace(code,"_ColumnsX","vivifyColumns",brace);
  count+=Replace(code,"_RowsY","vivifyRows",brace);
  if(count!=6) return 0; // caller discards the edited copy on mismatch
  code.insert(brace+1,"\n    uint vivifyColumns = (_ColumnsX > 0u && _ColumnsX <= 256u) ? _ColumnsX : 4u;\n    uint vivifyRows = (_RowsY > 0u && _RowsY <= 256u) ? _RowsY : 4u;\n");
  return count;
}
// R94F: material-verified fixed atlas dimensions. The old range guard
// accepted wrong-but-valid integer values. Use the actual 4x4 layout and
// desktop-like high precision for the fragment's normal/noise arithmetic.
// This is an A/B candidate, not an assumption that texture bytes are bad.
inline size_t RepairRippleExact(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");if(frag==std::string::npos)return 0;
  size_t count=Replace(code,"uint vivifyColumns = (_ColumnsX > 0u && _ColumnsX <= 256u) ? _ColumnsX : 4u;","const uint vivifyColumns = 4u;",frag);
  count+=Replace(code,"uint vivifyRows = (_RowsY > 0u && _RowsY <= 256u) ? _RowsY : 4u;","const uint vivifyRows = 4u;",frag);
  if(count!=2)return 0;
  return count+Replace(code,"mediump ","highp ",frag);
}
inline constexpr const char* DepthOutlineHelpers() { return R"GLSL(
// vivify:r96f-depth-outline
highp vec3 vivifyViewPoint(highp ivec2 px, highp ivec2 size) {
    px=clamp(px,ivec2(0),size-ivec2(1));
    highp float raw=texelFetch(_CameraDepthTexture,ivec3(px,int(vs_BLENDINDICES0)),0).r;
    highp float d=1.0/max(abs(_ZBufferParams.z*raw+_ZBufferParams.w),0.000001);
    highp vec2 ndc=(vec2(px)+0.5)/vec2(size)*2.0-1.0;
    highp vec2 scale=max(abs(vivifyRayProjection.xy),vec2(0.001));
    return vec3((ndc+vivifyRayProjection.zw)*d/scale,d);
}
highp vec2 vivifyNormal(highp vec2 uv) {
    highp ivec2 size=textureSize(_CameraDepthTexture,0).xy;
    highp ivec2 px=clamp(ivec2(floor(uv*vec2(size))),ivec2(0),size-ivec2(1));
    highp vec3 c=vivifyViewPoint(px,size);
    highp vec3 l=c-vivifyViewPoint(px-ivec2(1,0),size), r=vivifyViewPoint(px+ivec2(1,0),size)-c;
    highp vec3 b=c-vivifyViewPoint(px-ivec2(0,1),size), t=vivifyViewPoint(px+ivec2(0,1),size)-c;
    // Choose the neighbor on the same surface where possible. Avoid the
    // zero tangent on clamped borders; orient all normals consistently.
    highp vec3 dx=(dot(l,l)>0.0 && (dot(r,r)==0.0 || abs(l.z)<abs(r.z)))?l:r;
    highp vec3 dy=(dot(b,b)>0.0 && (dot(t,t)==0.0 || abs(b.z)<abs(t.z)))?b:t;
    highp vec3 n=cross(dx,dy); highp float q=dot(n,n);
    n=q>1e-20?n*inversesqrt(q):vec3(0,0,1);
    if(n.z<0.0)n=-n;
    // Unity EncodeViewNormalStereo, inverse of the original decoder.
    return n.xy/(max(1.0+n.z,0.001)*3.55539989)+0.5;
}
)GLSL"; }
// R96F: Flux's scenery "wireframe" is a depth/normal outline blit, not
// geometry. Reconstruct view-space normals from the same eye's known depth
// instead of the native replacement-camera normals (potential mono/stale).
// Preserve the authored edge weights, color, noise, transition and mono path.
inline size_t RepairOutlineStereo(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("#extension GL_OVR_multiview2 : require")>=frag ||
     code.find("sampler2DArray _CameraDepthNormalsTexture;",frag)==std::string::npos ||
     code.find("sampler2DArray _CameraDepthTexture;",frag)==std::string::npos ||
     code.find("sampler2DArray _MainTex;",frag)==std::string::npos) return 0;
  std::string vertex=code.substr(0,frag), pixel=code.substr(frag);
  if(Replace(vertex,"flat out highp uint vs_BLENDINDICES0;","flat out highp uint vs_BLENDINDICES0;\nflat out highp vec4 vivifyRayProjection;")!=1 ||
     Replace(vertex,"vs_BLENDINDICES0 = gl_ViewID_OVR;","vs_BLENDINDICES0 = gl_ViewID_OVR;\n    vivifyRayProjection = vec4(hlslcc_mtx4x4unity_StereoMatrixP[u_xlati1].x, hlslcc_mtx4x4unity_StereoMatrixP[u_xlati1+1].y, hlslcc_mtx4x4unity_StereoMatrixP[u_xlati1+2].xy);")!=1 ||
     Replace(pixel,"flat in highp uint vs_BLENDINDICES0;","flat in highp uint vs_BLENDINDICES0;\nflat in highp vec4 vivifyRayProjection;")!=1) return 0;
  // Use the view ID carried by the original multiview vertex stage, not
  // the compiler's reused temporary-vector Z components.
  const std::regex normals(R"(texture\(_CameraDepthNormalsTexture, (u_xlat\d+)\.xyz\))");
  const std::regex depths(R"(texture\(_CameraDepthTexture, (u_xlat\d+)\.xyz\))");
  const std::regex colors(R"(texture\(_MainTex, (u_xlat\d+)\.xyz\))");
  auto count=[&](auto const& re){return std::distance(std::sregex_iterator(pixel.begin(),pixel.end(),re),std::sregex_iterator());};
  if(count(normals)!=8 || count(depths)!=9 || count(colors)!=1)return 0;
  pixel=std::regex_replace(pixel,normals,"vec4(vivifyNormal($1.xy),0.0,1.0)");
  pixel=std::regex_replace(pixel,depths,"texture(_CameraDepthTexture, vec3($1.xy,float(vs_BLENDINDICES0)))");
  pixel=std::regex_replace(pixel,colors,"texture(_MainTex, vec3($1.xy,float(vs_BLENDINDICES0)))");
  auto main=pixel.find("void main()");if(main==std::string::npos)return 0;
  pixel.insert(main, DepthOutlineHelpers());
  // Preserve the original sampler declarations/parameter blob and source
  // composition. Full precision avoids linear-depth quantization.
  Replace(pixel,"mediump ","highp ");
  Replace(vertex,"out mediump vec2 vs_TEXCOORD0;","out highp vec2 vs_TEXCOORD0;");
  code=vertex+pixel;return 18;
}
// R97F: sample only valid texels of the selected eye. Keep the existing
// R96 reconstruction, use actual depth dimensions for tap spacing and
// reject bloom-mask alpha as an independent outline source.
inline constexpr const char* GuardedDepthHelpers() { return R"GLSL(
// vivify:r97f-depth-guard
highp float vivifyDepth(highp vec2 uv) {
    highp ivec2 size=textureSize(_CameraDepthTexture,0).xy;
    highp ivec2 px=clamp(ivec2(floor(uv*vec2(size))),ivec2(0),size-ivec2(1));
    return texelFetch(_CameraDepthTexture,ivec3(px,int(vs_BLENDINDICES0)),0).r;
}
)GLSL"; }
inline size_t GuardOutlineStereo(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("vivify:r96f-depth-outline",frag)==std::string::npos)return 0;
  std::string pixel=code.substr(frag);
  std::regex taps(R"(texture\(_CameraDepthTexture, vec3\((u_xlat\d+)\.xy,float\(vs_BLENDINDICES0\)\)\)\.x)");
  if(std::distance(std::sregex_iterator(pixel.begin(),pixel.end(),taps),std::sregex_iterator())!=9)return 0;
  pixel=std::regex_replace(pixel,taps,"vivifyDepth($1.xy)");
  if(Replace(pixel,"_MainTex_TexelSize.xy","(1.0/vec2(textureSize(_CameraDepthTexture,0).xy))")!=3 ||
     Replace(pixel,"u_xlat16_7 = max(u_xlat16_1.w, u_xlat16_7);","// bloom-mask alpha must not generate a screen-space line")!=1 ||
     Replace(pixel,"u_xlat8.x = (-u_xlat8.x) * 0.0199999996 + 1.0;","u_xlat8.x = clamp((-u_xlat8.x) * 0.0199999996 + 1.0,0.0,1.0);")!=1)return 0;
  auto main=pixel.find("void main()");if(main==std::string::npos)return 0;
  pixel.insert(main,GuardedDepthHelpers());code=code.substr(0,frag)+pixel;return 14;
}
// R98F: nine shared depth samples, current eye only; retain authored transition.
inline size_t RepairOutlineFast(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("vivify:r97f-depth-guard",frag)==std::string::npos)return 0;
  std::string pixel=code.substr(frag);
  auto begin=pixel.find("    u_xlat0.xy = ",pixel.find("void main()"));
  auto end=pixel.find("    u_xlat0.x = u_xlat0.x + -0.5;",begin);
  if(begin==std::string::npos||end==std::string::npos)return 0;
  pixel.replace(begin,end-begin,R"GLSL(    // vivify:r98f-library-nine-tap
    highp ivec2 sz=textureSize(_CameraDepthTexture,0).xy;
    highp ivec2 p=clamp(ivec2(floor(vs_TEXCOORD0*vec2(sz))),ivec2(0),sz-1);
    highp int r=max(1,int(floor(abs(_Radius)+0.5)));
    highp vec3 c=vivifyViewPoint(p,sz);
    highp vec3 l=vivifyViewPoint(p+ivec2(-r,0),sz), rr=vivifyViewPoint(p+ivec2(r,0),sz);
    highp vec3 b=vivifyViewPoint(p+ivec2(0,-r),sz), t=vivifyViewPoint(p+ivec2(0,r),sz);
    highp vec3 bl=vivifyViewPoint(p+ivec2(-r,-r),sz), br=vivifyViewPoint(p+ivec2(r,-r),sz);
    highp vec3 tl=vivifyViewPoint(p+ivec2(-r,r),sz), tr=vivifyViewPoint(p+ivec2(r,r),sz);
    highp vec3 n0=vivifyFastNormal(c-l,c-b), n1=vivifyFastNormal(rr-c,t-c);
    highp vec3 n2=vivifyFastNormal(rr-c,c-b), n3=vivifyFastNormal(c-l,t-c);
    highp float nd=max(0.0,1.0-dot(n0,n1))+max(0.0,1.0-dot(n2,n3));
    highp float dd=abs(l.z-rr.z)+abs(b.z-t.z)+abs(bl.z-tr.z)+abs(br.z-tl.z);
    u_xlat0.x=dd*0.1+nd*2.0;
)GLSL");
  auto main=pixel.find("void main()");
  pixel.insert(main,R"GLSL(highp vec3 vivifyFastNormal(highp vec3 x,highp vec3 y){
    highp vec3 n=cross(x,y); highp float q=dot(n,n);
    n=q>1e-20?n*inversesqrt(q):vec3(0,0,1);
    return n.z<0.0?-n:n;
}
)GLSL");
  if(Replace(pixel,"    u_xlat5.xy = vs_TEXCOORD0.xy;\n    u_xlat16_1 = texture(_MainTex, vec3(u_xlat5.xy,float(vs_BLENDINDICES0)));","    u_xlat16_1 = texture(_MainTex, vec3(vs_TEXCOORD0.xy,float(vs_BLENDINDICES0)));")!=1 ||
     Replace(pixel,"    u_xlat5.xy = vs_TEXCOORD0.xy;\n    u_xlat8.x = vivifyDepth(u_xlat5.xy);\n    u_xlat8.x = _ZBufferParams.z * u_xlat8.x + _ZBufferParams.w;\n    u_xlat8.x = float(1.0) / u_xlat8.x;","    u_xlat8.x = c.z;")!=1 ||
     Replace(pixel,"u_xlat0.x = u_xlat0.x * u_xlat8.x + u_xlat16_7;","u_xlat0.x = u_xlat0.x * u_xlat8.x;")!=1)return 0;
  code=code.substr(0,frag)+pixel;return 5;
}
// R105F: use the existing scene alpha channel as a material identity mask.
// SandFog's authored color alpha and the map's fog alpha are both zero.
// Only the exact library instance receives the opt-in _Color.a=2 sentinel.
// Do not change RGB, geometry, depth writes, or non-opt-in shader output.
inline size_t MarkLibraryGround(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("uniform \tvec4 _Color;",frag)==std::string::npos)return 0;
  return Replace(code,"SV_Target0 = u_xlat0;","SV_Target0 = u_xlat0;\n    // vivify:r105f-terrain-alpha-mask\n    if (_Color.a > 1.5 && _Color.a < 2.5) SV_Target0.a = 113.0/255.0;",frag)==1 ? 1 : 0;
}
// The sole Outline material runs BeforeMainEffect. The input is the current
// stereo scene image, before the overlapping chromatic aberration pass.
// Suppress the outline only on tagged pixels; retain the authored transition
// and all nine original depth taps on everything else. Read alpha unfiltered
// (avoids mistaking interpolated alpha for the tag) from this eye only.
inline size_t MaskLibraryGroundOutline(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("vivify:r98f-library-nine-tap",frag)==std::string::npos)return 0;
  std::string pixel=code.substr(frag);
  auto at=pixel.find("    // vivify:r98f-library-nine-tap");
  if(at==std::string::npos)return 0;
  pixel.insert(at,R"GLSL(    // vivify:r105f-exclude-tagged-terrain
    highp ivec2 colorSize=textureSize(_MainTex,0).xy;
    highp ivec2 colorPx=clamp(ivec2(floor(vs_TEXCOORD0*vec2(colorSize))),ivec2(0),colorSize-ivec2(1));
    highp float groundTag=texelFetch(_MainTex,ivec3(colorPx,int(vs_BLENDINDICES0)),0).a;
    if (abs(groundTag-113.0/255.0)<0.0015) {
        highp vec4 scene=texture(_MainTex,vec3(vs_TEXCOORD0,float(vs_BLENDINDICES0)));
        scene.a=0.0;
        SV_Target0=_Color+_Transition*(scene-_Color);
        return;
    }
)GLSL");
  code=code.substr(0,frag)+pixel;return 1;
}
// R103F: reject false edges on a locally planar depth patch. Hardware
// projected (raw) depth is affine across a projected planar triangle; linear
// eye depth is not. Keep the R98 kernel, weights, noise and transitions for
// non-planar patches, and reuse the exact same nine texture fetches.
inline size_t GuardOutlinePlanar(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("vivify:r98f-library-nine-tap",frag)==std::string::npos)return 0;
  std::string pixel=code.substr(frag);
  auto main=pixel.find("void main()");
  auto helper=pixel.find("highp vec3 vivifyViewPoint(");
  auto tail=pixel.find("highp vec2 vivifyNormal(",helper);
  if(main==std::string::npos||helper==std::string::npos||tail==std::string::npos)return 0;
  // Copy the same reconstruction but retain raw depth in w; no extra fetch.
  auto rawHelper=pixel.substr(helper,tail-helper);
  if(Replace(rawHelper,"highp vec3 vivifyViewPoint(","highp vec4 vivifyViewPointRaw(")!=1 ||
     Replace(rawHelper,"return vec3((ndc+vivifyRayProjection.zw)*d/scale,d);","return vec4((ndc+vivifyRayProjection.zw)*d/scale,d,raw);")!=1)return 0;
  auto begin=pixel.find("    highp vec3 c=vivifyViewPoint(p,sz);",main);
  auto end=pixel.find("    highp vec3 n0=",begin);
  if(begin==std::string::npos||end==std::string::npos)return 0;
  auto taps=pixel.substr(begin,end-begin);
  if(Replace(taps,"highp vec3 ","highp vec4 ")!=5 || Replace(taps,"vivifyViewPoint(","vivifyViewPointRaw(")!=9)return 0;
  // Preserve all of the existing view-space vector arithmetic exactly.
  pixel.replace(begin,end-begin,taps+R"GLSL(    // vivify:r103f-planar-depth-guard
    highp float dx=(rr.w-l.w)*0.5, dy=(t.w-b.w)*0.5;
    highp float planeError=max(abs(l.w+dx-c.w),abs(rr.w-dx-c.w));
    planeError=max(planeError,max(abs(b.w+dy-c.w),abs(t.w-dy-c.w)));
    planeError=max(planeError,max(abs(bl.w+dx+dy-c.w),abs(br.w-dx+dy-c.w)));
    planeError=max(planeError,max(abs(tl.w+dx-dy-c.w),abs(tr.w-dx-dy-c.w)));
    // Interior only: clamped border taps do not form a regular grid.
    bool planar=all(greaterThanEqual(p,ivec2(r))) && all(lessThan(p,sz-ivec2(r))) && planeError<=0.0000005;
)GLSL");
  if(Replace(pixel,"vivifyFastNormal(c-l,c-b), n1=vivifyFastNormal(rr-c,t-c)","vivifyFastNormal(c.xyz-l.xyz,c.xyz-b.xyz), n1=vivifyFastNormal(rr.xyz-c.xyz,t.xyz-c.xyz)")!=1 ||
     Replace(pixel,"vivifyFastNormal(rr-c,c-b), n3=vivifyFastNormal(c-l,t-c)","vivifyFastNormal(rr.xyz-c.xyz,c.xyz-b.xyz), n3=vivifyFastNormal(c.xyz-l.xyz,t.xyz-c.xyz)")!=1 ||
     Replace(pixel,"u_xlat0.x=dd*0.1+nd*2.0;","u_xlat0.x=planar ? 0.0 : dd*0.1+nd*2.0;")!=1)return 0;
  pixel.insert(pixel.find("void main()"),rawHelper);
  code=code.substr(0,frag)+pixel;return 1;
}
// R104F: the actual PortalFloor material uses Library/ReflectiveFogPortal.
// Its stereo vertex stage already publishes ViewID, but the fragment's
// view-dependent Fresnel calculation reads the left eye unconditionally.
// Do not modify the mono variant, portal discard, fog, or outline kernel.
inline size_t RepairLibraryFloorStereo(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("#extension GL_OVR_multiview2 : require")>=frag ||
     code.find("flat out highp uint vs_BLENDINDICES0;")>=frag ||
     code.find("vs_BLENDINDICES0 = gl_ViewID_OVR;")>=frag)return 0;
  std::string pixel=code.substr(frag);
  if(pixel.find("flat in highp uint vs_BLENDINDICES0;")!=std::string::npos ||
     Replace(pixel,"in highp vec4 vs_TEXCOORD4;","in highp vec4 vs_TEXCOORD4;\nflat in highp uint vs_BLENDINDICES0;")!=1 ||
     Replace(pixel,"unity_StereoWorldSpaceCameraPos[0].xyz","unity_StereoWorldSpaceCameraPos[int(vs_BLENDINDICES0)].xyz")!=1)return 0;
  code=code.substr(0,frag)+pixel;return 2;
}
// Exact two Voronoi fields in the authored PortalPeek shader. Squared
// distances have the same ordering as their square roots. Normalize signed
// loop initializers and defer sqrt until after each complete 3x3 search.
inline size_t RepairPortalMath(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");if(frag==std::string::npos)return 0;
  std::string pixel=code.substr(frag);
  if(pixel.find("vivify:r132f-portal-distance")!=std::string::npos ||
     pixel.find("texelFetch(_AudioTexture, ivec2(0, 1), int(0)).x;")==std::string::npos ||
     pixel.find("u_xlat0.x = (-u_xlat13.x) + u_xlat1.x;")==std::string::npos ||
     pixel.find("u_xlat0.xy = _Time.yy * vec2(0.24000001, 0.200000003)")==std::string::npos) return 0;
  for(int i=1;i<=4;++i) {
    std::string name="u_xlati_loop_"+std::to_string(i);
    std::string suffix=" ; "+name+"<=1 ; "+name+"++)";
    std::string prefix="for(int "+name+" = ";
    size_t n=0;
    for(auto const* init:{"int(int(0xFFFFFFFFu))","int(0xFFFFFFFFu)","-1"}) {
      auto old=prefix+init+suffix;auto pos=pixel.find(old);
      if(pos!=std::string::npos){if(pixel.find(old,pos+old.size())!=std::string::npos)return 0;pixel.replace(pos,old.size(),prefix+"-1"+suffix);++n;break;}
    }
    if(n!=1)return 0;
  }
  if(Replace(pixel,"u_xlat1.y = float(8.0);","u_xlat1.y = float(64.0);")!=1 ||
     Replace(pixel,"u_xlat13.y = float(8.0);","u_xlat13.y = float(64.0);")!=1 ||
     Replace(pixel,"u_xlat2.x = sqrt(u_xlat2.x);","")!=2 ||
     Replace(pixel,"u_xlat0.x = (-u_xlat13.x) + u_xlat1.x;",
       "// vivify:r132f-portal-distance\n    u_xlat0.x = sqrt(u_xlat1.x) - sqrt(u_xlat13.x);")!=1)return 0;
  code=code.substr(0,frag)+pixel;return 1;
}
// Signed projection diagonals matter for render-to-texture Y flips. The old
// reconstructed view ray used abs() and lost that sign. Preserve nonzero
// signed scale and bound degenerate matrices without altering depth polarity.
inline size_t RepairSignedOutlineProjection(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");if(frag==std::string::npos ||
    code.find("vivify:r96f-depth-outline",frag)==std::string::npos)return 0;
  return Replace(code,"highp vec2 scale=max(abs(vivifyRayProjection.xy),vec2(0.001));",
    "// vivify:r132f-signed-depth-projection\n    highp vec2 scale=vec2(vivifyRayProjection.x<0.0?-1.0:1.0,vivifyRayProjection.y<0.0?-1.0:1.0)*max(abs(vivifyRayProjection.xy),vec2(0.001));",frag);
}
// Keep authored procedural animation visible if AudioLink band is silent.
inline size_t RepairPortalHighlight(std::string& code){
  auto frag=code.find("#ifdef FRAGMENT");if(frag==std::string::npos)return 0;
  if(code.find("_Highlight;",frag)==std::string::npos || code.find("texelFetch(_AudioTexture, ivec2(0, 1), int(0)).x;",frag)==std::string::npos)return 0;
  std::string pixel=code.substr(frag);
  if(Replace(pixel,"u_xlat0.x = u_xlat0.x * u_xlat12.x;","// vivify:r98f-portal-audio-floor\n    u_xlat0.x = clamp(u_xlat0.x * (u_xlat12.x > 0.65 ? min(u_xlat12.x,1.0) : 0.65) * 2.0,0.0,1.0);")!=1)return 0;
  Replace(pixel,"int(int(0xFFFFFFFFu))","-1");
  code=code.substr(0,frag)+pixel;return 1;
}
// The map has a single VolumetricFog material, used only in the final
// section. Recompute step size from the capped count, preserving integration
// distance and attenuation rather than truncating the ray.
inline size_t RepairOutroFog(std::string& code){
  auto frag=code.find("#ifdef FRAGMENT");if(frag==std::string::npos)return 0;
  if(code.find("uniform \tfloat _Quality;",frag)==std::string::npos)return 0;
  std::string pixel=code.substr(frag);
  std::regex quality(R"((u_xlatu\d+) = uint\(_Quality\);)");
  if(std::distance(std::sregex_iterator(pixel.begin(),pixel.end(),quality),std::sregex_iterator())!=1)return 0;
  pixel=std::regex_replace(pixel,quality,"$1 = uint(clamp(_Quality,1.0,16.0)); // vivify:r98f-outro-fog");
  code=code.substr(0,frag)+pixel;return 1;
}
// The black-hole surface has its OWN edge detector (not the library blit).
// Keep its world-space position, rim, noise and material parameters. Replace
// the eight depth-normal taps and use explicit current-eye depth for all
// nine depth taps. The captured image's RGB/alpha is not a geometry edge:
// suppress that contribution, avoiding a stale or mono GrabPass outline.
inline size_t RepairBlackHoleStereo(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos || code.find("#extension GL_OVR_multiview2 : require")>=frag ||
     code.find("sampler2DArray _CameraDepthNormalsTexture;",frag)==std::string::npos ||
     code.find("sampler2DArray _CameraDepthTexture;",frag)==std::string::npos ||
     code.find("sampler2DArray _BlackHoleGrabTex;",frag)==std::string::npos)return 0;
  std::string vertex=code.substr(0,frag),pixel=code.substr(frag);
  if(Replace(vertex,"flat out highp uint vs_BLENDINDICES0;","flat out highp uint vs_BLENDINDICES0;\nflat out highp vec4 vivifyRayProjection;")!=1 ||
     Replace(vertex,"vs_BLENDINDICES0 = gl_ViewID_OVR;","vs_BLENDINDICES0 = gl_ViewID_OVR;\n    vivifyRayProjection = vec4(hlslcc_mtx4x4unity_StereoMatrixP[u_xlati0].x, hlslcc_mtx4x4unity_StereoMatrixP[u_xlati0+1].y, hlslcc_mtx4x4unity_StereoMatrixP[u_xlati0+2].xy);")!=1 ||
     Replace(pixel,"flat in highp uint vs_BLENDINDICES0;","flat in highp uint vs_BLENDINDICES0;\nflat in highp vec4 vivifyRayProjection;")!=1)return 0;
  const std::regex normals(R"(texture\(_CameraDepthNormalsTexture, (u_xlat\d+)\.xyz\))"),depths(R"(texture\(_CameraDepthTexture, (u_xlat\d+)\.xyz\)\.x)");
  auto count=[&](auto const& re){return std::distance(std::sregex_iterator(pixel.begin(),pixel.end(),re),std::sregex_iterator());};
  if(count(normals)!=8||count(depths)!=9)return 0;
  pixel=std::regex_replace(pixel,normals,"vec4(vivifyNormal($1.xy),0.0,1.0)");
  pixel=std::regex_replace(pixel,depths,"vivifyDepth($1.xy)");
  if(Replace(pixel,"_BlackHoleGrabTex_TexelSize.xy","(1.0/vec2(textureSize(_CameraDepthTexture,0).xy))")!=3 ||
     Replace(pixel,"u_xlat16_1 = texture(_BlackHoleGrabTex, u_xlat0.xyz);","u_xlat16_1 = vec4(0.0); // capture-independent outline")!=1 ||
     Replace(pixel,"u_xlat0.xy = u_xlat0.xy * _BlackHoleGrabTex_TexelSize.zw;","u_xlat0.xy = u_xlat0.xy * vec2(textureSize(_CameraDepthTexture,0).xy);")!=1)return 0;
  auto main=pixel.find("void main()");if(main==std::string::npos)return 0;
  pixel.insert(main,std::string(DepthOutlineHelpers())+GuardedDepthHelpers());
  Replace(pixel,"mediump ","highp ");code=vertex+pixel;return 22;
}
// R96F: actual 4x4/1024px atlas and authored speed/bump verified by the
// caller. Rebuild only frame selection and sample; retain original random
// phase, global axis flips, normal channels, procedural mask and lighting.
inline size_t RepairRippleStable(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");if(frag==std::string::npos)return 0;
  constexpr std::string_view start="u_xlatu21 = vivifyRows * vivifyColumns;";
  constexpr std::string_view end="u_xlat16_20.xy = texture(_RippleTex, u_xlat20.xy).yw;";
  auto a=code.find(start,frag),b=code.find(end,frag);
  if(a==std::string::npos||b==std::string::npos||a>=b||code.find(end,b+end.size())!=std::string::npos||
     code.find("const uint vivifyColumns = 4u;",frag)==std::string::npos||code.find("const uint vivifyRows = 4u;",frag)==std::string::npos||
     code.find("u_xlat0.x = u_xlat0.x * _BumpScale;",frag)==std::string::npos)return 0;
  std::string copy=code;
  copy.replace(a,b+end.size()-a,R"GLSL(// vivify:r96f-ripple-atlas
    float vivifyFrame = floor(mod(_Time.y * 20.0 + 16.0 * u_xlat1.x, 16.0));
    vec2 vivifyCell = vec2(mod(vivifyFrame,4.0),mod(4.0-floor(vivifyFrame*0.25),4.0));
    // Keep the original atlas-wide random flips. Explicit wrapping prevents
    // a first-row coordinate outside [0,1] from clamping to a static border.
    vec2 vivifyLocal = clamp(fract(u_xlat10.yz),vec2(0.5/256.0),vec2(1.0-0.5/256.0));
    u_xlat20.xy = (vivifyCell + vivifyLocal)*0.25;
    u_xlat20.xy = vec2(u_xlat1.x>0.5?1.0-u_xlat20.x:u_xlat20.x,u_xlat1.y>0.5?1.0-u_xlat20.y:u_xlat20.y);
    u_xlat10.x = clamp(u_xlat10.x,0.0,1.0);
    u_xlat16_20.xy = textureLod(_RippleTex, u_xlat20.xy, 0.0).yw;)GLSL");
  if(Replace(copy,"u_xlat0.x = u_xlat0.x * _BumpScale;","u_xlat0.x = u_xlat0.x * 0.1;",frag)!=1)return 0;
  code=std::move(copy);return 2;
}
// Diagnostic-only: show the exact authored normal-map channels (red/green)
// and an independent time ramp (blue). Keep the original atlas coordinate
// calculation; do not mutate the asset or use this as a normal rendering fix.
inline size_t RepairRippleView(std::string& code) {
  auto frag=code.find("#ifdef FRAGMENT");
  if(frag==std::string::npos)return 0;
  std::string_view sample="u_xlat16_20.xy = texture(_RippleTex, u_xlat20.xy).yw;";
  if(code.find("vivify:r96f-ripple-atlas",frag)!=std::string::npos)sample="u_xlat16_20.xy = textureLod(_RippleTex, u_xlat20.xy, 0.0).yw;";
  constexpr std::string_view output="SV_Target0 = u_xlat0;";
  auto a=code.find(sample,frag),b=code.find(output,frag);
  if(a==std::string::npos||b==std::string::npos||a>=b||code.find(sample,a+sample.size())!=std::string::npos||code.find(output,b+output.size())!=std::string::npos)return 0;
  code.replace(b,output.size(),"SV_Target0 = vec4(vivifyRippleSample, fract(_Time.y * 0.5), 1.0);");
  code.insert(a+sample.size(),"\n    vec2 vivifyRippleSample = u_xlat16_20.xy;");
  return 1;
}
inline bool GeometryShader(std::string_view name) {
  return name=="Vilar/GeometryDissolve" || name=="Vilar/GeometryDissolveOutline";
}
inline size_t RepairGeometry(std::string& code) {
  auto v=code.find("#ifdef VERTEX"),g=code.find("#ifdef GEOMETRY"),f=code.find("#ifdef FRAGMENT");
  if(v==std::string::npos||g==std::string::npos||f==std::string::npos||!(v<f&&f<g) ||
     code.find("gl_ViewID_OVR")!=std::string::npos) return 0;
  std::string vertex=code.substr(v,f-v),frag=code.substr(f,g-f),geo=code.substr(g);
  auto main=geo.find("void main()");
  if(main==std::string::npos||geo.find("gs_BLENDINDICES0 = 0u;",main)==std::string::npos) return 0;
  size_t count=0;
  for(std::string_view m:{"hlslcc_mtx4x4unity_StereoMatrixVP","hlslcc_mtx4x4unity_StereoMatrixV","hlslcc_mtx4x4unity_StereoMatrixP","hlslcc_mtx4x4unity_StereoMatrixInvV","hlslcc_mtx4x4unity_StereoMatrixInvP","hlslcc_mtx4x4unity_StereoMatrixInvVP","hlslcc_mtx4x4unity_StereoCameraProjection","hlslcc_mtx4x4unity_StereoCameraInvProjection","hlslcc_mtx4x4unity_StereoWorldToCamera","hlslcc_mtx4x4unity_StereoCameraToWorld"}) {
    for(int i=0;i<4;i++) {
      auto old=std::string(m)+"["+std::to_string(i)+"]";
      auto repl=std::string(m)+"[4 * int(gl_ViewID_OVR) + "+std::to_string(i)+"]";
      count+=Replace(geo,old,repl,main);
    }
  }
  if(!count) return 0;
  count+=Replace(geo,"gs_BLENDINDICES0 = 0u;","gs_BLENDINDICES0 = gl_ViewID_OVR;",main);
  count+=Replace(geo,"unity_StereoWorldSpaceCameraPos[0]","unity_StereoWorldSpaceCameraPos[int(gl_ViewID_OVR)]",main);
  // Use matching view counts in both stages, and a consistent ES 3.20 version.
  // Runtime enables this path only with BOTH required extensions reported by
  // the active graphics context. Mono variants retain their original code.
  if(Replace(vertex,"#version 310 es\n","#version 320 es\n#extension GL_OVR_multiview2 : require\nlayout(num_views=2) in;\n")!=1 ||
     Replace(geo,"#version 310 es\n","#version 320 es\n#extension GL_OVR_multiview2 : require\n#extension GL_EXT_multiview_tessellation_geometry_shader : require\n")!=1 ||
     Replace(frag,"#version 310 es\n","#version 320 es\n")!=1) return 0;
  // Geometry extension directives must precede declarations.
  auto decl=geo.find("#define HLSLCC_ENABLE_UNIFORM_BUFFERS");
  if(decl==std::string::npos)return 0;
  geo.insert(decl,"layout(num_views=2) in;\n");
  code=code.substr(0,v)+vertex+frag+geo;
  return count;
}
}
