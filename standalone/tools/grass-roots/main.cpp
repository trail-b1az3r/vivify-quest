#include "VivifyGrassRoots.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::GrassRoots;
static Corner C(float x,float z){return {{x,0,z},{0,1,0},{1,0,0,1}};}
int main(){
  std::array<Corner,3> t{C(0,0),C(1,0),C(0,1)};
  size_t tests=0;
  for(unsigned n=1;n<=64;++n){size_t count=0;Generate(t,n,[&](auto const& v){++count;assert(v[0].root.position==v[1].root.position&&v[1].root.position==v[2].root.position);assert(v[0].root.position[0]>=0&&v[0].root.position[2]>=0&&v[0].root.position[0]+v[0].root.position[2]<=1.00001f);assert(v[2].bladeUV[1]==1);++tests;});assert(count==n*n);
    std::array<int32_t,3> tri{0,1,2};auto roots=Bake(t,tri,n);assert(roots.size()==n*(n+1)/2);for(auto const& r:roots)assert(r.normal[1]==1.f);}
  std::array<int32_t,6> repeat{0,1,2,0,1,2};assert(Bake(t,repeat,5).size()==15);
  std::array<Corner,4> square{C(0,0),C(1,0),C(0,1),C(1,1)};
  std::array<int32_t,6> shared{0,1,2,1,0,3};auto roots=Bake(square,shared,5);assert(roots.size()<30);assert(roots.size()>15);
  auto key=Fingerprint(square,shared,5);assert(key!=Fingerprint(square,shared,4));
  auto path=std::filesystem::temp_directory_path()/"vivify-r77-grass-test"/"roots.bin";assert(WriteCache(path,key,roots));std::vector<Corner> read;assert(ReadCache(path,key,read));assert(read.size()==roots.size()&&std::memcmp(read.data(),roots.data(),roots.size()*sizeof(Corner))==0);assert(!ReadCache(path,key+1,read));
  {std::fstream f(path,std::ios::in|std::ios::out|std::ios::binary);f.seekp(sizeof(CacheHeader)+1);char c=42;f.write(&c,1);}assert(!ReadCache(path,key,read));std::filesystem::remove_all(path.parent_path());
  assert(Factor(5)==5&&Factor(0)==0&&Factor(1.25f)==0&&Factor(65)==0);bool bad=false;try{std::array<int32_t,3> ix{0,1,7};Bake(t,ix,5);}catch(...){bad=true;}assert(bad);
  // 80% of original blades, not 80% of tessellation. Keep exact source data.
  std::vector<Corner> grid;for(int x=0;x<200;++x)for(int z=0;z<200;++z)grid.push_back(C(x*.25f,z*.25f));
  auto subset=grid,again=grid;ThinTo80Percent(subset);ThinTo80Percent(again);
  assert(subset.size()>31600&&subset.size()<32400&&subset.size()==again.size());
  assert(std::memcmp(subset.data(),again.data(),subset.size()*sizeof(Corner))==0);
  size_t cursor=0;for(auto const& r:subset){while(cursor<grid.size()&&std::memcmp(&grid[cursor],&r,sizeof(Corner)))++cursor;assert(cursor<grid.size());++cursor;}
  std::vector<Corner> single{C(0,0)};ThinTo80Percent(single);assert(single.size()==1);
  std::cout<<"R108 density: "<<subset.size()<<" / "<<grid.size()<<" original roots retained; stable subset and single-root guard passed\n";
  std::cout<<tests<<" prototype candidates; 64 verified half-open grids; seam dedup, factor validation, cache identity, roundtrip and corruption checks passed\n";
}
