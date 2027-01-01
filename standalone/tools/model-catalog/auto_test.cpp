#include "VivifyModelCatalog.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::Models;
Choice note(std::string asset,unsigned mask,std::string dot={}){
  Choice c;c.folder="test";c.notes=true;c.sourceColors=mask;c.specs.push_back({"colorNotes","object",asset});
  if(!dot.empty())c.specs.push_back({"colorNotes","dot",dot});c.key=Signature(c.specs);return c;
}
Choice saber(std::string asset,unsigned mask,std::string trail={}){
  Choice c;c.folder="test";for(int side=0;side<2;side++)if(mask&(1u<<side)){c.specs.push_back({"saber","object",asset,side});if(!trail.empty())c.specs.push_back({"saber","trail",trail,side});}c.key=Signature(c.specs);return c;
}
void expect(AutoCategory const& cat,AutoIssue issue,bool l,bool r,size_t count){assert(cat.issue==issue);assert(bool(cat.slots[0])==l);assert(bool(cat.slots[1])==r);assert(cat.distinctModels==count);}
int main(int argc,char**argv){
  auto w=note("white",1),b=note("black",2),shared=note("shared",3),sl=saber("left",1),sr=saber("right",2),sb=saber("common",3,"trail");
  auto p=PlanAutoConfigure({w,b,sl,sr});expect(p.notes,AutoIssue::None,1,1,2);expect(p.sabers,AutoIssue::None,1,1,2);assert(p.notes.slots[0]==Encode(w)&&p.notes.slots[1]==Encode(b));assert(p.sabers.slots[0]==Encode(sl)&&p.sabers.slots[1]==Encode(sr));
  p=PlanAutoConfigure({shared,sb});expect(p.notes,AutoIssue::None,1,1,1);expect(p.sabers,AutoIssue::None,1,1,1);
  p=PlanAutoConfigure({w,sl});expect(p.notes,AutoIssue::None,1,0,1);expect(p.sabers,AutoIssue::None,1,0,1);
  p=PlanAutoConfigure({w,b,shared,sb});expect(p.notes,AutoIssue::TooMany,0,0,3);expect(p.sabers,AutoIssue::None,1,1,1);
  p=PlanAutoConfigure({w,shared,sl});expect(p.notes,AutoIssue::Ambiguous,0,0,2);expect(p.sabers,AutoIssue::None,1,0,1);
  p=PlanAutoConfigure({w,note("WHITE",1),b,sb,saber("common",1,"trail"),saber("common",2,"trail")});expect(p.notes,AutoIssue::None,1,1,2);expect(p.sabers,AutoIssue::None,1,1,1);
  p=PlanAutoConfigure({w,note("white",1,"different dot")});expect(p.notes,AutoIssue::Ambiguous,0,0,1);
  p=PlanAutoConfigure({sb,saber("common",1,"other trail")});expect(p.sabers,AutoIssue::Ambiguous,0,0,1);
  p=PlanAutoConfigure({sl,sr,sb,w,b});expect(p.sabers,AutoIssue::TooMany,0,0,3);expect(p.notes,AutoIssue::None,1,1,2);
  p=PlanAutoConfigure({});expect(p.notes,AutoIssue::None,0,0,0);expect(p.sabers,AutoIssue::None,0,0,0);
  std::cout<<"10 synthetic scenarios passed\n";
  int eligible=0,applied=0,warnings=0;
  for(int i=1;i<argc;i++){
    auto choices=Scan(argv[i]);auto plan=PlanAutoConfigure(choices);eligible+=!choices.empty();
    auto name=std::filesystem::path(argv[i]).filename().string();
    std::cout<<name;
    for(bool notes:{true,false}){auto const& c=notes?plan.notes:plan.sabers;std::cout<<(notes?" | notes ":" | sabers ")<<c.distinctModels<<":";warnings+=c.issue!=AutoIssue::None;
      if(c.issue!=AutoIssue::None){assert(!c.slots[0]&&!c.slots[1]);std::cout<<(c.issue==AutoIssue::TooMany?"many":"ambiguous");}
      for(int side=0;side<2;side++)if(c.slots[side]){auto found=std::find_if(choices.begin(),choices.end(),[&](auto const& x){return Encode(x)==*c.slots[side];});assert(found!=choices.end());assert(found->notes==notes);assert(SourceSides(*found)&(1u<<side));assert(PreviewSpec(*found,notes?(side?3:0):(side?2:1)));applied++;std::cout<<" "<<(side?"R=":"L=")<<found->label;}
    }std::cout<<'\n';
    if(name.starts_with("4f82e")||name.starts_with("43a25")){expect(plan.notes,AutoIssue::None,1,1,2);expect(plan.sabers,AutoIssue::None,1,1,2);auto left=Resolve(*plan.notes.slots[0],0),right=Resolve(*plan.notes.slots[1],3);assert(left&&right);assert(left->label.find("white")!=std::string::npos);assert(right->label.find("black")!=std::string::npos);}
    if(name.starts_with("4968d")){assert(plan.notes.issue==AutoIssue::TooMany);expect(plan.sabers,AutoIssue::None,1,1,1);}
    if(name.starts_with("50158")){expect(plan.notes,AutoIssue::None,1,1,1);expect(plan.sabers,AutoIssue::None,0,0,0);}
    if(name.starts_with("43999")){expect(plan.notes,AutoIssue::TooMany,0,0,3);expect(plan.sabers,AutoIssue::None,1,1,1);}
    if(name.starts_with("43a26")||name.find("Rain Simulator")!=std::string::npos){assert(choices.empty());}
  }
  std::cout<<"Eligible: "<<eligible<<"/"<<argc-1<<", safe slot assignments: "<<applied<<", manual categories: "<<warnings<<'\n';
}
