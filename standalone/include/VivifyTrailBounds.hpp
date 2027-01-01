#pragma once
#include <cmath>
#include <algorithm>
#include <cstddef>
#include <limits>

namespace Vivify::TrailBounds {
// Work in the mesh's local coordinates (world space for Vivify's world-rooted
// custom trails). Do not fix up bad vertex data by silently hiding it.
struct Result {
  std::size_t valid=0,invalid=0;
  float center[3]{},extent[3]{};
  bool ok=false;
};
template<class Range> Result Calculate(Range&& vertices,float padding=0.02f) {
  Result r; double lo[3]{},hi[3]{};
  if(!std::isfinite(padding)||padding<0)return r;
  for(auto v:vertices){
    double a[3]={v.x,v.y,v.z};
    if(!std::isfinite(a[0])||!std::isfinite(a[1])||!std::isfinite(a[2])){++r.invalid;continue;}
    for(int i=0;i<3;++i){if(!r.valid)lo[i]=hi[i]=a[i];else{lo[i]=std::min(lo[i],a[i]);hi[i]=std::max(hi[i],a[i]);}}
    ++r.valid;
  }
  if(!r.valid||r.invalid)return r;
  for(int i=0;i<3;++i){
    auto c=(lo[i]+hi[i])*0.5, e=(hi[i]-lo[i])*0.5+padding;
    if(!std::isfinite(c)||!std::isfinite(e)||std::abs(c)>std::numeric_limits<float>::max()||e>std::numeric_limits<float>::max())return r;
    r.center[i]=static_cast<float>(c);r.extent[i]=static_cast<float>(e);
  }
  r.ok=true;return r;
}
}
