#pragma once
#include <algorithm>
#include <set>
#include <string>
#include <vector>
#include "VivifyWireframePolicy.hpp"
#include "VivifyNativeGrabFix.hpp"
namespace Vivify::GeometryDonorR131 {
inline bool NativeNoteShader(std::string_view n) { return n=="Vilar/GeometryDissolve" || n=="Vilar/GeometryDissolveOutline"; }
inline bool Candidate(std::string const& n, bool preserveNativeNotes) {
  return !n.empty() && !n.starts_with("AreaLit/") && !(preserveNativeNotes && NativeNoteShader(n));
}
inline bool Unique(std::vector<std::string> const& names,std::string const& n) {return std::count(names.begin(),names.end(),n)==1;}
// Prefer proof of native geometry metadata. A stripped native geometry program
// may be recovered only for an exact known edge family or a verified empty shader.
inline std::set<std::string> NativeCandidates(std::vector<std::string> const& names,std::set<std::string> const& geometry,
                                             std::vector<std::string> const& empty,bool preserveNativeNotes) {
  std::set<std::string> out;
  for(auto const& n:names) if(Candidate(n,preserveNativeNotes)&&Unique(names,n)&&
      (geometry.contains(n)||WireframePolicy::Shader(n)||std::find(empty.begin(),empty.end(),n)!=empty.end())) out.insert(n);
  return out;
}
inline std::set<std::string> Match(std::set<std::string> const& candidates,std::vector<std::string> const& pcNames,
                                   std::set<std::string> const& pcGeometry) {
  std::set<std::string> out;for(auto const& n:candidates)if(pcGeometry.contains(n)&&Unique(pcNames,n))out.insert(n);return out;
}
inline void AddResolvedGrabs(std::set<std::string>& selected,
    std::vector<std::string> const& nativeNames,std::set<std::string> const& nativeGrabs,
    std::vector<std::string> const& pcNames,std::set<std::string> const& pcGrabs) {
  if(selected.empty())return; // do not force explicit eyes for otherwise native-only maps
  for(auto const& n:nativeGrabs)
    if(NativeGrabFix::Candidate(n,"_GrabTexture1") && pcGrabs.contains(n) && Unique(nativeNames,n) && Unique(pcNames,n)) selected.insert(n);
}
inline void Intersect(std::set<std::string>& names,std::set<std::string> const& supported) {
  std::erase_if(names,[&](auto const& n){return !supported.contains(n);});
}
}
