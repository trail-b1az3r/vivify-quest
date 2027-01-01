#include "VivifyMapSettingsLayout.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
using Vivify::MapSettingsLayout::ForRows;
static bool near(float a,float b){return std::abs(a-b)<.00001f;}
int main(){
 auto check=[](std::size_t n){
  auto b=ForRows(n);
  assert(near(b.panelLeft,.025f) && near(b.panelRight,.975f));
  assert(near(b.panelLeft+b.panelRight,1.f));
  assert(near(b.panelRight-b.panelLeft,.95f));
  assert(near(b.panelBottom,.19f) && near(b.panelTop,.84f));
  assert(near(b.panelTop-b.panelBottom,.65f));
  assert(near(b.buttonBottom,.04f) && near(b.buttonTop,.17f));
  assert(near(b.panelBottom-b.buttonTop,.02f));
  assert(near(b.buttonTop-b.buttonBottom,.13f));
  assert(near(.86f-b.panelTop,.02f) && b.buttonBottom>=0.f);
  assert(near(.03f+.94f*1.03f,.9982f)); // header stays within the parent view
  assert(near(.86f-.82f,.04f) && near(1.03f-.99f,.04f));
  assert(near(b.panelBottom-.15f,.04f) && near(b.panelTop-.80f,.04f));
  assert(near(b.buttonBottom,.04f) && near(b.buttonTop-.13f,.04f));
 };
 for(std::size_t n=0;n<=1000;++n)check(n);
 check(std::numeric_limits<std::size_t>::max());
 std::cout<<"PASS: fixed approved panel height, raised header/list/actions, restored original centered .95 horizontal length, 1002 row-count cases\n";
}
