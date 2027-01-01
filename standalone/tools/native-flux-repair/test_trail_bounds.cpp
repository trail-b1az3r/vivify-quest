#include "VivifyTrailBounds.hpp"
#include <cassert>
#include <vector>
#include <limits>
#include <cmath>
#include <iostream>
struct V {float x,y,z;};
int main(){using Vivify::TrailBounds::Calculate;
  auto r=Calculate(std::vector<V>{{1,2,3},{-1,4,0},{0,3,-2}});
  assert(r.ok&&r.valid==3&&r.invalid==0&&r.center[0]==0&&r.center[1]==3&&r.center[2]==0.5f);
  assert(std::abs(r.extent[0]-1.02f)<1e-6f&&std::abs(r.extent[2]-2.52f)<1e-6f);
  auto s=Calculate(std::vector<V>{{1,1,1},{1,1,1}});assert(s.ok&&s.extent[0]==0.02f);
  auto bad=Calculate(std::vector<V>{{1,2,3},{0,std::numeric_limits<float>::quiet_NaN(),0}});assert(!bad.ok&&bad.valid==1&&bad.invalid==1);
  assert(!Calculate(std::vector<V>{{0,std::numeric_limits<float>::infinity(),0}}).ok);
  assert(!Calculate(std::vector<V>{}).ok);
  assert(!Calculate(std::vector<V>{{0,0,0}},-1).ok);
  assert(!Calculate(std::vector<V>{{0,0,0}},std::numeric_limits<float>::quiet_NaN()).ok);
  std::cout<<"R90F trail bounds: 7 finite/invalid geometry cases passed\n";
}
