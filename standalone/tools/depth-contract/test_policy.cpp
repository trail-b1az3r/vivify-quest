#include "VivifyDepthContract.hpp"
#include <cassert>
#include <limits>
#include <iostream>
using namespace Vivify::DepthContract;
int main(){
  Stats normal,reverse,mixed,invalid,empty;
  for(int i=0;i<100;++i){normal.Add(i<90?1.f:.98f);reverse.Add(i<90?0.f:.02f);mixed.Add(i<50?0.f:1.f);invalid.Add(std::numeric_limits<float>::quiet_NaN());}
  assert(normal.ClearPolarity()==Polarity::Forward);assert(reverse.ClearPolarity()==Polarity::Reversed);
  assert(mixed.ClearPolarity()==Polarity::Unknown);assert(invalid.ClearPolarity()==Polarity::Unknown);assert(empty.ClearPolarity()==Polarity::Unknown);
  assert(normal.middle==10&&reverse.middle==10&&invalid.invalid==100);
  auto both=Select(0,true,Polarity::Forward);assert(both.scene&&both.note);
  auto scene=Select(0,true,Polarity::Reversed);assert(scene.scene&&!scene.note);
  auto none=Select(0,false,Polarity::Reversed);assert(!none.scene&&!none.note);
  auto note=Select(0,false,Polarity::Forward);assert(!note.scene&&note.note);
  auto unknown=Select(0,true,Polarity::Unknown);assert(unknown.scene&&unknown.note);
  auto raw=Select(1,true,Polarity::Forward);assert(!raw.scene&&!raw.note);
  auto forceScene=Select(2,false,Polarity::Forward);assert(forceScene.scene&&!forceScene.note);
  auto forceBoth=Select(3,false,Polarity::Reversed);assert(forceBoth.scene&&forceBoth.note);
  auto forceNote=Select(4,true,Polarity::Forward);assert(!forceNote.scene&&forceNote.note);
  auto tile=SelectNoteMask(0,true,Polarity::Forward);assert(!tile.scene&&tile.note);
  auto tileReverse=SelectNoteMask(0,true,Polarity::Reversed);assert(!tileReverse.scene&&!tileReverse.note);
  auto tileUnknown=SelectNoteMask(0,true,Polarity::Unknown);assert(!tileUnknown.scene&&tileUnknown.note);
  auto tileRaw=SelectNoteMask(1,true,Polarity::Forward);assert(!tileRaw.scene&&!tileRaw.note);
  auto tileScene=SelectNoteMask(2,true,Polarity::Forward);assert(!tileScene.scene&&!tileScene.note);
  auto tileBoth=SelectNoteMask(3,true,Polarity::Forward);assert(!tileBoth.scene&&tileBoth.note);
  auto tileNote=SelectNoteMask(4,true,Polarity::Reversed);assert(!tileNote.scene&&tileNote.note);
  // Native Tile's predicate: sample(_Notes_Depth).r > 0. Forward clear=1.
  auto mask=[&](float d){return (tile.note?1.0f-d:d)>0.0f;};
  assert(!mask(1.f));assert(mask(.98f));assert(mask(.7f));
  std::cout<<"Depth contract policy: 25 assertions passed\n";
}
