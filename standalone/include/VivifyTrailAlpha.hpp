#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <array>

namespace Vivify::TrailAlpha {
// Candidate compatibility repair for Vivify-owned authored SaberTrail meshes.
// R92F: valid ribbon geometry can have both RGB and alpha collapsed. The
// actual Flux native shader computes RGB brightness independently of alpha.
// Recover missing RGB from the matching head column, as well as alpha.
// Never alter a nonblack native RGB sample or invent positions/material state.
enum class Outcome { Layout, NativeAlpha, NoHead, Stationary, Applied };
struct Result { Outcome outcome=Outcome::Layout; std::size_t count=0, zero=0, changed=0, black=0, rgbChanged=0, alphaChanged=0; float sweep=0, headV=0, tailV=0, recoveryWeight=0; int headAlpha=0; };
// The two UV axes are inferred conservatively: U spans the blade, V spans
// the sampled ribbon history. Locate the head by its nonzero alpha at a V
// endpoint. Require matched U coordinates at that endpoint and a real sweep.
// No assumptions about vertex ordering or left/right handedness.
template<class Positions,class UVs,class Colors>
Result Repair(Positions const& p, UVs const& uv, Colors& c, bool continuous=false, bool fluxRibbon=false) {
  Result r; const auto n=static_cast<std::size_t>(c.size());r.count=n;
  if(n<12||n>2048||p.size()!=n||uv.size()!=n)return r;
  float vmin=1.f,vmax=0.f,umin=1.f,umax=0.f;
  for(std::size_t i=0;i<n;++i){auto v=uv[i];auto x=p[i];
    if(!std::isfinite(v.x)||!std::isfinite(v.y)||v.x<-.001f||v.x>1.001f||v.y<-.001f||v.y>1.001f||
       !std::isfinite(x.x)||!std::isfinite(x.y)||!std::isfinite(x.z))return r;
    umin=std::min(umin,v.x);umax=std::max(umax,v.x);vmin=std::min(vmin,v.y);vmax=std::max(vmax,v.y);
    if(c[i].a==0)++r.zero;
    if(c[i].r==0&&c[i].g==0&&c[i].b==0)++r.black;
  }
  if(umax-umin<.9f||vmax-vmin<.8f)return r;
  // Healthy native alpha and fully authored-hidden trails must not be changed.
  // R93F: gradually engage recovery between 60% and 80% sparse. The
  // R92F hard 80% cutoff made adjacent frames alternate repaired/native.
  // Fully hidden trails remain hidden. Legacy mode retains the old cutoff.
  float sparseWeight=continuous?std::clamp((static_cast<float>(r.zero)/n-(fluxRibbon?.35f:.6f))/(fluxRibbon?.30f:.2f),0.f,1.f):1.f;
  if(r.zero==n||(continuous?sparseWeight<=0.f:r.zero*5<n*4)){r.outcome=Outcome::NativeAlpha;return r;}
  int low=0,high=0;std::size_t lowCount=0,highCount=0;
  for(std::size_t i=0;i<n;++i){if(std::abs(uv[i].y-vmin)<.0001f){low=std::max(low,static_cast<int>(c[i].a));++lowCount;}
    if(std::abs(uv[i].y-vmax)<.0001f){high=std::max(high,static_cast<int>(c[i].a));++highCount;}}
  // A fast swing can reduce the native head to 111 or less, as measured
  // on device. Do not abruptly reject a valid dim head in continuous mode.
  int const minimumHead=continuous?1:128;
  if(lowCount<2||highCount<2||!((low>=minimumHead&&high==0)||(high>=minimumHead&&low==0))){r.outcome=Outcome::NoHead;return r;}
  r.headV=low>high?vmin:vmax;r.tailV=low>high?vmax:vmin;r.headAlpha=std::max(low,high);
  std::array<std::size_t,32> headIndices{};std::size_t heads=0;
  for(std::size_t i=0;i<n;++i)if(std::abs(uv[i].y-r.headV)<.0001f){
    if(heads==headIndices.size())return r;
    headIndices[heads++]=i;
  }
  // Match each vertex to the head at the same blade coordinate. Do not
  // mistake the blade width itself for travel along the swept ribbon.
  struct Candidate {std::uint8_t r=0,g=0,b=0,a=0;};
  std::array<Candidate,2048> candidate{};
  for(std::size_t i=0;i<n;++i){float best=1e9f;std::size_t match=n;
    for(std::size_t h=0;h<heads;++h){auto j=headIndices[h];float d=std::abs(uv[j].x-uv[i].x);if(d<best){best=d;match=j;}}
    if(match==n||best>.001f){r.outcome=Outcome::Layout;return r;}
    auto a=p[i],b=p[match];float d=std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);
    if(!std::isfinite(d)){r.outcome=Outcome::Layout;return r;}r.sweep=std::max(r.sweep,d);
    // Preserve each blade column's own head alpha; an intentionally zero
    // head edge remains zero rather than acquiring a new opaque fringe.
    float age=std::clamp((uv[i].y-r.headV)/(r.tailV-r.headV),0.f,1.f);
    auto fade=[age](std::uint8_t value){return static_cast<std::uint8_t>(std::lround(static_cast<float>(value)*(1.f-age)));};
    // Only recover missing RGB where native color AND native alpha collapsed,
    // and the corresponding head column actually carries color/opacity.
    // Healthy native colors (including colored hue transitions) are preserved.
    auto const h=c[match];
    candidate[i]={fluxRibbon?h.r:fade(h.r),fluxRibbon?h.g:fade(h.g),fluxRibbon?h.b:fade(h.b),fade(h.a)};
  }
  float const motionWeight=continuous?std::clamp(r.sweep/.02f,0.f,1.f):(r.sweep>=.02f?1.f:0.f);
  r.recoveryWeight=sparseWeight*motionWeight;
  if(r.recoveryWeight<=0.f){r.outcome=Outcome::Stationary;return r;}
  // Blend the missing channels only. Preserve existing nonblack colors,
  // authored hidden head columns and the native tail endpoint.
  auto blend=[weight=r.recoveryWeight](std::uint8_t from,std::uint8_t to){
    return static_cast<std::uint8_t>(std::lround(static_cast<float>(from)+(static_cast<float>(to)-from)*weight));
  };
  for(std::size_t i=0;i<n;++i){
    auto color=c[i];auto const target=candidate[i];
    bool const repairRGB=color.a==0&&color.r==0&&color.g==0&&color.b==0&&target.a>0&&(target.r||target.g||target.b);
    bool const repairAlpha=target.a>color.a;
    bool rgbChanged=false,alphaChanged=false;
    if(repairRGB){auto rr=blend(color.r,target.r),gg=blend(color.g,target.g),bb=blend(color.b,target.b);rgbChanged=rr!=color.r||gg!=color.g||bb!=color.b;color.r=rr;color.g=gg;color.b=bb;if(rgbChanged)++r.rgbChanged;}
    if(repairAlpha){auto aa=blend(color.a,target.a);alphaChanged=aa!=color.a;color.a=aa;if(alphaChanged)++r.alphaChanged;}
    if(rgbChanged||alphaChanged){c[i]=color;++r.changed;}
  }
  r.outcome=r.changed?Outcome::Applied:Outcome::NativeAlpha;return r;
}
}
