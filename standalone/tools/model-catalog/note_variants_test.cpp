#include "VivifyPersonalNoteVariants.hpp"
#include <cassert>
#include <iostream>
using Vivify::PersonalNoteVariants::Fallbacks;
int main(){
 auto dots=Fallbacks("colorNotes",true);assert(dots[0].object=="colorNotes"&&!dots[0].dot&&dots[1].object.empty());
 auto normal=Fallbacks("colorNotes",false);assert(normal[0].object.empty());
 auto head=Fallbacks("burstSliders",false);assert(head[0].object=="colorNotes"&&!head[0].dot&&head[1].object.empty());
 auto link=Fallbacks("burstSliderElements",false);assert(link[0].object=="colorNotes"&&link[0].dot&&link[1].object=="colorNotes"&&!link[1].dot&&link[2].object.empty());
 assert(Fallbacks("bombNotes",false)[0].object.empty());assert(Fallbacks("saber",false)[0].object.empty());assert(Fallbacks("",true)[0].object.empty());
 using Vivify::PersonalNoteVariants::FitHeight;
 auto half=FitHeight(-.15f,.15f,-.3f,.3f);assert(half&&std::abs(half->scale-.5f)<.00001f&&half->offset==0);
 auto offset=FitHeight(-.1f,.2f,.2f,.8f);assert(offset&&std::abs(offset->scale-.5f)<.00001f&&std::abs(offset->offset+.2f)<.00001f);
 auto already=FitHeight(-.3f,.3f,-.3f,.3f);assert(already&&already->scale==1&&already->offset==0);
 auto smaller=FitHeight(-.3f,.3f,-.2f,.2f);assert(smaller&&smaller->scale==1);
 assert(!FitHeight(0,0,-.3f,.3f));assert(!FitHeight(-.3f,.3f,1,1));assert(!FitHeight(-INFINITY,INFINITY,-.3f,.3f));assert(!FitHeight(0,.001f,0,1));
 using Vivify::PersonalNoteVariants::FitChainHeight;
 auto h=FitChainHeight(true,-.18f,.18f,.6f,-.3f,.3f,.6f,1,1);assert(h&&std::abs(h->scale-.6f)<1e-5f);
 auto l=FitChainHeight(false,-.072f,.072f,.6f,-.3f,.3f,.6f,1,1);assert(l&&std::abs(l->scale-.24f)<1e-5f);
 auto inherited=FitChainHeight(false,-.3f,.3f,.6f,-.3f,.3f,.6f,1,.24f);assert(inherited&&inherited->scale==1);
 auto inheritedHead=FitChainHeight(true,-.3f,.3f,.6f,-.3f,.3f,.6f,1,.6f);assert(inheritedHead&&inheritedHead->scale==1);
 auto differentUnits=FitChainHeight(true,-.18f,.18f,.6f,-.15f,.15f,.3f,1,1);assert(differentUnits&&std::abs(differentUnits->scale-.6f)<1e-5f);
 auto thin=FitChainHeight(false,-.072f,.072f,.6f,-.01f,.01f,.6f,1,1);assert(!thin);
 auto alreadyLink=FitChainHeight(false,-.072f,.072f,.6f,-.06f,.06f,.6f,1,1);assert(alreadyLink&&alreadyLink->scale==1);
 auto recenter=FitChainHeight(true,-.18f,.18f,.6f,.2f,.8f,.6f,1,1);assert(recenter&&std::abs(recenter->offset-.2f)<1e-5f);
 assert(!FitChainHeight(true,-.1f,.1f,0.f,-.3f,.3f,.6f,1,1));assert(!FitChainHeight(false,-INFINITY,INFINITY,.6f,-.3f,.3f,.6f,1,1));assert(!FitChainHeight(true,-.1f,.1f,.6f,0.f,.001f,.6f,1,1));assert(!FitChainHeight(true,-.1f,.1f,.6f,0.f,0.f,.6f,1,1));
 assert(!FitChainHeight(true,-.1f,.1f,.6f,-.3f,.3f,.6f,1,0));
 using namespace Vivify::PersonalNoteVariants;
 assert(IsChainHead(2,1));assert(IsChainHead(0,4));assert(IsChainHead(0,7));assert(!IsChainHead(0,1));assert(!IsChainHead(1,4));
 assert(IsChainLink(3,1));assert(IsChainLink(0,5));assert(IsChainLink(0,8));assert(!IsChainLink(0,4));
 assert(!WantsStockCircle(true,false,false,true,false)); // authored dot
 assert(WantsStockCircle(true,false,true,true,false)); // generated dot
 assert(WantsStockCircle(false,true,false,true,false)); // removable authored marker
 assert(!WantsStockCircle(false,true,false,false,true)); // baked authored marker
 assert(WantsStockCircle(false,true,true,false,true)); // declared markerless
 assert(!WantsStockCircle(false,true,true,false,false)); // unverified baked directional
 assert(!WantsStockCircle(false,false,true,true,true)); // normal/head
 auto fullHead=FitChainHeight(true,-.3f,.3f,.6f,-.3f,.3f,.6f,1,1);assert(fullHead&&std::abs(fullHead->scale-.55f)<1e-5f);
 auto oversizedHead=FitChainHeight(true,-.225f,.225f,.6f,-.3f,.3f,.6f,1,1);assert(oversizedHead&&oversizedHead->scale<=.60f);
 std::cout<<"46 note fallback, classification, cue and bounded physical-aspect assertions passed\n";
}
