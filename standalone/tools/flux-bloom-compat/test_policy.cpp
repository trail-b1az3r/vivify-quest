#include "VivifyFluxBloomPolicy.hpp"
#include <cassert>
#include <iostream>
#include <limits>
using namespace Vivify::FluxBloomPolicy;
int main(){
 int n=0;
 auto check=[&](bool v){assert(v);++n;};
 check(!Wanted(0,true,true,true,false,137.999f));
 check(Wanted(0,true,true,true,false,138.f));
 check(Wanted(0,true,true,true,false,140.8f));
 check(Wanted(0,true,true,true,false,150.f));
 check(!Wanted(1,true,true,true,false,150.f));
 check(!Wanted(2,true,true,true,false,150.f));
 check(!Wanted(0,false,true,true,false,150.f));
 check(!Wanted(0,true,false,true,false,150.f));
 check(!Wanted(0,true,true,false,false,150.f));
 check(!Wanted(0,true,true,true,true,150.f));
 check(!Wanted(0,true,true,true,false,std::numeric_limits<float>::quiet_NaN()));
 check(!Wanted(0,true,true,true,false,std::numeric_limits<float>::infinity()));
 check(!Wanted(0,true,true,true,false,0.f)); // practice seek/restart
 check(OptedOut("off")); check(!OptedOut("")); check(!OptedOut("auto"));
 check(UseSetup(true,false,true,false));
 check(!UseSetup(false,false,true,false));
 check(!UseSetup(true,true,true,false));
 check(!UseSetup(true,false,false,false));
 check(!UseSetup(true,false,true,true)); // retain already-enabled game bloom
 std::cout << "Flux cheap bloom compatibility policy: "<<n<<" checks passed\n";
}
