#include "VivifyYouNotePolicy.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::YouNotes;
int main(){
 int cases=0;
 for(auto object:{"colorNotes","burstSliders","burstSliderElements","bombNotes","saber"})for(int flags=0;flags<8;++flags){
   bool drop=flags&1,outro=flags&2,other=flags&4;
   std::string_view expected;
   if(!other&&drop!=outro){if(std::string_view(object)=="colorNotes")expected=drop?Portal:Glass;else if(outro&&std::string_view(object)=="burstSliders")expected=Chain;else if(outro&&std::string_view(object)=="burstSliderElements")expected=Link;}
   assert(Asset(drop,outro,other,object)==expected);++cases;
 }
 for(auto asset:{Portal,Glass,Chain,Link}){assert(OwnedAsset(asset));assert(GlassAsset(asset)==(asset!=Portal));cases+=2;}
 assert(!OwnedAsset("assets/prefabs/notes/reflectivenote.prefab"));++cases;
 float beat;std::string object;int drop,want;
 while(std::cin>>beat>>object>>drop>>want){assert(AtBeat(beat,object,drop)!=0==bool(want));++cases;}
 std::cout<<cases<<" chart note-policy assertions passed\n";
}
