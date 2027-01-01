#include "VivifyLegacyMapPolicy.hpp"
#include "VivifyLifecycle.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::LegacyMaps;
int main() {
  std::map<std::string,bool,std::less<>> overrides;
  for (auto id : {"50158", "45943", "4cf60"}) {
    auto p = std::string("/maps/") + id + " (Song - Mapper)/";
    assert(Enabled(true,p,overrides));
    assert(!Enabled(false,p,overrides));
    overrides[Key(p)] = false;
    assert(!Enabled(true,p,overrides));
    overrides[Key(p)] = true;
    assert(Enabled(true,p,overrides));
  }
  assert(Key("C:\\Maps\\4C645 (Scared Thin)\\") == "bs:4c645");
  for (auto path : {"/maps/Golden Hour", "/maps/Golden Hour - Mapper", "/maps/Golden Hour (Vivify)", "/maps/abcde (Golden Hour - Mapper) (Vivify)"}) {
    assert(Enabled(true,path,overrides));
    assert(!Enabled(false,path,overrides));
    overrides[Key(path)] = false;
    assert(!Enabled(true,path,overrides));
    overrides.erase(Key(path));
  }
  for (auto path : {"/maps/4c645 (Scared Thin TMP)", "/maps/4953e (Say It)", "/maps/43999 (42-flux)", "/maps/42-flux", "/maps/42-flux (Mapper)", "/maps/42-flux - Mapper"}) {
    assert(!Blocked(Key(path)));
    assert(!Enabled(true,path,overrides));
    overrides[Key(path)] = true;
    assert(Enabled(true,path,overrides));
    assert(!Enabled(false,path,overrides));
    overrides.erase(Key(path));
  }
  assert(!Enabled(true,"/maps/abcde (Golden Hour Remix - Mapper)",overrides));
  assert(Key("/maps/abcde (Golden Hour - Mapper)")=="bs:abcde");
  for (auto path : {"/maps/4968d (Aether)", "/maps/43a25 (Lifelike)", "/maps/43a26 (Luminescent)", "/maps/4ccfb (Rain Simulator)", ""}) assert(!Enabled(true,path,overrides));
  Vivify::RuntimeLifecycle life;
  auto gen = life.BeginPreparation(); assert(life.Activate(gen));
  life.Suspend(); assert(!life.CanRender(gen)); assert(life.CanRender(gen,true));
  assert(life.TryEnterRender(gen,true)); life.LeaveRender(); life.Resume(); assert(life.CanRender(gen));
  auto retired=life.BeginRetirement(); (void)retired; assert(!life.CanRender(gen,true)); assert(life.CompleteRetirement());
  std::cout << "PASS: default maps, overrides, master off, flux manual selection, Golden Hour default, normal maps, visible pause and retirement\n";
}
