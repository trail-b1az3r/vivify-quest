#pragma once
#include <string_view>
#include <string>
#include <set>
#include <vector>
#include <cstdint>
#include <algorithm>
namespace Vivify::NativeGrabFix {
// This is an authored shader compatibility rule, not a map-routing policy.
// Keep the existing To Tempt effect-family workaround; Aether uses upstream capture.
// Leave working BlackHole, Clear Water and cubemap captures on their old paths.
inline constexpr bool Candidate(std::string_view shader,std::string_view grab) {
  return grab=="_GrabTexture1" && (shader=="Vivify/Grab Pass/CircDist" || shader=="Vivify/Grab Pass/InvertColors" || shader=="Vivify/Grab Pass/Distort");
}
// Only exact matched shaders with an authored capture participate; donor names
// are verified against the actual per-eye/mono capture and runnable program.
inline bool DonorCandidate(std::string_view shader,std::string_view grab) {
  for (auto prefix : {std::string_view("__VivifyEye0__/"),std::string_view("__VivifyEye1__/"),std::string_view("__VivifyMono__/")}) {
    if (!shader.starts_with(prefix) || !Candidate(shader.substr(prefix.size()),"_GrabTexture1")) continue;
    auto suffix=prefix.substr(0,prefix.size()-3); // __VivifyEye0, __VivifyEye1, __VivifyMono
    return grab==std::string("_GrabTexture1")+std::string(suffix) ||
      (prefix=="__VivifyEye0__/" && grab=="_GrabTexture1__VivifyResolvedEye0") ||
      (prefix=="__VivifyEye1__/" && grab=="_GrabTexture1__VivifyResolvedEye1");
  }
  return false;
}
// Glass must sample the framebuffer at its authored GrabPass, not a
// BeforeForwardOpaque copy (which can still be the cleared framebuffer).
inline constexpr std::string_view kGlassGrab = "_GrabTexture1__VivifyGlassTerrain";
inline constexpr bool AuthoredGlass(std::string_view shader, std::string_view grab) {
  return shader=="Swifter/GlassTerrain" && grab=="_GrabTexture1";
}
inline constexpr bool AuthoredCaptureName(std::string_view grab) {
  return grab.starts_with(kGlassGrab);
}
inline std::string ResolvedEyeSuffix(int eye){return "__VivifyResolvedEye"+std::to_string(eye);}
inline std::string ResolvedEyeName(std::string_view grab,int eye){return std::string(grab)+ResolvedEyeSuffix(eye);}
// Unity 2019 subprograms have a second, length-prefixed name table after
// the code. Match complete aligned strings, never arbitrary substrings or
// bytecode. The original GrabPass name itself is kept in the outer pass.
inline unsigned RenameEmbeddedBinding(std::vector<uint8_t>& bytes, std::string_view oldName,
                                      std::string_view newName) {
  if (oldName.empty() || oldName==newName || oldName.size()>65536 || newName.size()>65536) return 0;
  size_t const oldSpan=4+((oldName.size()+3)&~size_t(3));
  std::vector<uint8_t> replacement;
  auto n=static_cast<uint32_t>(newName.size());
  for(unsigned j=0;j<4;++j) replacement.push_back(static_cast<uint8_t>(n>>(j*8)));
  replacement.insert(replacement.end(),newName.begin(),newName.end());
  while(replacement.size()%4) replacement.push_back(0);
  unsigned count=0;
  for(size_t at=0;at<=bytes.size() && oldSpan<=bytes.size()-at;) {
    uint32_t len=uint32_t(bytes[at])|(uint32_t(bytes[at+1])<<8)|(uint32_t(bytes[at+2])<<16)|(uint32_t(bytes[at+3])<<24);
    if(len!=oldName.size() || !std::equal(oldName.begin(),oldName.end(),bytes.begin()+at+4) ||
       !std::all_of(bytes.begin()+at+4+oldName.size(),bytes.begin()+at+oldSpan,[](uint8_t b){return b==0;})) {at+=4;continue;}
    bytes.erase(bytes.begin()+at,bytes.begin()+at+oldSpan);
    bytes.insert(bytes.begin()+at,replacement.begin(),replacement.end());
    ++count;at+=replacement.size();
  }
  return count;
}
inline std::set<std::string> BindingNames(std::set<std::string> names){
  auto original=names;for(auto const& n:original){names.insert(n+"__VivifyEye0");names.insert(n+"__VivifyEye1");if(n=="_GrabTexture1"){names.insert(ResolvedEyeName(n,0));names.insert(ResolvedEyeName(n,1));}}return names;
}
struct Flags { bool msaa,offscreen; constexpr bool operator==(Flags const&) const=default; };
inline constexpr Flags Resolved{false,true};
inline constexpr Flags Target(bool visiblePause,Flags original){return visiblePause?original:Resolved;}
// The primary camera can still draw the native scene while separate-eye is
// enabled (first frame, camera/probe constraints, or native-compatible scene).
// Resolve its target for the same narrow family without changing scene routing.
inline constexpr bool Own(bool candidate,bool converted,bool gameplay,bool /*explicitEyes*/,bool replay,bool resetting){
  return candidate&&converted&&gameplay&&!replay&&!resetting;
}
}
