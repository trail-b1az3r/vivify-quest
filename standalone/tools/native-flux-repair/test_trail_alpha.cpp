#include "VivifyTrailAlpha.hpp"
#include <vector>
#include <cassert>
#include <iostream>
#include <limits>
struct V {float x,y,z;};struct U {float x,y;};struct C {unsigned char r,g,b,a;};
using namespace Vivify::TrailAlpha;
struct Ribbon {
  std::vector<V> p;std::vector<U> uv;std::vector<C> c;
  Ribbon(bool reverse=false,bool stationary=false) {
    for(int row=0;row<60;++row)for(int col=0;col<3;++col){float u=col*.5f,v=row/60.f; p.push_back({u,stationary?0.f:v*.3f,0});uv.push_back({u,reverse?1.f-v:v});c.push_back({12,32,55,static_cast<unsigned char>(row<2?255:0)});}
  }
  Result run(){return Repair(p,uv,c);}
};
int main(){
  Ribbon a;auto r=a.run();assert(r.outcome==Outcome::Applied&&r.zero==174&&r.changed==171&&r.headAlpha==255&&r.headV==0&&a.c[90].a>110&&a.c[90].a<140&&a.c.back().a==0);for(auto x:a.c)assert(x.r==12&&x.g==32&&x.b==55);
  Ribbon b(true);auto s=b.run();assert(s.outcome==Outcome::Applied&&s.headV==1&&b.c[90].a==a.c[90].a);
  Ribbon c(false,true);assert(c.run().outcome==Outcome::Stationary&&c.c[90].a==0);
  Ribbon d;for(auto& x:d.c)x.a=127;assert(d.run().outcome==Outcome::NativeAlpha&&d.c[90].a==127);
  Ribbon e;for(auto& x:e.c)x.a=0;assert(e.run().outcome==Outcome::NativeAlpha&&e.c[90].a==0);
  Ribbon f;f.p[50].x=std::numeric_limits<float>::quiet_NaN();assert(f.run().outcome==Outcome::Layout&&f.c[90].a==0);
  Ribbon g;g.uv[50].x=.27f;assert(g.run().outcome==Outcome::Layout&&g.c[90].a==0);
  Ribbon h;h.uv.pop_back();assert(h.run().outcome==Outcome::Layout);
  Ribbon i;for(auto& x:i.c)x.a=x.a?120:0;assert(i.run().outcome==Outcome::NoHead&&i.c[90].a==0);
  Ribbon j;j.c.back().a=255;assert(j.run().outcome==Outcome::NoHead);
  Ribbon k;k.c[90].a=220;assert(k.run().outcome==Outcome::Applied&&k.c[90].a==220);
  Ribbon l;for(std::size_t i=0;i<l.c.size();i+=3)l.c[i].a=0;assert(l.run().outcome==Outcome::Applied&&l.c[90].a==0&&l.c[91].a>0);
  std::cout<<"R91F trail alpha policy: 12 cases passed\n";
}
