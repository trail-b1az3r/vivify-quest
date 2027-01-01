#include "VivifyFluxOutroPolicy.hpp"
#include <cassert>
#include <limits>
int main(){using namespace Vivify::FluxOutroPolicy;
assert(FinalFade(0)==0&&FinalFade(156.45f)==0&&FinalFade(157.60f)==1&&FinalFade(158)==1);
assert(FinalFade(157.0f)>0.4f&&FinalFade(157.0f)<0.6f);
assert(FinalFade(std::numeric_limits<float>::quiet_NaN())==0);
assert(BloomTarget("_ScreenTex")&&BloomTarget("_EigthUp")&&!BloomTarget("_CameraDepthTexture")&&!BloomTarget("_MainTex"));}
