// Host-only verification: the launch progress observer is observational.
#include "VivifyBundleConvert.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>
using namespace Vivify::BundleConvert;
std::vector<char> Read(std::filesystem::path const& p){std::ifstream in(p,std::ios::binary);assert(in);return {std::istreambuf_iterator<char>(in),{}};}
int main(int argc,char** argv){
  if(argc!=3){std::cerr<<"usage: test_progress <Windows bundle> <temporary output directory>\n";return 2;}
  std::filesystem::path dir=argv[2];std::filesystem::create_directories(dir);
  ShaderConversionOptions options;options.skipQuestUnusedVariants=true;options.preserveInstancingVariants=true;options.preserveProceduralVariants=true;
  auto plain=dir/"plain.vivify",observed=dir/"observed.vivify",throwing=dir/"throwing.vivify";
  auto base=ConvertShadersToGles(argv[1],plain.string(),options);assert(base.ok());
  size_t events=0,previousNode=0,previousDone=0,lastNode=0,lastNodes=0,completed=0;
  options.progress=[&](size_t node,size_t nodes,size_t done,size_t total){
    assert(nodes>0&&node<=nodes&&done<=total);
    if(events){assert(node>=previousNode);if(node==previousNode)assert(done>=previousDone);}
    ++events;previousNode=lastNode=node;previousDone=done;lastNodes=nodes;if(total&&done==total)completed+=total;
  };
  auto result=ConvertShadersToGles(argv[1],observed.string(),options);assert(result.ok());
  assert(events>1&&lastNode==lastNodes&&completed>=static_cast<size_t>(result.shadersSeen));
  assert(Read(plain)==Read(observed));assert(base.shadersTranslated==result.shadersTranslated&&base.programsTranslated==result.programsTranslated);
  options.progress=[](size_t,size_t,size_t,size_t){throw std::runtime_error("test observer failure");};
  auto rejected=ConvertShadersToGles(argv[1],throwing.string(),options);assert(rejected.ok());assert(Read(plain)==Read(throwing));
  std::cout<<"PASS "<<argv[1]<<": "<<result.shadersTranslated<<"/"<<result.shadersSeen<<" shaders; "<<events<<" real progress events; output byte-identical with and without observer (including throwing observer).\n";
}
