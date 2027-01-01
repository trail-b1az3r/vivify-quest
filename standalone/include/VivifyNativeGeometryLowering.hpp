#pragma once
// R94F: replay a bounded, independent-triangle geometry program in a normal
// multiview vertex stage. The mesh contains a packet for each output vertex.
#include <regex>
#include <map>
#include <vector>
#include <string>
#include <sstream>
#include <algorithm>
#include "VivifyNativeFluxRepair.hpp"
namespace Vivify::NativeGeometry {
inline constexpr char Marker[]="vivify:native-triangle-replay-r94f";
inline constexpr int Slots=12;
struct Result { bool ok=false; std::string source,why; };
inline std::string Token(std::string const& s,std::string const& a,std::string const& b){return std::regex_replace(s,std::regex("\\b"+a+"\\b"),b);}
inline bool Has(std::string const& s,std::string const& a){return std::regex_search(s,std::regex("\\b"+a+"\\b"));}
struct IO {std::string type,name,decl,dir; bool array=false;};
inline bool Interface(std::string const& line,IO& io){
 static const std::regex r(R"(^\s*(?:layout\s*\([^)]*\)\s*)?(?:flat\s+|smooth\s+|noperspective\s+)?(in|out)\s+(?:(?:highp|mediump|lowp)\s+)?(\w+)\s+(\w+)\s*(\[\s*3\s*\])?\s*;\s*$)");
 std::smatch m;if(!std::regex_match(line,m,r))return false;io={m[2],m[3],line,m[1],m[4].matched};return true;
}
inline std::string Stage(std::string const& src,std::string const& name,std::string const& next){auto p=src.find("#ifdef "+name+"\n");if(p==std::string::npos)return {};p+=name.size()+8;auto e=next.empty()?src.size():src.find("#ifdef "+next+"\n",p);if(e==std::string::npos)return {};auto b=src.substr(p,e-p);auto q=b.rfind("#endif");return q==std::string::npos?std::string{}:b.substr(0,q);}
inline bool Groups(std::string const& body){
 // Each emitted strip must be exactly three vertices in one lexical scope.
 // Reject loops and non-local exits inside a strip. Unused slots degenerate.
 static const std::regex t(R"(\b(?:EmitVertex|EndPrimitive)\s*\(\s*\)\s*;|[{}]|\b(?:for|while|do|switch|break|continue|return|discard|barrier|memoryBarrier|imageStore|atomic\w*)\b)");
 std::vector<size_t> stack,scope;unsigned n=0,groups=0;for(auto i=std::sregex_iterator(body.begin(),body.end(),t);i!=std::sregex_iterator();++i){auto s=i->str();if(s=="{")stack.push_back(i->position());else if(s=="}"){if(stack.empty())return false;stack.pop_back();}else if(s.starts_with("EmitVertex")){if(!n)scope=stack;if(stack!=scope||++n>3)return false;}else if(s.starts_with("EndPrimitive")){if(n!=3||stack!=scope)return false;n=0;++groups;}else if(s=="return"){if(n)return false;}else return false;}
 return stack.empty()&&!n&&groups>0&&groups<=5;
}
inline Result Lower(std::string const& src,bool stereo,bool fluxFast=false,bool fluxR99=false,bool fluxR100=false){
 auto fail=[](std::string s){return Result{false,{},std::move(s)};};
 auto v=Stage(src,"VERTEX","FRAGMENT"), f=Stage(src,"FRAGMENT","GEOMETRY"),g=Stage(src,"GEOMETRY","");
 if(v.empty()||f.empty()||g.empty())return fail("not linked V/F/G source");
 auto vm=v.find("void main()"),gm=g.find("void main()");if(vm==std::string::npos||gm==std::string::npos)return fail("main missing");
 auto vb=v.substr(vm),gb=g.substr(gm),vh=v.substr(0,vm),gh=g.substr(0,gm);
 if(!Groups(gb)||gh.find("layout(triangles) in;")==std::string::npos||gh.find("layout(triangle_strip) out;")==std::string::npos)return fail("not bounded independent triangle strips");
 std::smatch max; if(!std::regex_search(gh,max,std::regex(R"(layout\(max_vertices\s*=\s*(\d+)\) out;)"))||std::stoi(max[1])>Slots||std::stoi(max[1])%3)return fail("unsupported output count");
 std::map<std::string,IO> inputs,outs,gin,gout;
 std::string line,globals;std::istringstream vs(vh),gs(gh);
 // The native source vertex stage must be a simple corner producer. No
 // merging of unrelated uniform declarations or temporary shader state.
 while(std::getline(vs,line)){IO a;if(Interface(line,a)){if(a.array)return fail("vertex array");(a.dir=="in"?inputs:outs)[a.name]=a;}else if(line.find_first_not_of(" \t\r")==std::string::npos||line.starts_with("#version")){}else return fail("vertex header not simple");}
 while(std::getline(gs,line)){IO a;if(Interface(line,a)){if(a.dir=="in"){if(!a.array||!outs.contains(a.name)||outs[a.name].type!=a.type)return fail("varying mismatch");gin[a.name]=a;}else{if(a.array)return fail("output array");gout[a.name]=a;}}else if(line.starts_with("#version")||line=="layout(triangles) in;"||line=="layout(triangle_strip) out;"||line.starts_with("layout(max_vertices")){}else globals+=line+"\n";}
 globals=std::regex_replace(globals,std::regex(R"(#ifdef GL_(ARB|OES|EXT)_geometry_shader\n#extension GL_\w+_geometry_shader : enable\n#endif\n)"),"");
 if(globals.find("#extension")!=std::string::npos||Has(gb,"gl_Layer")||Has(gb,"gl_ViewportIndex")||Has(gb,"gl_PrimitiveID"))return fail("unsupported extension/builtin");
 std::map<std::string,std::pair<std::string,std::string>> supported={
 {"in_POSITION0",{"vec4","(corner==0?in_POSITION0:vec4(corner==1?in_TEXCOORD2.xyz:in_TEXCOORD3.xyz,1.0))"}},
 {"in_NORMAL0",{"vec3","(corner==0?in_NORMAL0:(corner==1?in_TEXCOORD4.xyz:in_TEXCOORD5.xyz))"}},
 {"in_TANGENT0",{"vec4","(corner==0?in_TANGENT0:(corner==1?in_TEXCOORD6:in_TEXCOORD7))"}},
 {"in_TEXCOORD0",{"vec2","(corner==0?in_TEXCOORD0.xy:(corner==1?in_TEXCOORD0.zw:in_TEXCOORD1.xy))"}}};
 std::string decl,load,save,emit,init;
 for(auto const& [name,a]:inputs){auto it=supported.find(name);std::string expr;
  if(it!=supported.end()&&it->second.first==a.type)expr=it->second.second;
  else if((name=="in_TEXCOORD1"||name=="in_TEXCOORD2")&&a.type=="vec2"){
   // Only discard secondary UVs if their sole assignment feeds a varying
   // which the original geometry body never consumes.
   std::regex pass("(\\w+)\\.xy\\s*=\\s*"+name+"\\.xy\\s*;");std::smatch m;
   if(!std::regex_search(vb,m,pass)||!outs.contains(m[1])||Has(gb,m[1])||Has(std::regex_replace(vb,pass,""),name))return fail("live secondary UV");expr="vec2(0.0)";
  }else return fail("unsupported input "+name);
  decl+="highp "+a.type+" vivify_input_"+name+";\n";load+="vivify_input_"+name+"="+expr+";\n";vb=Token(vb,name,"vivify_input_"+name);
 }
 for(auto const& [name,a]:outs){decl+="highp "+a.type+" vivify_vertex_"+name+";\n";vb=Token(vb,name,"vivify_vertex_"+name);if(gin.contains(name)){decl+="highp "+a.type+" vivify_corner_"+name+"[3];\n";save+="vivify_corner_"+name+"[corner]=vivify_vertex_"+name+";\n";gb=Token(gb,name,"vivify_corner_"+name);}}
 for(auto const& [name,a]:gout){decl+=a.decl+"\nhighp "+a.type+" vivify_output_"+name+";\n";gb=Token(gb,name,"vivify_output_"+name);emit+=name+"=vivify_output_"+name+";\n";init+=name+"="+a.type+"(0);\n";}
 vb=Token(vb,"gl_Position","vivify_vertex_position");vb=Token(vb,"main","vivify_vertex");
 gb=std::regex_replace(gb,std::regex(R"(gl_in\s*\[([^\]]+)\]\s*\.gl_Position)"),"vivify_corner_position[$1]");
 if(Has(gb,"gl_in"))return fail("unsupported gl_in");
 gb=Token(gb,"gl_Position","vivify_output_position");gb=Token(gb,"gl_PrimitiveIDIn","vivify_primitive");gb=Token(gb,"main","vivify_geometry");
 gb=std::regex_replace(gb,std::regex(R"(EmitVertex\s*\(\s*\)\s*;)"),"vivify_emit(); if(vivify_emitted>vivify_slot) return;");
 gb=std::regex_replace(gb,std::regex(R"(EndPrimitive\s*\(\s*\)\s*;)"),";");
 if(stereo){
  // Correct original geometry's left-eye-only accesses. Existing dynamic
  // stereo accesses remain intact; array declarations are not touched.
  gb=std::regex_replace(gb,std::regex(R"((hlslcc_mtx4x4unity_Stereo\w+)\[([0-3])\])"),"$1[4*int(gl_ViewID_OVR)+$2]");
  gb=std::regex_replace(gb,std::regex(R"(unity_StereoWorldSpaceCameraPos\[0\])"),"unity_StereoWorldSpaceCameraPos[int(gl_ViewID_OVR)]");
  gb=std::regex_replace(gb,std::regex(R"(vivify_output_gs_BLENDINDICES0\s*=\s*0u;)"),"vivify_output_gs_BLENDINDICES0=uint(gl_ViewID_OVR);");
 }
 // R98F: Flux-only. Prove the uncut branch emits exactly three vertices.
 // Insert a return after the authored predicate, so instanced and regular
 // variants use their own actual Cutout value. The original effect remains.
 std::string fast,early,compactCutout,compactFlag; bool compactProof=false;
 if(fluxFast){
   std::smatch m;
   const std::regex condition(R"((u_xlatb\d+) = [^;]*_Cutout<0\.00100000005;\s*(u_xlatb\d+) = _Debris==0;\s*\1 = \2 && \1;)");
   if(std::regex_search(gb,m,condition)){
     std::string flag=m[1];auto insertAt=static_cast<size_t>(m.position()+m.length());
     auto first=gb.find("if("+flag+"){",insertAt);
     if(first!=std::string::npos){
       auto brace=gb.find('{',first),end=brace+1;int depth=1;
       for(;end<gb.size()&&depth;++end){if(gb[end]=='{')++depth;else if(gb[end]=='}')--depth;}
       auto branch=gb.substr(brace,end-brace);size_t n=0,pos=0;
       while((pos=branch.find("vivify_emit();",pos))!=std::string::npos){++n;pos+=14;}
       // A top-level ordinary-vs-dissolved choice must follow; do not
       // authorize a shortcut if additional emits occur after the choice.
       auto alt=gb.find("else",end);auto altBrace=alt==std::string::npos?alt:gb.find('{',alt);
       if(!depth && n==3 && alt!=std::string::npos && gb.substr(end,alt-end).find_first_not_of(" \t\r\n")==std::string::npos && altBrace!=std::string::npos){
         auto tail=altBrace+1;int d=1;for(;tail<gb.size()&&d;++tail){if(gb[tail]=='{')++d;else if(gb[tail]=='}')--d;}
         if(!d && gb.find("vivify_emit();",tail)==std::string::npos){
           auto const matchedCutout=m[0].str(); auto const matchStart=static_cast<size_t>(m.position());
           gb.insert(insertAt,"\n    // vivify:r98f-uncut-slot-skip\n    if("+flag+" && vivify_slot>=3) return;");
           // Proven uncut branch has three slots. Move the uniform-only
           // rejection ahead of packet corner loads, retaining the R98 guard.
           if(fluxR99){
             std::string test;
             if(matchedCutout.find("= _Cutout<")!=std::string::npos)test="_Cutout";
             else if(matchedCutout.find("PropsArray[")!=std::string::npos && Has(globals,"unity_BaseInstanceID") &&
                     vb.find("uint(gl_InstanceID)")!=std::string::npos)
               test="PropsArray[unity_BaseInstanceID + int(gl_InstanceID)]._Cutout";
             if(!test.empty())early="// vivify:r99f-early-uncut\nif(vivify_slot>=3 && _Debris==0 && "+test+"<0.00100000005) return;\n";
             if(fluxR100 && !test.empty()) {
               // Exact ordinary branch proof above. The authored dissolve
               // branch is deliberately disabled for this low-cost variant.
               // Preserve the note's original geometry, color and direction;
               // keep fully hidden notes hidden using the original Cutout input.
               compactCutout=test; compactFlag=flag; compactProof=true;
               gb.replace(matchStart,matchedCutout.size(),matchedCutout+"\n    "+flag+" = true; // vivify:r100f-static-body\n");
             }
           }
         }
       }
     }
   }
   // Debris is cosmetic and separate from the playable note body. Reduce
   // the number of replayed source triangles, consistently across eyes and
   // passes. Keep all geometry for the uncut notes and animated dissolve.
   if(Has(globals,"_Debris"))fast="// vivify:r98f-debris-density\nif(_Debris!=0 && (vivify_primitive & 1)!=0) return;\n";
 }
 // R99F: guard the actual authored zero-length cut direction, without
 // altering valid directions. NaN can propagate to every emitted position.
 if(fluxR99 && fluxFast){
   const std::regex zeroDirection(R"((u_xlat\w*(?:\.[xyzw])?) = dot\([^;]*_CutoutTexOffset[^;]*\);\s*\1 = inversesqrt\(\1\);)");
   std::smatch direction;
   if(std::regex_search(gb,direction,zeroDirection)){
     auto text=direction.str(),var=direction[1].str();auto at=static_cast<size_t>(direction.position());
     auto needle="inversesqrt("+var+")";auto inner=text.find(needle);
     if(inner!=std::string::npos){gb.replace(at+inner,needle.size(),"inversesqrt(max("+var+",1e-12))");}
   }
   // This expensive 4-octave procedural effect belongs ONLY to Vilar's
   // note outline, not PostProcessing/Outline (the library). Keep the
   // animated base and second octave; compensate the amplitude sum.
   if(f.find("_WireframeSmoothing")!=std::string::npos && f.find("_WireframeThickness")!=std::string::npos &&
      f.find("u_xlati_loop_1<4")!=std::string::npos && f.find("u_xlat15.x = (-u_xlat45) + 1.0;")!=std::string::npos){
     NativeFluxRepair::Replace(f,"u_xlati_loop_1<4","u_xlati_loop_1<2 /* vivify:r99f-note-two-octave */");
     NativeFluxRepair::Replace(f,"u_xlat15.x = (-u_xlat45) + 1.0;","u_xlat15.x = (-u_xlat45*1.25) + 1.0;");
     NativeFluxRepair::Replace(f,"_ScreenParams.x / _ScreenParams.y","max(_ScreenParams.x,1.0) / max(_ScreenParams.y,1.0)");
     NativeFluxRepair::Replace(f,"vec3(1.0, 1.0, 1.0) / u_xlat1.xyz","vec3(1.0) / max(abs(u_xlat1.xyz),vec3(1e-7))");
   }
 }
 if(fluxR100){
   if(!compactProof || compactCutout.empty() || !Has(globals,"_Debris")) return fail("R100 compact ordinary triangle proof failed");
   // R102F: remove both unreachable authored dissolve blocks from the
   // source, rather than relying on driver constant propagation. Keep the
   // exact chosen ordinary branch and its setup. Refuse an unfamiliar shape.
   auto pruneChoice=[&](std::string const& predicate,bool takeFirst){
     auto begin=gb.find("if("+predicate+"){");
     if(begin==std::string::npos || gb.find("if("+predicate+"){",begin+1)!=std::string::npos)return false;
     auto close=[&](size_t open){int depth=1;auto p=open+1;for(;p<gb.size()&&depth;++p){if(gb[p]=='{')++depth;else if(gb[p]=='}')--depth;}return depth?std::string::npos:p;};
     auto open=gb.find('{',begin),end=close(open);
     if(end==std::string::npos)return false;
     auto alt=gb.find_first_not_of(" \t\r\n",end);
     if(alt==std::string::npos || gb.compare(alt,4,"else")!=0)return false;
     auto other=gb.find_first_not_of(" \t\r\n",alt+4);
     if(other==std::string::npos || gb[other]!='{')return false;
     auto tail=close(other);if(tail==std::string::npos)return false;
     auto chosen=takeFirst?gb.substr(open,end-open):gb.substr(other,tail-other);
     gb.replace(begin,tail-begin,"/* vivify:r102f-static-branch */ "+chosen);
     return true;
   };
   if(!pruneChoice("!"+compactFlag,false)||!pruneChoice(compactFlag,true)||Has(gb,"_Time"))
     return fail("R102 compact dissolve branch proof failed");
   fast="// vivify:r100f-compact-3slots\nif(_Debris!=0 || vivify_slot>=3 || "+compactCutout+">=0.999) return;\n";
   early.clear();
   // Strip the entire screen-coordinate procedural noise block only in the
   // four known note-outline fragments. Preserve the derivative wireframe
   // mask and authored color/alpha path. Removes resolution-ratio dependency.
   if(f.find("vivify:r99f-note-two-octave")!=std::string::npos){
     auto begin=f.find("    u_xlat1.yz = gs_TEXCOORD11.xy / gs_TEXCOORD11.ww;");
     auto end=f.find("    u_xlat30 = u_xlat15.x * u_xlat15.x;",begin);
     if(begin==std::string::npos || end==std::string::npos) return fail("R100 note noise block changed");
     f.replace(begin,end-begin,"    u_xlat15.x = 0.85; // vivify:r100f-static-note-glow\n");
   }
 }
 // Retain original material parameter bindings and the native packet ABI.
 std::string out="#ifdef VERTEX\n#version 320 es\n";
 if(stereo)out+="#extension GL_OVR_multiview2 : require\nlayout(num_views=2) in;\n";
 out+="// "+std::string(Marker)+"\nprecision highp float;\nprecision highp int;\nin highp vec4 in_POSITION0;\nin highp vec3 in_NORMAL0;\nin highp vec4 in_TANGENT0;\n";
 for(int i=0;i<8;i++)out+="in highp vec4 in_TEXCOORD"+std::to_string(i)+";\n";
 out+=globals+decl+"highp vec4 vivify_vertex_position,vivify_output_position,vivify_corner_position[3];\nint vivify_slot,vivify_emitted,vivify_primitive;\n";
 out+="void vivify_emit(){ if(vivify_emitted==vivify_slot){gl_Position=vivify_output_position;\n"+emit+"} ++vivify_emitted;}\n"+vb+"\n"+gb+"\nvoid main(){gl_Position=vec4(2.0,2.0,2.0,1.0);\n"+init+"if(in_TEXCOORD1.w!=93.25) return;\nvivify_slot=int(in_TEXCOORD1.z+0.5);vivify_primitive=int(in_TEXCOORD2.w+0.5);vivify_emitted=0;\n"+fast+early+"for(int corner=0;corner<3;++corner){\n"+load+"vivify_vertex();vivify_corner_position[corner]=vivify_vertex_position;\n"+save+"}\nvivify_geometry();\n}\n#endif\n#ifdef FRAGMENT\n";
 f=std::regex_replace(f,std::regex(R"(#version 310 es)"),"#version 320 es");out+=f+"\n#endif\n";
 return {true,std::move(out),{}};
}
}
