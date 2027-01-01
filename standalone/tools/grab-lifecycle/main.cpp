#include "VivifyGrabLifecycle.hpp"
#include <cassert>
#include <iostream>
int main(){
 using namespace Vivify::GrabLifecycle;
 int count=0;
 for(int x=0;x<32;++x)for(int slices=0;slices<4;++slices){
   bool present=x&1,owned=x&2,rt=x&4,created=x&8,array=x&16;
   bool expected=present && !owned;
   if(rt)expected=expected&&created&&array&&slices==2;
   assert(RestoreSaved(present,owned,rt,created,array,slices)==expected);++count;
 }
 assert(!ReferenceProjection(false)&&ReferenceProjection(true));++count;
 for(bool capture:{false,true}) for(bool converted:{false,true}) {assert(AuthoredOnly(capture,converted)==(capture&&converted));++count;}
 std::cout<<count<<" grab lifecycle checks passed\n";
}
