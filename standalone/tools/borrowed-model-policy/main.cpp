#include "VivifyBorrowedModelPolicy.hpp"
#include <cassert>
#include <limits>
#include <iostream>
int main(){using namespace Vivify::BorrowedModelPolicy;
 assert(Markerless("redarrowless"));assert(Markerless("bluenoarrow"));assert(Markerless("kitnomarker"));assert(!Markerless("noarrowornament"));
 assert(Visibility(0.f)==1.f);assert(Visibility(.25f)==.75f);assert(Visibility(1.f)==0.f);assert(Visibility(2.f)==0.f);assert(Visibility(-1.f)==1.f);assert(Visibility(std::numeric_limits<float>::quiet_NaN())==1.f);
 assert(Scale(0.f)==.0001f);assert(Scale(.5f)==.5f);assert(Scale(2.f)==1.f);
 assert(!Chromatic(.8f,.8f,.8f));assert(Chromatic(.8f,.1f,.1f));assert(SameHue(.8f,.2f,.2f,.4f,.1f,.1f));assert(!SameHue(.8f,.2f,.2f,.1f,.4f,.1f));assert(!SameHue(1.f,1.f,1.f,.4f,.1f,.1f));
 std::cout<<"18/18 borrowed model policy assertions passed\n";
}
