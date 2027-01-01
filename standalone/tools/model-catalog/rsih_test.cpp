#include "VivifyModelCatalog.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::Models;
int main(int argc,char**argv){
  std::vector<Choice> choices;int donors=0,targets=0,notesBefore=0,allSabers=0;
  for(int i=1;i<argc;i++){
    auto entries=Scan(argv[i]);int count=0;
    for(auto const& c:entries){if(CompleteRsihKit(c))++count;else if(c.notes)notesBefore++;else allSabers++;}
    if(RsihDonorRank(argv[i])>=0){assert(count==1);++donors;std::cout<<SongName(argv[i])<<": full shared kit\n";}
    else assert(count==0);
    if(RsihTransmissionTarget(argv[i])){++targets;auto req=RsihRequest(argv[i]);assert(IsRsihRequest(req));assert(req[0].empty()&&req[3].empty());assert(!Resolve(req[1],1));}
    choices.insert(choices.end(),entries.begin(),entries.end());
  }
  assert(donors==7&&targets==2);
  std::vector<Choice*> ptr;for(auto& c:choices)ptr.push_back(&c);
  auto raw=choices;CollapseSharedRsihChoices(ptr);int visible=0,hidden=0,notesAfter=0,otherSabers=0;
  for(auto const& c:choices){if(c.notes){assert(BrowseChoice(c,true));++notesAfter;}else if(CompleteRsihKit(c)){
    assert(c.label=="RSIH Saber");if(BrowseChoice(c,false)){++visible;assert(RsihDonorRank(c.folder)==0);}else ++hidden;
    assert(Resolve(Encode(c),1)&&Resolve(Encode(c),2));
  }else{assert(BrowseChoice(c,false));++otherSabers;}}
  assert(visible==1&&hidden==6&&notesBefore==notesAfter&&allSabers==otherSabers);
  // Without RSIH itself, the next installed verified kit is visible.
  auto missing=std::find_if(ptr.begin(),ptr.end(),[](auto* c){return CompleteRsihKit(*c)&&RsihDonorRank(c->folder)==0;});assert(missing!=ptr.end());ptr.erase(missing);CollapseSharedRsihChoices(ptr);
  visible=0;for(auto* c:ptr)if(CompleteRsihKit(*c)&&BrowseChoice(*c,false)){++visible;assert(RsihDonorRank(c->folder)==1);}assert(visible==1);
  auto c=*std::find_if(raw.begin(),raw.end(),[](auto const& c){return CompleteRsihKit(c);});c.specs.back().duration=.15f;assert(!CompleteRsihKit(c));
  assert(!RsihTransmissionTarget("/fake/49f940 (Other)"));assert(!RsihTransmissionTarget("/fake/43999 (42-flux)"));assert(!IsRsihRequest({"x","x","x","x"}));
  std::cout<<"Seven donor kits, two exact targets, one visible shared entry, six aliases, unchanged note choices and saved-key resolution passed.\n";
}
