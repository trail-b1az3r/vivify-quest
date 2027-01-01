#pragma once
#include <string_view>
#include <vector>
#include <string>
#include <algorithm>
namespace Vivify::CompatibilityR132 {
// Match the exact previously audited shader families, not the chart folder.
// A shader name alone is not evidence that the author supplied a GrabPass.
constexpr bool GlassShader(std::string_view n) {
  return n=="Swifter/GlassTerrain" || n=="Swifter/Aether/GlassTerrain";
}
constexpr bool GlassCapture(std::string_view n,std::string_view binding) {
  return GlassShader(n) && binding=="_GrabTexture1";
}
constexpr bool AuthoredOnly(bool glass,bool manual,bool projection) {
  return glass && !manual && !projection;
}
constexpr bool OrderedGeometry(std::string_view n) {
  return n=="Swifter/TriangleExplosion" || n=="Swifter/Aether/TriangleExplosion" ||
    n=="Mawntee/Beat Saber Wireframe 3D-Noise";
}
// Do not change arbitrary equal queues. Preserve the two verified material
// contracts, only when still at the original queue, and never force others.
constexpr int RenderQueue(std::string_view shader,std::string_view material,int q,bool converted) {
  if(shader=="nasafrasa/Stars" && q==2000) return 3000;
  if(converted && shader=="Custom/Unlit" && material=="PalmTreeReflection" && q==2001) return 2002;
  return q;
}
inline bool NativeSceneryContracts(std::vector<std::string> const& shaders) {
  return std::find(shaders.begin(),shaders.end(),"Library/PortalPeek")!=shaders.end() ||
    std::find(shaders.begin(),shaders.end(),"Library/ReflectiveFogPortal")!=shaders.end();
}
inline bool AreaLighting(std::vector<std::string> const& shaders) {
  auto has=[&](std::string_view n){return std::find(shaders.begin(),shaders.end(),n)!=shaders.end();};
  return has("AreaLit/LightMeshClear") && has("AreaLit/LightMesh") && (has("AreaLit/Standard") || has("AreaLit/Projector"));
}
// Only evidence that a shader has geometry/tessellation can authorize the
// scene-eye route; fullscreen/texture-camera-only programs are not enough.
constexpr bool AutomaticSceneEyes(bool complete,bool geometry,bool tessellation) {
  return complete && (geometry || tessellation);
}
}
