#include "VivifyAetherHybridOrder.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::AetherHybridOrder;
int main(){
 int n=0;
 auto check=[&](bool v){assert(v);++n;};
 auto p=Make({1850},{1900},{1700,1800,1850,1900,2000,2001,2999,3000,5000},false);
 check(p.valid&&p.cutoff==1850&&!p.split&&p.Stage(1850)==0);
 check(!p.promoted.contains(1850)&&!p.promoted.contains(1700)&&!p.promoted.contains(3000));
 check(p.promoted.at(1900)==2501&&p.promoted.at(2000)==2502&&p.promoted.at(2001)==2503&&p.promoted.at(2999)==2504);
 p=Make({1850,2001},{1900},{1700,1800,1850,1900,2000,3000},false);
 check(p.valid&&p.split&&p.Stage(1850)==0&&p.Stage(2001)==1&&p.promoted.at(1900)==2501);
 p=Make({2000},{1050},{996,997,998,999,1050,1100,1200,1400,1500,1900,2000,2001,3000},false);
 check(p.valid&&p.cutoff==2000&&p.Stage(2000)==0&&!p.promoted.contains(1050)&&!p.promoted.contains(1100)&&p.promoted.at(2001)==2501);
 p=Make({2001},{1900},{1700,1900,2001,3000},false);
 check(p.valid&&!p.split&&p.Stage(2001)==0&&p.promoted.empty());
 p=Make({3001},{1900},{1700,1900,3000},false);check(p.valid&&p.Stage(3001)==1&&p.promoted.empty());
 check(!Make({1850},{1900},{1700,1900},true).valid);
 check(!Make({1850},{},{1700,1900},false).valid);
 check(!Make({},{1900},{1700,1900},false).valid);
 check(!Make({1900},{1900},{1700,1900},false).valid);
 check(!Make({1850,1860},{1900},{1700,1855,1900},false).valid);
 check(!Make({1850},{1050,1900},{1700,1900},false).valid);
 check(!Make({1850},{1900},{-1,1900},false).valid);
 check(!Make({1850},{3000},{1700,3000},false).valid);
 for(int q=0;q<2500;q+=25){
  p=Make({q},{q+1},{q,q+1,2500,2999,3000},false);
  check(p.valid&&p.cutoff==q&&p.promoted.at(q+1)>=2501&&!p.promoted.contains(3000));
  int prior=2500;for(auto [from,to]:p.promoted){check(to>prior&&to<3000);prior=to;}
 }
 std::vector<int> crowded;for(int q=1851;q<3000;++q)crowded.push_back(q);
 check(!Make({1850},{1900},crowded,false).valid);
 std::cout<<n<<" ordered hybrid queue checks passed\n";
}
