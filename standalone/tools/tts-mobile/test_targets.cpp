#include "VivifySerializedFile.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
std::vector<uint8_t> Read(char const* path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
int main(int argc,char** argv){
  assert(argc==3||argc==4);auto pc=Read(argv[1]);auto native=Read(argv[2]);assert(!pc.empty()&&!native.empty());auto patched=pc;
  assert(SerializedFileParse::ApplyTtsMobileTargets(patched.data(),patched.size())==2);
  assert(patched.size()==pc.size());size_t changed=0,first=0,last=0;
  for(size_t i=0;i<pc.size();i++)if(pc[i]!=patched[i]){if(!changed)first=i;last=i;changed++;}
  assert(changed==5);auto twice=patched;assert(!SerializedFileParse::ApplyTtsMobileTargets(twice.data(),twice.size())&&twice==patched);
  auto original=native;assert(!SerializedFileParse::ApplyTtsMobileTargets(native.data(),native.size())&&native==original);
  for(auto at:{first,last}){auto rejected=pc;rejected[at]=255;auto before=rejected;assert(!SerializedFileParse::ApplyTtsMobileTargets(rejected.data(),rejected.size())&&rejected==before);}
  if(argc==4){std::ofstream out(argv[3],std::ios::binary);out.write(reinterpret_cast<char const*>(patched.data()),patched.size());}
  std::cout<<"two exact PC targets changed; five bytes changed; native and malformed profiles untouched\n";
}
