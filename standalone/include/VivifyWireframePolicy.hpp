#pragma once
#include <string_view>
#include <initializer_list>
namespace Vivify::WireframePolicy {
constexpr bool Shader(std::string_view name) {
  return name == "Wireframe (Geometry Shader)" || name == "VR/SpatialMapping/Wireframe" ||
         name == "Custom/SpatialMapping/Wireframe";
}
constexpr bool DonorShader(std::string_view name) {
  for (auto prefix : {std::string_view("__VivifyEye0__/"), std::string_view("__VivifyEye1__/"), std::string_view("__VivifyMono__/")}) {
    if (name.starts_with(prefix)) return Shader(name.substr(prefix.size()));
  }
  return false;
}
constexpr bool MonoSceneDonor(bool requested, bool single, bool isolated, int eye, bool blit, bool perspective, std::string_view name) {
  return requested && single && isolated && eye >= 0 && !blit && !perspective && Shader(name);
}
}
