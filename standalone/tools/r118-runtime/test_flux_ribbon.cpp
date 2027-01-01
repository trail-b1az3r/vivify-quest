#include "VivifyTrailAlpha.hpp"
#include <cassert>
#include <vector>
#include <iostream>
struct V {float x,y,z;};struct U {float x,y;};struct C {unsigned char r,g,b,a;};
using namespace Vivify::TrailAlpha;
int main(){
 std::vector<V> p;std::vector<U> uv;std::vector<C> c;
 for(int row=0;row<60;++row)for(int col=0;col<3;++col){p.push_back({col*.5f,row/59.f,0});uv.push_back({col*.5f,row/59.f});c.push_back(row<30?C{111,70,42,111}:C{0,0,0,0});}
 auto original=c,legacy=c;assert(Repair(p,uv,legacy,true).outcome==Outcome::NativeAlpha);
 auto r=Repair(p,uv,c,true,true);assert(r.outcome==Outcome::Applied&&c[120].a>0&&c[120].r>c[120].a&&c.front().a==111&&c.back().a==0&&c.back().r==0);
 for(int i=0;i<90;++i)assert(c[i].r==original[i].r&&c[i].a==original[i].a);
 auto hidden=original;for(auto& x:hidden)x={0,0,0,0};assert(Repair(p,uv,hidden,true,true).outcome==Outcome::NativeAlpha);
 auto still=original;for(auto& x:p)x.y=0;assert(Repair(p,uv,still,true,true).outcome==Outcome::Stationary);
 std::cout<<"R118F Flux ribbon: sparse recovery, RGB preservation, healthy samples, hidden and stationary ribbons passed\n";
}
