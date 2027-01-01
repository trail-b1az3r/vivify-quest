#pragma once
#include <array>
#include <cstddef>
#include <unordered_map>
#include <utility>
namespace Vivify {
// Per-pass memoization. Typical scenes have a handful of shared materials;
// avoid allocating hash nodes for those, retain exact lookup for larger sets.
template<class Key,std::size_t N=8> class SmallMaterialCache {
  std::array<std::pair<Key,bool>,N> entries{};
  std::size_t size=0;
  std::unordered_map<Key,bool> overflow;
public:
  template<class Classify> bool Get(Key key,Classify&& classify){
    for(std::size_t i=0;i<size;++i)if(entries[i].first==key)return entries[i].second;
    if(size<N){bool result=classify(key);entries[size++]={key,result};return result;}
    auto [it,inserted]=overflow.try_emplace(key,false);
    if(inserted)it->second=classify(key);
    return it->second;
  }
};
}
