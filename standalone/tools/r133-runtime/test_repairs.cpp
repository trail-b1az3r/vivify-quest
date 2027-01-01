#include "VivifyAreaLitBounds.hpp"
#include "VivifySmallMaterialCache.hpp"
#include "VivifyVideoRecoveryR133.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
int main(int argc,char** argv){
  using namespace Vivify;
  for(int i=1;i<argc;++i){std::ifstream f(argv[i]);assert(f);std::string s((std::istreambuf_iterator<char>(f)),{});auto original=s;
    std::string name=std::string(argv[i]);name=name.substr(name.rfind('-')+1);name=name.substr(0,name.find('.'));name="AreaLit/"+name;
    assert(AreaLitBounds::Apply("Unrelated",s)==0&&s==original);
    assert(AreaLitBounds::Apply(name,s)>0);assert(s.find("textureSize(_LightMesh, 0).y")!=std::string::npos);
    assert(AreaLitBounds::Apply(name,s)==0);std::cout<<name<<" actual shader guard passed\n";}
  for(int n=0;n<200;++n){SmallMaterialCache<int> cache;int calls=0;for(int repeat=0;repeat<3;++repeat)for(int i=0;i<n;++i)assert(cache.Get(i,[&](int k){++calls;return k%2==0;})==(i%2==0));assert(calls==n);}
  using namespace VideoRecoveryR133;
  assert(Timeline(13.,5.,true,30.).target==3.);assert(Timeline(7.,5.,false,25.).ended);assert(std::abs(Timeline(7.,5.,false,25.).target-4.96)<1e-8);
  assert(Timeline(-1.,5.,true,30.).target==0.);assert(!Timeline(10.,0.,false,30.).ended);assert(std::abs(Drift(.1,4.9,5.,true)-.2)<1e-8);
  std::cout<<"200 cache cases; video loop/end/wrap passed\n";
}
