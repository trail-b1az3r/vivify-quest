#pragma once
// Opt-in ordinary instancing: pin actual linked UBO declarations to their
// reflected slots, but only when the two stages agree and slots are distinct.
// This is a conservative GLES ABI experiment, not evidence of draw batching.
#include "VivifySerializedFile.hpp"
#include <algorithm>
#include <map>
#include <regex>
#include <set>
#include <string>
namespace Vivify::InstanceBindingsR123 {
inline bool Apply(std::string& linked, int& version,
                  SerializedFileParse::ProgramParameters const& vertex,
                  SerializedFileParse::ProgramParameters const* fragment) {
  if (linked.find("vivify:named-instancing-layout")==std::string::npos ||
      linked.find("vivify:unverified-flat-instancing-layout")!=std::string::npos ||
      linked.find("#ifdef GEOMETRY")!=std::string::npos || linked.find("#ifdef HULL")!=std::string::npos) return false;
  static const std::regex block(R"(layout\(std140(?:, binding = ([0-9]+))?\) uniform ([A-Za-z_][A-Za-z0-9_]*) \{)");
  std::map<std::string,int> bindings;
  std::map<int,std::string> occupied;
  auto inspect=[&](std::string const& stage,SerializedFileParse::ProgramParameters const& params){
    for(auto it=std::sregex_iterator(stage.begin(),stage.end(),block);it!=std::sregex_iterator();++it){
      auto name=(*it)[2].str();int slot=-1;
      for(auto const& p:params.constantBufferBindings)if(p.name==name){if(slot!=-1&&slot!=p.index)return false;slot=p.index;}
      if(slot<0||slot>=24)return false; // ES 3.1 minimum uniform-buffer bindings
      if((*it)[1].matched&&std::stoi((*it)[1].str())!=slot)return false;
      auto [same,inserted]=bindings.emplace(name,slot);if(!inserted&&same->second!=slot)return false;
      auto [other,newSlot]=occupied.emplace(slot,name);if(!newSlot&&other->second!=name)return false;
    }return true;
  };
  auto f=linked.find("#ifdef FRAGMENT");
  if(!inspect(linked.substr(0,f),vertex)|| (f!=std::string::npos&&(!fragment||!inspect(linked.substr(f),*fragment))))return false;
  if(bindings.empty()||std::none_of(bindings.begin(),bindings.end(),[](auto const& p){return p.first.starts_with("UnityInstancing_");}))return false;
  std::string updated=linked;
  for(auto const& [name,slot]:bindings){std::string from="layout(std140) uniform "+name+" {";
    std::string to="layout(std140, binding = "+std::to_string(slot)+") uniform "+name+" {";
    for(size_t p=0;(p=updated.find(from,p))!=std::string::npos;p+=to.size())updated.replace(p,from.size(),to);
  }
  if(version<310){std::string from="#version 300 es",to="#version 310 es";for(size_t p=0;(p=updated.find(from,p))!=std::string::npos;p+=to.size())updated.replace(p,from.size(),to);version=310;}
  linked=std::move(updated)+"\n// vivify:r123-explicit-instance-bindings\n";return true;
}
}
