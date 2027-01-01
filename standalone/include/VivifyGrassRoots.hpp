#include "VivifyPackedCache.hpp"
#pragma once
// Uniform three-corner tessellation root baker. The triangle's first corner
// is used by the proven GS. Only the half-open barycentric grid is necessary:
// the two emitted microtriangle orientations share roots. Dedup across the
// entire submesh, not per face. Retain the first interpolated basis at seams.
#include <array>
#include <cstdint>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <vector>
#include <span>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <utility>
namespace Vivify::GrassRoots {
struct Corner { std::array<float,3> position, normal; std::array<float,4> tangent; };
static_assert(sizeof(Corner)==40);
struct Vertex { Corner root; std::array<float,2> bladeUV; };
inline constexpr uint64_t kMaxRoots = 8'000'000; // reject impossible allocations, never thin a mesh
inline constexpr char kCacheVersion[]="grass-roots-v3-half-open-q5-density80";
inline Corner Interpolate(std::array<Corner,3> const& t,float a,float b,float c) {
  Corner result{};
  for(int i=0;i<3;++i) {
    result.position[i]=t[0].position[i]*a+t[1].position[i]*b+t[2].position[i]*c;
    result.normal[i]=t[0].normal[i]*a+t[1].normal[i]*b+t[2].normal[i]*c;
  }
  for(int i=0;i<4;++i) result.tangent[i]=t[0].tangent[i]*a+t[1].tangent[i]*b+t[2].tangent[i]*c;
  return result;
}
inline Corner InterpolateGrid(std::array<Corner,3> const& t,unsigned n,unsigned i,unsigned j) {
  // Use weighted sums before division; rounding an edge independently can
  // otherwise create two keys for the same shared root.
  Corner r{}; auto mix=[&](auto a,auto b,auto c){return float((double(a)*(n-i-j)+double(b)*i+double(c)*j)/n);};
  for(int k=0;k<3;++k){r.position[k]=mix(t[0].position[k],t[1].position[k],t[2].position[k]);r.normal[k]=mix(t[0].normal[k],t[1].normal[k],t[2].normal[k]);}
  for(int k=0;k<4;++k)r.tangent[k]=mix(t[0].tangent[k],t[1].tangent[k],t[2].tangent[k]);
  return r;
}
// Compatibility with the R76 prototype test (per-microtriangle candidates).
template<class Emit> void Generate(std::array<Corner,3> const& t,unsigned n,Emit&& emit) {
  if(n==0||n>64) throw std::invalid_argument("invalid hardware tessellation factor");
  auto root=[&](unsigned i,unsigned j){auto p=InterpolateGrid(t,n,i,j);emit(std::array<Vertex,3>{{{p,{0,0}},{p,{1,0}},{p,{.5f,1}}}});};
  for(unsigned i=0;i<n;++i)for(unsigned j=0;j<n-i;++j){root(i,j);if(j+1<n-i)root(i+1,j);}
}
struct Key { std::array<int64_t,3> p; bool operator==(Key const&) const=default; };
struct KeyHash { size_t operator()(Key const& key) const {uint64_t h=14695981039346656037ull;for(auto v:key.p){h^=uint64_t(v);h*=1099511628211ull;}return size_t(h);} };
inline Key RootKey(Corner const& p){Key k{};for(int i=0;i<3;++i){double v=double(p.position[i])*100000.;if(!std::isfinite(v)||std::abs(v)>1e17)throw std::runtime_error("invalid grass position");k.p[i]=std::llround(v);}return k;}
inline bool Finite(Corner const& p){for(auto x:p.position)if(!std::isfinite(x))return false;for(auto x:p.normal)if(!std::isfinite(x))return false;for(auto x:p.tangent)if(!std::isfinite(x))return false;return true;}
inline unsigned Factor(float value){if(!std::isfinite(value)||value<1||value>64||std::abs(value-std::round(value))>1e-4)return 0;return unsigned(std::round(value));}
inline std::vector<Corner> Bake(std::span<Corner const> vertices,std::span<int32_t const> indices,unsigned n) {
  if(!n||n>64||indices.empty()||indices.size()%3||vertices.empty())throw std::invalid_argument("unsupported grass topology/factor");
  uint64_t estimate=uint64_t(indices.size()/3)*n*(n+1)/2;
  if(estimate>kMaxRoots*4)throw std::runtime_error("grass candidate allocation unsafe");
  std::unordered_set<Key,KeyHash> seen;std::vector<Corner> roots;
  auto reserve=std::min<uint64_t>(estimate/2+1,kMaxRoots);seen.reserve(reserve);roots.reserve(reserve);
  for(size_t t=0;t<indices.size();t+=3){std::array<Corner,3> tri{};
    for(int c=0;c<3;++c){auto ix=indices[t+c];if(ix<0||size_t(ix)>=vertices.size()||!Finite(vertices[ix]))throw std::runtime_error("invalid grass source vertex");tri[c]=vertices[ix];}
    for(unsigned i=0;i<n;++i)for(unsigned j=0;j<n-i;++j){auto root=InterpolateGrid(tri,n,i,j);if(seen.emplace(RootKey(root)).second){if(roots.size()>=kMaxRoots)throw std::runtime_error("grass allocation unsafe");roots.push_back(root);}}
  }
  return roots;
}
// Keep original root positions, normals, tangents and shader random seeds.
// A stable position hash selects ~80% of the deduplicated blades, not 80%
// of the tessellation factor (which would remove ~36% of the blades).
inline uint64_t DensityHash(Key const& k){
  uint64_t h=0x9e3779b97f4a7c15ull;
  for(auto p:k.p){uint64_t z=uint64_t(p)+h+0x9e3779b97f4a7c15ull;z=(z^(z>>30))*0xbf58476d1ce4e5b9ull;z=(z^(z>>27))*0x94d049bb133111ebull;h=z^(z>>31);}
  return h;
}
inline void ThinTo80Percent(std::vector<Corner>& roots){
  if(roots.size()<=1)return;
  auto first=roots.front();
  std::erase_if(roots,[](Corner const& r){return DensityHash(RootKey(r))%5==0;});
  if(roots.empty())roots.push_back(first);
}
inline uint64_t HashBytes(uint64_t h,void const* p,size_t size){auto b=static_cast<uint8_t const*>(p);for(size_t i=0;i<size;++i){h^=b[i];h*=1099511628211ull;}return h;}
inline uint64_t Fingerprint(std::span<Corner const> vertices,std::span<int32_t const> indices,unsigned n){uint64_t h=HashBytes(14695981039346656037ull,kCacheVersion,sizeof(kCacheVersion));h=HashBytes(h,&n,sizeof(n));uint64_t v=vertices.size(),i=indices.size();h=HashBytes(h,&v,sizeof(v));h=HashBytes(h,&i,sizeof(i));h=HashBytes(h,vertices.data(),vertices.size_bytes());return HashBytes(h,indices.data(),indices.size_bytes());}
// Compact root cache: no Unity objects, no donor data. Content identity includes
// topology, all source basis attributes, factor and policy version. Commit last.
struct CacheHeader {uint64_t magic,source,count,checksum;};
inline constexpr uint64_t kMagic=0x3253544f4f524756ull;
inline bool ReadCache(std::filesystem::path const& path,uint64_t key,std::vector<Corner>& roots){try{
  auto v=PackedCache::Get(path);if(!v||v->size<sizeof(CacheHeader))return false;auto size=v->size;
  std::ifstream in(v->path,std::ios::binary);in.seekg(static_cast<std::streamoff>(v->offset));CacheHeader h{};in.read(reinterpret_cast<char*>(&h),sizeof(h));
  if(!in||h.magic!=kMagic||h.source!=key||h.count==0||h.count>kMaxRoots||size!=sizeof(h)+h.count*sizeof(Corner))return false;
  std::vector<Corner> data(static_cast<size_t>(h.count));in.read(reinterpret_cast<char*>(data.data()),data.size()*sizeof(Corner));
  if(!in||HashBytes(key,data.data(),data.size()*sizeof(Corner))!=h.checksum||!std::all_of(data.begin(),data.end(),Finite))return false;
  roots=std::move(data);return true;
}catch(...){return false;}}
inline bool WriteCache(std::filesystem::path const& path,uint64_t key,std::span<Corner const> roots){try{
  if(roots.empty()||roots.size()>kMaxRoots)return false;
  if(auto packed=PackedCache::Logical(path)){CacheHeader h{kMagic,key,roots.size(),HashBytes(key,roots.data(),roots.size_bytes())};return PackedCache::Append(*packed,sizeof(h)+roots.size_bytes(),[&](std::ostream& out){out.write(reinterpret_cast<char const*>(&h),sizeof(h));out.write(reinterpret_cast<char const*>(roots.data()),roots.size_bytes());return out.good();});}
  std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec)return false;
  auto tmp=path;tmp+=".pending";std::ofstream out(tmp,std::ios::binary|std::ios::trunc);CacheHeader h{kMagic,key,roots.size(),HashBytes(key,roots.data(),roots.size_bytes())};out.write(reinterpret_cast<char const*>(&h),sizeof(h));out.write(reinterpret_cast<char const*>(roots.data()),roots.size_bytes());out.flush();out.close();if(!out){std::filesystem::remove(tmp,ec);return false;}std::filesystem::rename(tmp,path,ec);if(ec){std::filesystem::remove(tmp,ec);return false;}return true;
}catch(...){return false;}}
}
