#include "VivifyTrailAlpha.hpp"
#include <cassert>
#include <iostream>
#include <vector>
#include <limits>
struct V {float x,y,z;};struct U {float x,y;};struct C {unsigned char r,g,b,a;};
using namespace Vivify::TrailAlpha;
struct Ribbon {
  std::vector<V> p;std::vector<U> uv;std::vector<C> c;
  Ribbon(int zeroCount=162,int head=255,float sweep=.3f,bool reverse=false){
    for(int row=0;row<60;++row)for(int col=0;col<3;++col){
      float u=col*.5f,v=row/59.f;
      p.push_back({u,v*sweep,0});uv.push_back({u,reverse?1.f-v:v});
      auto a=static_cast<unsigned char>(row*3+col<180-zeroCount?head:0);
      c.push_back({a,a,a,a});
    }
  }
  Result run(bool continuous=true){return Repair(p,uv,c,continuous);}
};
int main(){
  // Reproduce the measured fast-swing head of 111/255. Legacy skipped the
  // entire ribbon. New recovery preserves the dim head, not an arbitrary 255.
  Ribbon a(150,111,1.8f);auto b=a;assert(b.run(false).outcome==Outcome::NoHead);
  auto r=a.run();assert(r.outcome==Outcome::Applied&&r.headAlpha==111&&a.c[90].a>0&&a.c[90].r==a.c[90].a&&a.c[90].a<=111&&a.c.front().a==111&&a.c.back().a==0);
  Ribbon c(162,127),d(162,128);c.run();d.run();assert(c.c[90].a>0&&std::abs(int(c.c[90].a)-int(d.c[90].a))<=1);
  // Old threshold at 144/180 zero vertices; new opacity is nearly continuous.
  Ribbon e(143),f(144);auto re=e.run(),rf=f.run();assert(re.recoveryWeight>.96f&&rf.recoveryWeight>.99f&&std::abs(int(e.c[90].a)-int(f.c[90].a))<=5);
  Ribbon g(108),h(109);assert(g.run().outcome==Outcome::NativeAlpha);auto rh=h.run();assert(rh.recoveryWeight>0&&rh.recoveryWeight<.04f&&h.c[120].a<=4);
  Ribbon i(162,255,.0199f),j(162,255,.0201f);auto ri=i.run(),rj=j.run();assert(ri.outcome==Outcome::Applied&&rj.outcome==Outcome::Applied&&std::abs(int(i.c[90].a)-int(j.c[90].a))<=2);
  Ribbon k(162,255,0);assert(k.run().outcome==Outcome::Stationary&&k.c[90].a==0);
  Ribbon l(180);assert(l.run().outcome==Outcome::NativeAlpha&&l.c[90].a==0);
  Ribbon m(162,255,.3f,true);assert(m.run().headV==1.f&&m.c[90].a>0);
  Ribbon n(162);n.c.back()={255,255,255,255};assert(n.run().outcome==Outcome::NoHead);
  Ribbon o(162);for(std::size_t z=0;z<o.c.size();z+=3)o.c[z]={0,0,0,0};o.run();assert(o.c[90].a==0&&o.c[91].a>0);
  Ribbon p(162);p.c[90]={12,34,56,200};p.run();assert(p.c[90].r==12&&p.c[90].g==34&&p.c[90].b==56&&p.c[90].a==200);
  Ribbon q(162);q.p[90].x=std::numeric_limits<float>::quiet_NaN();assert(q.run().outcome==Outcome::Layout&&q.c[90].a==0);
  std::cout<<"R93F continuity policy: 12 cases passed\n";
}
