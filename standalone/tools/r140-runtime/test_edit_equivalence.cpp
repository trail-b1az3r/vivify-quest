#include "VivifyShaderPerformanceR138.hpp"
#include <cassert>
#include <iostream>
#include <random>
using namespace Vivify::ShaderPerformanceR138;
static bool Old(std::string& s,std::vector<Edit> edits){
  std::sort(edits.begin(),edits.end(),[](auto const& a,auto const& b){return a.begin>b.begin;});
  size_t end=s.size();
  for(auto const& e:edits){if(e.begin>e.end||e.end>end)return false;end=e.begin;}
  for(auto const& e:edits)s.replace(e.begin,e.end-e.begin,e.text);
  return true;
}
int main(){
  std::mt19937 rng(140); size_t n=0;
  auto check=[&](std::string s,std::vector<Edit> edits){auto ref=s;bool expected=Old(ref,edits),actual=ApplyEdits(s,edits);assert(actual==expected&&s==ref);++n;};
  check("abc",{});check("abc",{{0,0,"start"},{3,3,"end"}});check("abc",{{1,1,"x"},{1,1,"y"}});check("abc",{{1,2,"x"},{1,1,"y"}});check("abc",{{1,1,"x"},{1,2,"y"}});check("abc",{{0,3,""}});check("abc",{{1,9,"x"}});check("abc",{{2,1,"x"}});check("abc",{{0,2,"x"},{1,3,"y"}});
  for(int k=0;k<20000;++k){
    std::string s(rng()%80,'a'); for(char& c:s)c='a'+rng()%26;
    std::vector<Edit> edits;
    for(size_t i=0, count=rng()%30;i<count;++i){size_t a=rng()%(s.size()+2),b=a+rng()%8;edits.push_back({a,b,std::string(rng()%16,char('A'+rng()%26))});}
    check(s,edits);
  }
  // Many nonoverlapping edits, including same-offset insertions.
  for(int k=0;k<1000;++k){std::string s(1000,'x');std::vector<Edit> edits;for(size_t i=0;i<1000;i+=1+rng()%10){auto b=std::min(s.size(),i+size_t(rng()%2));edits.push_back({i,b,std::string(rng()%9,'y')});if(b==i)edits.push_back({i,i,"z"});}std::shuffle(edits.begin(),edits.end(),rng);check(s,edits);}
  std::cout<<n<<" old/new edit equivalence cases passed\n";
}
