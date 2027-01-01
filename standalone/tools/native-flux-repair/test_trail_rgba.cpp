#include "VivifyTrailAlpha.hpp"
#include <cassert>
#include <iostream>
#include <vector>
struct V {float x,y,z;};struct U {float x,y;};struct C {unsigned char r,g,b,a;};
using namespace Vivify::TrailAlpha;
struct Ribbon {
  std::vector<V> p;std::vector<U> uv;std::vector<C> c;
  Ribbon(bool reverse=false,bool stationary=false) {
    for(int row=0;row<60;++row)for(int col=0;col<3;++col){float u=col*.5f,v=row/60.f; p.push_back({u,stationary?0.f:v*.3f,0});uv.push_back({u,reverse?1.f-v:v});c.push_back(row<2?C{255,255,255,255}:C{0,0,0,0});}
  }
  Result run(){return Repair(p,uv,c);}
};
int main(){
  // Real Flux shape: 3 vertices across x 60 history rows, 174 black/transparent.
  Ribbon a;auto r=a.run();assert(r.outcome==Outcome::Applied&&r.zero==174&&r.black==174&&r.rgbChanged==171&&r.alphaChanged==171);assert(a.c[90].r>110&&a.c[90].r<140&&a.c[90].r==a.c[90].g&&a.c[90].r==a.c[90].b&&a.c[90].r==a.c[90].a);assert(a.c.back().a==0&&a.c.back().r==0);
  Ribbon b(true);auto s=b.run();assert(s.rgbChanged==171&&b.c[90].r==a.c[90].r);
  Ribbon c(false,true);assert(c.run().outcome==Outcome::Stationary&&c.c[90].r==0);
  Ribbon d;for(auto& x:d.c)x.a=127;assert(d.run().outcome==Outcome::NativeAlpha&&d.c[90].r==0);
  Ribbon e;for(auto& x:e.c)x={0,0,0,0};assert(e.run().outcome==Outcome::NativeAlpha);
  Ribbon f;f.c[90]={10,20,30,0};auto t=f.run();assert(t.rgbChanged==170&&f.c[90].r==10&&f.c[90].g==20&&f.c[90].b==30&&f.c[90].a>0);
  Ribbon g;for(auto& x:g.c)if(x.a)x={150,40,90,197};assert(g.run().rgbChanged==171);assert(g.c[90].r>g.c[90].b&&g.c[90].b>g.c[90].g&&g.c[90].a>g.c[90].r);
  Ribbon h;for(std::size_t i=0;i<h.c.size();i+=3)h.c[i]={0,0,0,0};assert(h.run().outcome==Outcome::Applied&&h.c[90].a==0&&h.c[90].r==0&&h.c[91].r>0);
  Ribbon i;i.c[90]={0,0,0,180};assert(i.run().outcome==Outcome::Applied&&i.c[90].a==180&&i.c[90].r==0);
  Ribbon j;for(auto& x:j.c)if(x.a)x={0,0,0,255};assert(j.run().rgbChanged==0&&j.c[90].r==0);
  // Native R91F shader observation: brightness=max(vertex RGB)*1.4 (clamped),
  // alpha separately multiplies texture mask, vertex alpha and glow.
  // With unit texture masks/glow, alpha-only black remains zero luminance.
  auto luminance=[](C x){return std::min(1.f,1.4f*std::max({x.r,x.g,x.b})/255.f)*x.a/255.f;};
  assert(luminance(C{0,0,0,48})==0.f&&luminance(a.c[90])>0.25f);
  std::cout<<"R92F RGBA policy: 11 cases passed (including native-shader brightness model)\n";
}
