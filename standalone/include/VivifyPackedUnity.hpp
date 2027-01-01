#pragma once
#include "VivifyPackedCache.hpp"
#include "UnityEngine/AssetBundle.hpp"
namespace Vivify::PackedUnity {
inline auto Load(std::string const& p){
  if(auto v=PackedCache::Get(p);v && PackedCache::Logical(p))return UnityEngine::AssetBundle::LoadFromFile_Internal(StringW(v->path),0,v->offset);
  return UnityEngine::AssetBundle::LoadFromFile(StringW(p));
}
inline auto LoadAsync(std::string const& p){
  if(auto v=PackedCache::Get(p);v && PackedCache::Logical(p))return UnityEngine::AssetBundle::LoadFromFileAsync_Internal(StringW(v->path),0,v->offset);
  return UnityEngine::AssetBundle::LoadFromFileAsync(StringW(p));
}
}
