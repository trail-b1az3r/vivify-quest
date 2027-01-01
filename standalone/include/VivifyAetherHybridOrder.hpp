#pragma once
#include <algorithm>
#include <map>
#include <set>
#include <vector>
namespace Vivify::AetherHybridOrder {
// The two built-in forward-camera events give us an opaque/alpha boundary,
// not arbitrary insertion between two transparent draws. Keep the authored
// order of ordinary map materials on each side of that boundary.
struct Plan {
  bool valid = false;
  int glassFirst = -1, glassLast = -1, cutoff = -1;
  bool split = false;
  std::map<int,int> promoted;
  int Stage(int queue) const { return queue > 2500 || (split && queue >= glassFirst) ? 1 : 0; }
};
inline Plan Make(std::vector<int> const& geometry, std::vector<int> const& glass,
                 std::vector<int> const& native, bool paused) {
  Plan result;
  if (paused || geometry.empty() || glass.empty()) return result;
  auto inRange=[](int q){return q>=0 && q<=5000;};
  for (auto const* v : {&geometry,&glass,&native})
    if (!std::all_of(v->begin(),v->end(),inRange)) return result;
  result.glassFirst=*std::min_element(glass.begin(),glass.end());
  result.glassLast=*std::max_element(glass.begin(),glass.end());
  if(result.glassLast>2500) return result; // the audited Aether grabs are in the opaque range
  if (std::any_of(geometry.begin(),geometry.end(),[&](int q){return q>=result.glassFirst && q<=result.glassLast;}))
    return result; // same queue or multiple intervening captures cannot be ordered here
  bool before=std::any_of(geometry.begin(),geometry.end(),[&](int q){return q<result.glassFirst && q<=2500;});
  bool after=std::any_of(geometry.begin(),geometry.end(),[&](int q){return q>result.glassLast;});
  result.split=before&&after;
  int minEarly=5001,maxEarly=-1;
  for (int q : geometry) if (result.Stage(q)==0) {minEarly=std::min(minEarly,q);maxEarly=std::max(maxEarly,q);}
  if (maxEarly>=0) {
    result.cutoff=minEarly;
    // Native surfaces strictly between two geometry queues cannot be correctly
    // interleaved by one command buffer. Leave the established renderer alone.
    if (std::any_of(native.begin(),native.end(),[&](int q){return q>minEarly && q<=maxEarly;})) return Plan{};
    std::set<int> suffix;
    bool needsPromotion=false;
    for(int q:native) if(q>minEarly && q<3000){suffix.insert(q);needsPromotion|=q<=2500;}
    if(needsPromotion) {
      if(suffix.size()>499) return Plan{};
      int next=2501;
      for(int q:suffix) result.promoted.emplace(q,next++);
    }
  }
  result.valid=true;
  return result;
}
}
