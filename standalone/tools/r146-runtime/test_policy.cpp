#include "VivifyMapSettingsPolicy.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::MapSettingsPolicy;
struct Quality {
 struct Mirror {int value__;} mirror{0};
 bool smokeGraphics=false,depthTexture=false,burnMarkTrails=false,screenDisplacementEffects=false;
 int maxShockwaveParticles=4;
 int nativeMainEffect=9,nativeBloom=8,resolution=120;
};
int main(){
 for(int i=0;i<3;++i)for(bool vivify:{false,true}){assert(BloomMode(i,{},vivify)==i);assert(BloomMode(i,true,vivify)==(vivify?1:2));assert(BloomMode(i,false,vivify)==0);}
 assert(!BloomForced(0,true));assert(!BloomForced(1,false));assert(BloomForced(1,true));assert(BloomForced(2,false));
 Quality original{},request=original,live=original;
 request.mirror.value__=3;request.smokeGraphics=true;request.depthTexture=true;request.burnMarkTrails=true;request.screenDisplacementEffects=true;request.maxShockwaveParticles=0;
 live.nativeMainEffect=5;live.nativeBloom=7;live.resolution=90;
 Merge(live,original,request,true);
 assert(live.mirror.value__==3 && live.smokeGraphics && live.depthTexture && live.burnMarkTrails && live.screenDisplacementEffects && live.maxShockwaveParticles==0);
 assert(live.nativeMainEffect==5&&live.nativeBloom==7&&live.resolution==90);
 Quality menu=live;Merge(menu,original,request,false);
 assert(menu.mirror.value__==0&&!menu.smokeGraphics&&!menu.depthTexture&&!menu.burnMarkTrails&&!menu.screenDisplacementEffects&&menu.maxShockwaveParticles==4);
 assert(menu.nativeMainEffect==5&&menu.nativeBloom==7&&menu.resolution==90);
 live.mirror.value__=2;Restore(live,original,request);
 assert(live.mirror.value__==2&&!live.smokeGraphics&&!live.depthTexture&&!live.burnMarkTrails&&!live.screenDisplacementEffects&&live.maxShockwaveParticles==4);
 assert(live.nativeMainEffect==5&&live.nativeBloom==7&&live.resolution==90);
 Quality noChange=original;noChange.mirror.value__=2;Merge(noChange,original,original,true);Restore(noChange,original,original);assert(noChange.mirror.value__==2);
 std::cout<<"PASS: Bloom request isolation, requested graphics merge, menu restoration, unchanged/native graphics preservation, external edits preserved.\n";
}
