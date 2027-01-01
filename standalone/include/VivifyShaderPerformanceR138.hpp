#pragma once
// R138F: late, fail-closed optimization of generated, linked GLES VS/FS.
// This pass deliberately does NOT change DXBC's typeless register ABI.
#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Vivify::ShaderPerformanceR138 {
struct Edit { size_t begin, end; std::string text; };
inline bool ApplyEdits(std::string& s, std::vector<Edit> edits) {
  std::sort(edits.begin(),edits.end(),[](auto const& a,auto const& b){return a.begin>b.begin;});
  size_t end=s.size();
  for(auto const& e:edits){if(e.begin>e.end||e.end>end)return false;end=e.begin;}
  if(edits.empty())return true;
  // Rebuild once instead of shifting the suffix for every edit. Reversing
  // the validated descending order preserves same-offset insertion ordering.
  size_t size=s.size();
  for(auto const& e:edits){size-=e.end-e.begin;if(e.text.size()>s.max_size()-size)return false;size+=e.text.size();}
  std::string rebuilt;rebuilt.reserve(size);
  size_t cursor=0;
  for(auto it=edits.rbegin();it!=edits.rend();++it){
    rebuilt.append(s,cursor,it->begin-cursor);rebuilt.append(it->text);cursor=it->end;
  }
  rebuilt.append(s,cursor,s.size()-cursor);s.swap(rebuilt);
  return true;
}
struct Token { size_t begin,end; std::string_view text; };
inline bool Word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c=='_'; }
inline std::vector<Token> Tokens(std::string_view s,size_t a,size_t b) {
  std::vector<Token> out;
  for(size_t i=a;i<b;){
    if(std::isspace(static_cast<unsigned char>(s[i]))){++i;continue;}
    size_t j=i+1;if(Word(s[i]))while(j<b&&Word(s[j]))++j;
    out.push_back({i,j,s.substr(i,j-i)});i=j;
  }return out;
}
inline bool Temp(std::string_view n){return n.size()>1&&n[0]=='r'&&std::all_of(n.begin()+1,n.end(),[](char c){return c>='0'&&c<='9';});}
inline int Lane(char c){auto i=std::string_view("xyzw").find(c);return i==std::string_view::npos?-1:static_cast<int>(i);}
inline bool Swizzle(std::string_view s){return !s.empty()&&s.size()<=4&&std::all_of(s.begin(),s.end(),[](char c){return Lane(c)>=0;});}
inline bool PlainStage(std::string_view s){
  // Only the converter's constant instance-array size preamble is allowed
  // in addition to version/extension directives. No general macro expansion.
  constexpr std::string_view instancePreamble = "#ifndef UNITY_RUNTIME_INSTANCING_ARRAY_SIZE\n#define UNITY_RUNTIME_INSTANCING_ARRAY_SIZE 2\n#endif";
  for(size_t i=s.find('#');i!=s.npos;i=s.find('#',i+1)){
    if(s.substr(i).starts_with(instancePreamble)){i+=instancePreamble.size()-1;continue;}
    if(!s.substr(i).starts_with("#version ")&&!s.substr(i).starts_with("#extension "))return false;
  }return true;
}
struct Body {size_t open,close,ret;};
inline bool StraightBody(std::string_view s,Body& b,bool instanceBody=false){
  if(!PlainStage(s))return false;
  std::string_view signature=instanceBody?"void vivify_instance_main() {":"void main() {";
  auto m=s.find(signature);if(m==s.npos||s.find(signature,m+1)!=s.npos)return false;
  b.open=m+signature.size()-1;b.close=s.find('}',b.open+1);if(b.close==s.npos)return false;
  if(!instanceBody){if(s.find_first_not_of(" \t\r\n",b.close+1)!=s.npos)return false;}
  else {
    // Exact R126/R128 wrapper. It owns the instance varying; only its
    // callee's local temporary lifetimes may change.
    auto suffix=s.substr(b.close+1);
    auto wrapper=suffix.find("void main() {");if(wrapper==suffix.npos)return false;
    if(suffix.substr(0,wrapper).find_first_not_of(" \t\r\n")!=suffix.npos)return false;
    auto tail=Tokens(suffix,wrapper,suffix.size());
    std::string normalized;for(auto const& t:tail)normalized+=t.text;
    if(normalized!="voidmain(){vivify_instance_register=vec4(0.0);vivify_instance_main();vs_SV_InstanceID0=floatBitsToUint(vivify_instance_register);}"&&
       normalized!="voidmain(){vivify_instance_register=uintBitsToFloat(vs_SV_InstanceID0);vivify_instance_main();}")return false;
  }
  auto body=s.substr(b.open+1,b.close-b.open-1);
  if(body.find_first_of("{}#\\\"")!=body.npos||body.find("//")!=body.npos||body.find("/*")!=body.npos)return false;
  b.ret=b.close;
  for(auto const& t:Tokens(s,b.open+1,b.close)){
    if(t.text=="if"||t.text=="else"||t.text=="for"||t.text=="while"||t.text=="do"||t.text=="switch"||t.text=="discard"||t.text=="break"||t.text=="continue")return false;
    if(t.text=="return"){
      if(b.ret!=b.close||s.substr(t.begin,b.close-t.begin).find_first_not_of(" \t\r\n",7)!=s.npos||!s.substr(t.begin).starts_with("return;"))return false;
      b.ret=t.begin;
    }
  }return true;
}
struct Definition {int parent;bool unsafe=false,used=false;};
inline int Root(std::vector<Definition>& d,int i){while(d[i].parent!=i){d[i].parent=d[d[i].parent].parent;i=d[i].parent;}return i;}
inline void Join(std::vector<Definition>& d,int a,int b){a=Root(d,a);b=Root(d,b);if(a==b)return;d[b].parent=a;d[a].unsafe|=d[b].unsafe;d[a].used|=d[b].used;}
struct PendingEdit {int def;Edit edit;};
inline bool ReadOnlyCall(std::string_view n){
  // Only GLSL expressions with no out/inout operands. Unknown helpers and
  // extended multiply/carry/atomic operations leave the entire stage alone.
  static const std::set<std::string_view> names={"floatBitsToInt","intBitsToFloat","floatBitsToUint","uintBitsToFloat","float","int","uint","bool","vec2","vec3","vec4","ivec2","ivec3","ivec4","uvec2","uvec3","uvec4","bvec2","bvec3","bvec4","mat2","mat3","mat4","abs","sign","floor","trunc","round","roundEven","ceil","fract","mod","min","max","clamp","mix","step","smoothstep","isnan","isinf","radians","degrees","sin","cos","tan","asin","acos","atan","sinh","cosh","tanh","asinh","acosh","atanh","pow","exp","log","exp2","log2","sqrt","inversesqrt","length","distance","dot","cross","normalize","faceforward","reflect","refract","matrixCompMult","outerProduct","transpose","determinant","inverse","lessThan","lessThanEqual","greaterThan","greaterThanEqual","equal","notEqual","any","all","not","texture","textureProj","textureLod","textureOffset","texelFetch","texelFetchOffset","textureProjOffset","textureLodOffset","textureProjLod","textureProjLodOffset","textureGrad","textureGradOffset","textureProjGrad","textureProjGradOffset","textureSize","textureGather","textureGatherOffset","textureGatherOffsets","dFdx","dFdy","fwidth","bitCount","bitfieldReverse","bitfieldExtract","bitfieldInsert","findLSB","findMSB","packHalf2x16","unpackHalf2x16","packUnorm2x16","unpackUnorm2x16","packSnorm2x16","unpackSnorm2x16","packUnorm4x8","unpackUnorm4x8","packSnorm4x8","unpackSnorm4x8"};
  return names.contains(n);
}
inline size_t OptimizeFloatLifetimes(std::string& s, bool preserveLiveOut=false){
  Body b;bool const instance=s.find("void vivify_instance_main() {")!=s.npos;
  if(s.find("vivify_fp_")!=s.npos||!StraightBody(s,b,instance))return 0;
  std::map<std::string_view,std::array<int,4>> last;
  std::vector<Definition> defs;std::vector<PendingEdit> edits;
  std::map<int,std::string> writes;
  // One generated assignment/declaration per line, no control flow or aliasing.
  for(size_t at=b.open+1;at<b.ret;){
    auto e=s.find('\n',at);if(e==s.npos||e>b.ret)e=b.ret;
    auto t=Tokens(s,at,e);at=e+1;if(t.empty())continue;
    if(t.back().text!=";")return 0;
    if(t[0].text=="ivec4"&&t.size()>=3&&Temp(t[1].text)){
      for(size_t i=1;i<t.size()-1;i+=2){if(!Temp(t[i].text)||last.contains(t[i].text)||i+1>=t.size()||(t[i+1].text!=","&&t[i+1].text!=";"))return 0;last[t[i].text]={-1,-1,-1,-1};}continue;
    }
    size_t eq=t.size();int par=0,br=0;
    for(size_t i=0;i<t.size();++i){auto n=t[i].text;
      if(n=="(" )++par;else if(n==")")--par;else if(n=="[")++br;else if(n=="]")--br;
      else if(n=="="&&par==0&&br==0){eq=i;break;}
      else if(n==";")return 0;
    }
    if(eq==t.size()||eq==0)return 0;
    bool tempDest=Temp(t[0].text);std::string_view destMask;
    if(tempDest){if(eq!=3||t[1].text!="."||!Swizzle(t[2].text)||!last.contains(t[0].text))return 0;destMask=t[2].text;}
    // Any temp mention on another lhs could be an array index or alias; skip.
    else for(size_t i=0;i<eq;++i)if(Temp(t[i].text))return 0;
    for(size_t i=eq+1;i+1<t.size();++i){
      if(t[i+1].text=="("&&Word(t[i].text.front())&&!ReadOnlyCall(t[i].text))return 0;
      if((t[i].text=="+"||t[i].text=="-")&&t[i].text==t[i+1].text)return 0;
      if(t[i].text==";"||t[i].text=="="&&(i+1<t.size()&&t[i+1].text!="="&&t[i-1].text!="="&&t[i-1].text!="!"&&t[i-1].text!="<"&&t[i-1].text!=">"))return 0;
      if(!Temp(t[i].text))continue;
      if(!last.contains(t[i].text)||i+2>=t.size()||t[i+1].text!="."||!Swizzle(t[i+2].text))return 0;
      std::vector<int> reaching;bool missing=false;
      for(char c:t[i+2].text){int id=last[t[i].text][Lane(c)];if(id<0)missing=true;else reaching.push_back(id);}
      bool const floatRead=i>=2&&t[i-2].text=="intBitsToFloat"&&t[i-1].text=="("&&i+3<t.size()&&t[i+3].text==")";
      if(floatRead&&!missing&&!reaching.empty()){
        int id=reaching.front();for(int x:reaching)Join(defs,id,x);defs[Root(defs,id)].used=true;
        edits.push_back({id,{t[i-2].begin,t[i].begin,"("}});
        edits.push_back({id,{t[i].begin,t[i].end,"vivify_fp_"+std::string(t[i].text)}});
      }else for(int id:reaching)defs[Root(defs,id)].unsafe=true;
      i+=2;
    }
    if(tempDest){
      int id=-1;
      if(eq+3<t.size()&&t[eq+1].text=="floatBitsToInt"&&t[eq+2].text=="("&&t[t.size()-2].text==")"){
        int depth=0;bool outer=true;for(size_t i=eq+2;i<t.size()-1;++i){if(t[i].text=="(")++depth;else if(t[i].text==")"&&--depth==0&&i!=t.size()-2)outer=false;}
        if(outer&&depth==0){id=static_cast<int>(defs.size());defs.push_back({id});writes[id]=std::string(t[0].text);
          edits.push_back({id,{t[0].begin,t[0].end,"vivify_fp_"+std::string(t[0].text)}});
          edits.push_back({id,{t[eq+1].begin,t[eq+1].end,""}});
        }
      }
      for(char c:destMask)last[t[0].text][Lane(c)]=id;
    }
  }
  std::vector<Edit> selected;std::set<std::string> vars;size_t count=0;
  auto good=[&](int i){auto const& d=defs[Root(defs,i)];return d.used&&!d.unsafe;};
  for(auto const& [id,name]:writes)if(good(id)){vars.insert(name);++count;}
  if(!count)return 0;
  for(auto& e:edits)if(good(e.def))selected.push_back(std::move(e.edit));
  std::string decl="\n";for(auto const& n:vars)decl+="  highp vec4 vivify_fp_"+n+";\n";
  // R139: when a straight block has successors, materialize exactly the
  // optimized reaching definitions at its boundary. Raw bits remain the
  // cross-block ABI; no integer or loop-carried type inference is needed.
  if(preserveLiveOut){
    std::string flush;
    for(auto const& [name,lanes]:last){
      std::string mask;
      for(int lane=0;lane<4;++lane)if(lanes[lane]>=0&&good(lanes[lane]))mask+="xyzw"[lane];
      if(!mask.empty())flush+=std::string(name)+"."+mask+" = floatBitsToInt(vivify_fp_"+std::string(name)+"."+mask+");\n  ";
    }
    if(!flush.empty())selected.push_back({b.ret,b.ret,flush});
  }
  selected.push_back({b.open+1,b.open+1,decl});return ApplyEdits(s,std::move(selected))?count:0;
}
// Turn only the exact, bounded signed-integer DXBC loop idiom into a GLSL
// induction loop. Preserve the comparison register's final value and the
// counter's post-loop value. This does not unroll, change the trip count, or
// optimize a float counter (the latter may have NaN/rounding behavior).
inline size_t CanonicalizeIntegerLoops(std::string& s){
  if(!PlainStage(s)||s.find("//")!=s.npos||s.find("/*")!=s.npos||s.find("vivify_instance_main")!=s.npos)return 0;
  static const std::regex header(R"(^([ \t]*)while \(true\) \{\n[ \t]*(r[0-9]+\.[xyzw]) = \((-?[0-9]+) < (r[0-9]+\.[xyzw])\) \? -1 : 0;\n[ \t]*if \((r[0-9]+\.[xyzw]) != 0\) break;\n)",std::regex::multiline);
  std::vector<Edit> edits;size_t count=0;
  for(std::sregex_iterator it(s.begin(),s.end(),header),end;it!=end;++it){
    auto const& m=*it;auto flag=m[2].str(),bound=m[3].str(),counter=m[4].str();
    if(flag!=m[5].str()||flag==counter||bound.size()>8)continue; // excludes integer overflow bound
    size_t bodyStart=m.position()+m.length(),at=bodyStart,close=s.npos;int nesting=1;
    bool ok=true;
    for(;at<s.size();++at){if(s[at]=='{')++nesting;else if(s[at]=='}'&&--nesting==0){close=at;break;}}
    if(close==s.npos)continue;
    auto closeLine=s.rfind('\n',close);if(closeLine==s.npos||closeLine<bodyStart)continue;
    auto previous=s.rfind('\n',closeLine-1);if(previous==s.npos||previous+1<bodyStart)continue;
    auto tail=s.substr(previous+1,closeLine-previous-1);
    auto pos=tail.find_first_not_of(" \t");if(pos==s.npos||tail.substr(pos)!=counter+" = "+counter+" + 1;")continue;
    // Do not move an update across any other statement. All writes to the
    // counter lane in the body are rejected, including a wider swizzle.
    auto tok=Tokens(s,bodyStart,previous+1);auto reg=counter.substr(0,counter.size()-2);char lane=counter.back();
    int level=0;
    for(size_t i=0;i<tok.size();++i){auto n=tok[i].text;
      if(n=="{"){
        // A break in an if/switch block would still exit THIS loop. Only
        // known nested loops may own their own break statements.
        if(i<4||tok[i-4].text!="while"||tok[i-3].text!="("||tok[i-2].text!="true"||tok[i-1].text!=")"){ok=false;break;}
        ++level;
      }else if(n=="}")--level;
      if(n=="return"||n=="discard"||n=="continue"||n=="switch"||(n=="break"&&level==0)){ok=false;break;}
      if(i+1<tok.size()&&tok[i+1].text=="("&&Word(n.front())&&n!="if"&&n!="while"&&!ReadOnlyCall(n)){ok=false;break;}
      if(n!=reg)continue;
      if(i+2>=tok.size()||tok[i+1].text!="."||!Swizzle(tok[i+2].text)){ok=false;break;}
      if(tok[i+2].text.find(lane)==s.npos)continue;
      // The generated format has simple assignments only. A compound write
      // or increment is rejected too, even if it is in a nested loop.
      if(i+3<tok.size()&&(tok[i+3].text=="="||tok[i+3].text=="+"||tok[i+3].text=="-"||tok[i+3].text=="*"||tok[i+3].text=="/"||tok[i+3].text=="&"||tok[i+3].text=="|"||tok[i+3].text=="^"||tok[i+3].text=="%"||tok[i+3].text=="<"||tok[i+3].text==">")){
        auto n3=tok[i+3].text,n4=i+4<tok.size()?tok[i+4].text:std::string_view{};
        if((n3=="="&&n4!="=")||(n3!="="&&(n4=="="||n4==n3))){ok=false;break;}
      }
      if(i>=2&&((tok[i-1].text=="+"&&tok[i-2].text=="+")||(tok[i-1].text=="-"&&tok[i-2].text=="-"))){ok=false;break;}
    }
    if(!ok||level)continue;
    auto indent=m[1].str();
    edits.push_back({static_cast<size_t>(m.position()),bodyStart,indent+"for (; "+counter+" <= "+bound+"; "+counter+" = "+counter+" + 1) {\n"+indent+"  "+flag+" = 0;\n"});
    edits.push_back({previous+1,closeLine+1,""});
    edits.push_back({close+1,close+1,"\n"+indent+flag+" = -1;"});++count;
  }
  return count&&ApplyEdits(s,std::move(edits))?count:0;
}
// R139: optimize the generated structured while/break form used by costly
// procedural fragment shaders. Each region is independent: raw register bits
// enter and leave it, including at a loop test or backedge. Unknown control
// flow, macros, helpers with aliases, and instance wrappers are left intact.
inline size_t OptimizeLoopBlocks(std::string& s, bool structured=false){
  if(!PlainStage(s)||s.find("vivify_fp_")!=s.npos||s.find("vivify_instance_main")!=s.npos||
     s.find("//")!=s.npos||s.find("/*")!=s.npos)return 0;
  constexpr std::string_view sig="void main() {";
  auto m=s.find(sig);if(m==s.npos||s.find(sig,m+1)!=s.npos)return 0;
  auto open=m+sig.size(),close=s.rfind('}');
  if(close==s.npos||close<=open||s.find_first_not_of(" \t\r\n",close+1)!=s.npos)return 0;
  if(s.find("while (true) {",open)==s.npos&&s.find("for (; r",open)==s.npos)return 0;
  std::string temps;std::string result;size_t count=0,region=0;int depth=0;bool bodyStarted=false,returned=false;
  std::string block;
  auto flush=[&](bool liveOut){
    if(block.empty())return;
    // Synthetic straight-line region uses the exact enclosing register
    // declarations for analysis only. The output keeps the real outer bank.
    std::string synthetic="void main() {\n"+temps+block+"  return;\n}\n";
    auto n=OptimizeFloatLifetimes(synthetic,liveOut);
    if(!n){result+=block;block.clear();return;}
    auto a=synthetic.find('{')+1,b=synthetic.rfind("return;");
    auto decl=synthetic.find(temps,a);
    if(decl==s.npos||b==s.npos||decl+temps.size()>b){result+=block;block.clear();return;}
    synthetic.erase(decl,temps.size());b-=temps.size();
    // Keep original lexical scope (a generated local can be used after a
    // loop). Give each new floating bank a unique name instead of bracing.
    auto body=synthetic.substr(a,b-a);
    std::string prefix="vivify_fp_b"+std::to_string(region++)+"_";
    for(size_t p=body.find("vivify_fp_");p!=body.npos;p=body.find("vivify_fp_",p+prefix.size()))
      body.replace(p,10,prefix);
    result+="  // vivify:r139-float-block\n"+body+"\n";
    count+=n;block.clear();
  };
  for(size_t at=open;at<close;){
    auto e=s.find('\n',at);if(e==s.npos||e>=close)e=close;else ++e;
    auto line=s.substr(at,e-at);at=e;
    auto first=line.find_first_not_of(" \t\r\n"),last=line.find_last_not_of(" \t\r\n");
    if(first==s.npos){if(bodyStarted)block+=line;else result+=line;continue;}
    auto t=line.substr(first,last-first+1);
    if(returned)return 0;
    if(!bodyStarted&&t.starts_with("ivec4 r")){
      auto tok=Tokens(t,0,t.size());if(tok.size()<3||tok.back().text!=";")return 0;
      for(size_t i=1;i<tok.size()-1;i+=2)if(!Temp(tok[i].text)||(tok[i+1].text!=","&&tok[i+1].text!=";"))return 0;
      temps+=line;result+=line;continue;
    }
    if(temps.empty())return 0;
    bodyStarted=true;
    static const std::regex canonical(R"(^for \(; (r[0-9]+\.[xyzw]) <= -?[0-9]+; (r[0-9]+\.[xyzw]) = (r[0-9]+\.[xyzw]) \+ 1\) \{$)");
    std::smatch loop;
    if(t=="while (true) {"||(std::regex_match(t,loop,canonical)&&loop[1]==loop[2]&&loop[2]==loop[3])){flush(true);result+=line;++depth;continue;}
    if(t=="}"){if(depth<=0)return 0;flush(true);result+=line;--depth;continue;}
    // R142: branch boundaries are also raw-register boundaries. Never
    // propagate definitions from one branch into another or across a join.
    if(structured && t.starts_with("if (") && t.ends_with(") {") && t.find_first_of(";#\\\"")==t.npos){flush(true);result+=line;++depth;continue;}
    if(structured && (t=="} else {" || (t.starts_with("} else if (")&&t.ends_with(") {")&&t.find_first_of(";#\\\"")==t.npos))){if(depth<=0)return 0;flush(true);result+=line;continue;}
    if(structured && (t=="continue;"||t=="break;"||t=="discard;"||(t.starts_with("if (")&&t.ends_with(") discard;")))){flush(true);result+=line;continue;}
    if(t.starts_with("if (")&&t.ends_with(") break;")){
      // Exact single-statement loop exit; no other embedded statements.
      if(depth<=0||t.find_first_of("{}#\\\"")!=s.npos||t.find(';')!=t.size()-1)return 0;
      flush(true);result+=line;continue;
    }
    if(t=="return;"){if(depth)return 0;flush(false);result+=line;returned=true;continue;}
    if(t.find_first_of("{}#\\\"")!=s.npos||!t.ends_with(';')||t.find(';')!=t.size()-1)return 0;
    auto tok=Tokens(t,0,t.size());
    for(auto const& k:tok)if(k.text=="if"||k.text=="else"||k.text=="for"||k.text=="while"||k.text=="do"||k.text=="switch"||k.text=="break"||k.text=="continue"||k.text=="discard"||k.text=="return")return 0;
    block+=line;
  }
  if(depth||!returned)return 0;
  if(count)s.replace(open,close-open,result);
  return count;
}
struct InterfaceDecl{size_t begin,end;std::string qualifiers,type,name;};
inline std::map<std::string,InterfaceDecl> Interfaces(std::string const& s,std::string const& storage){
  std::map<std::string,InterfaceDecl> out;
  std::regex re("(^|\\n)((?:(?:flat|smooth|centroid|highp|mediump|lowp) )*)"+storage+" ((?:(?:highp|mediump|lowp) )?)(vec4|ivec4|uvec4) (vs_(?:TEXCOORD[0-9]+|SV_InstanceID[0-9]+));");
  for(std::sregex_iterator it(s.begin(),s.end(),re),end;it!=end;++it){auto const& m=*it;size_t a=m.position()+m[1].length();out.emplace(m[5].str(),InterfaceDecl{a,static_cast<size_t>(m.position()+m.length()),m[2].str()+"|"+m[3].str(),m[4].str(),m[5].str()});}return out;
}
inline size_t OptimizeVaryings(std::string& vs,std::string& fs){
  Body vb;bool const instance=vs.find("void vivify_instance_main() {")!=vs.npos;
  if(vs.find("vivify_link_")!=vs.npos||!StraightBody(vs,vb,instance)||!PlainStage(fs))return 0;
  // The fragment can branch, but must have no macro aliases or shadowed names.
  if(fs.find("//")!=fs.npos||fs.find("/*")!=fs.npos)return 0;
  auto outs=Interfaces(vs,"out"),ins=Interfaces(fs,"in");
  auto ft=Tokens(fs,0,fs.size()),vt=Tokens(vs,0,vs.size());
  std::vector<Edit> ve,fe;std::string finish;size_t count=0;
  for(auto const& [name,in]:ins){auto o=outs.find(name);if(o==outs.end())continue;auto const& out=o->second;
    if(in.type!=out.type||in.qualifiers!=out.qualifiers||in.qualifiers.find("mediump")!=std::string::npos||in.qualifiers.find("lowp")!=std::string::npos)continue;
    unsigned mask=0;bool ok=true;std::vector<size_t> reads;
    for(size_t i=0;i<ft.size();++i)if(ft[i].text==name&&!(ft[i].begin>=in.begin&&ft[i].end<=in.end)){
      if(i+2>=ft.size()||ft[i+1].text!="."||!Swizzle(ft[i+2].text)){ok=false;break;}
      for(char c:ft[i+2].text)mask|=1u<<Lane(c);reads.push_back(i);
    }
    if(!ok||mask==15||in.qualifiers.find("flat")!=std::string::npos||name.starts_with("vs_SV_InstanceID"))continue;
    // Preserve all vertex calculations, including writes to unused lanes, in a
    // private vec4. Only the exact lanes read by the fragment cross the link.
    std::string swizzle;for(int i=0;i<4;++i)if(mask&(1u<<i))swizzle+="xyzw"[i];
    if(swizzle.size()==1&&std::any_of(reads.begin(),reads.end(),[&](size_t i){return ft[i+2].text.size()!=1;}))continue;
    std::string local="vivify_link_"+name;
    auto q=in.qualifiers.find('|');auto before=in.qualifiers.substr(0,q),after=in.qualifiers.substr(q+1);
    std::string type=in.type;if(swizzle.size()==1)type=type=="vec4"?"float":type=="ivec4"?"int":"uint";
    else if(!swizzle.empty())type.back()=static_cast<char>('0'+swizzle.size());
    std::string privateDecl="highp "+out.type+" "+local+";";
    if(mask){ve.push_back({out.begin,out.end,before+"out "+after+type+" "+name+";\n"+privateDecl});
      fe.push_back({in.begin,in.end,before+"in "+after+type+" "+name+";"});
      finish+=name+" = "+local+"."+swizzle+";\n  ";
    }else{ve.push_back({out.begin,out.end,privateDecl});fe.push_back({in.begin,in.end,""});}
    for(auto const& t:vt)if(t.text==name&&!(t.begin>=out.begin&&t.end<=out.end))ve.push_back({t.begin,t.end,local});
    for(size_t i:reads){std::string mapped;for(char c:ft[i+2].text)mapped+="xyzw"[swizzle.find(c)];
      fe.push_back({ft[i+1].begin,ft[i+2].end,swizzle.size()==1?"":"."+mapped});}
    ++count;
  }
  if(!count)return 0;if(!finish.empty())ve.push_back({vb.ret,vb.ret,finish});
  auto v=vs,f=fs;if(!ApplyEdits(v,std::move(ve))||!ApplyEdits(f,std::move(fe)))return 0;vs=std::move(v);fs=std::move(f);return count;
}
struct Result{size_t floatDefinitions=0,varyings=0,integerLoops=0;};
inline Result OptimizeLinked(std::string& source){
  constexpr std::string_view vmark="#ifdef VERTEX\n",fmark="#endif\n#ifdef FRAGMENT\n",end="#endif\n";
  if(!source.starts_with(vmark))return {};
  size_t endAt=source.rfind(end);if(endAt==source.npos)return {};
  // Preserve the exact R126/R128 coverage markers used by runtime scanning.
  auto suffix=source.substr(endAt+end.size());
  if(!suffix.empty()&&suffix!="// vivify:r123-explicit-instance-bindings\n// vivify:r126-native-instance-contract\n"&&suffix!="// vivify:r128-standard-particle-contract\n")return {};
  auto mid=source.find(fmark);if(mid==source.npos||source.find(fmark,mid+1)!=source.npos)return {};
  auto start=mid+fmark.size();auto stop=endAt;if(start>stop)return {};
  std::string v=source.substr(vmark.size(),mid-vmark.size()),f=source.substr(start,stop-start);
  // Geometry/tessellation and custom stage wrappers retain the original ABI.
  if(!PlainStage(v)||!PlainStage(f))return {};
  Result r;r.floatDefinitions=OptimizeFloatLifetimes(v)+OptimizeFloatLifetimes(f);r.varyings=OptimizeVaryings(v,f);
  if(f.find("vivify_fp_")==f.npos){
    r.integerLoops=CanonicalizeIntegerLoops(f);
    r.floatDefinitions+=OptimizeLoopBlocks(f,true);
  }
  if(r.floatDefinitions||r.varyings||r.integerLoops)source=std::string(vmark)+v+std::string(fmark)+f+std::string(end)+suffix;
  return r;
}
}
