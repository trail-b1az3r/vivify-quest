#include "VivifyFastRuntimeR129.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include <cassert>
#include <iostream>
#include <random>
#include <vector>
using namespace Vivify::FastRuntimeR129;
static std::string OldKey(std::string_view path) {
  auto result=Vivify::LegacyMaps::FolderName(path);
  if(result.empty())return {};
  size_t end=0;while(end<result.size()&&std::isxdigit(static_cast<unsigned char>(result[end])))++end;
  if(end>=4&&end<=8&&(end==result.size()||(result[end]==' '&&end+1<result.size()&&result[end+1]=='(')))return "bs:"+result.substr(0,end);
  return "folder:"+result;
}
int main(){
  ProofStamp stamp;assert(!stamp.Reusable(0,1,7,false));
  stamp.Commit(10,1,7,false);assert(stamp.Reusable(10,1,7,false));assert(stamp.Reusable(15,1,7,false));
  assert(!stamp.Reusable(16,1,7,false));assert(!stamp.Reusable(9,1,7,false));assert(!stamp.Reusable(11,2,7,false));
  assert(!stamp.Reusable(11,1,6,false));assert(!stamp.Reusable(11,1,7,true));
  stamp.Invalidate();assert(!stamp.Reusable(11,1,7,false));
  assert(Due(100,-1,12)&&!Due(111,100,12)&&Due(112,100,12)&&Due(1,100,12));
  for(size_t count=0;count<=10000;++count){size_t budget=(count+NativeAuditFrames-1)/NativeAuditFrames;assert(budget*NativeAuditFrames>=count);if(count)assert(budget>0);}
  std::mt19937 gen(129);std::string alphabet="abcdefABCDEF0123456789 /\\()_Z";
  for(int n=0;n<20000;++n){std::string path;auto len=gen()%100;for(unsigned i=0;i<len;++i)path+=alphabet[gen()%alphabet.size()];assert(OldKey(path)==Vivify::LegacyMaps::Key(path));}
  for(auto p:{"/levels/4968D (Aether)","//", "C:\\maps\\43a5D", "Golden Hour", "AABBCCDD", "DEADBEEFA", "4ccfb (Rain Simulator)/"})assert(OldKey(p)==Vivify::LegacyMaps::Key(p));
  std::cout<<"R129F proof stamp, cadence, 10,001 audit budgets, 20,007 map keys passed\n";
}
