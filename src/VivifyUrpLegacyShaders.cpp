#include "VivifyUrpLegacyShaders.hpp"

#ifdef VIVIFY_GAME_1_45_3
#include <array>

#include "VivifyBundleConvert.hpp"
#include "VivifyRuntimeInternal.hpp"
#include "UnityEngine/ColorSpace.hpp"
#include "UnityEngine/QualitySettings.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/RenderGraph.hpp"
#include "UnityEngine/Rendering/ScriptableRenderContext.hpp"
#include "UnityEngine/Rendering/ShaderTagId.hpp"
#include "UnityEngine/Rendering/Universal/Internal/DrawObjectsPass.hpp"
#include "UnityEngine/Rendering/Universal/UniversalCameraData.hpp"
#include "UnityEngine/Rendering/Universal/UniversalLightData.hpp"
#include "UnityEngine/Rendering/Universal/UniversalRenderingData.hpp"

using namespace Vivify;

namespace {
// "Vertex" and "VertexLM" are left out: they read the old vertex light arrays,
// which nothing fills here, so they would draw black. ForwardAdd draws one more
// time per extra light, which URP has no loop for.
// Besides these two, it also adds the names the converter gives a shader's second and later
// passes (BundleConvert::kRepeatedPassTags): URP draws one pass per name.
constexpr std::array<char const*, 2> kLegacyTags{"ForwardBase", "Always"};
// What the old pipeline turned on for a ForwardBase pass. Without
// LIGHTPROBE_SH a surface shader leaves out the ambient light. SHADOWS_DEPTH
// is for the ShadowCaster passes drawn into the scene depth
// (VivifyUrpScreenPass.cpp).
constexpr std::array<char const*, 3> kLegacyKeywords{"DIRECTIONAL", "LIGHTPROBE_SH", "SHADOWS_DEPTH"};

bool active = false;
bool drawFailed = false;
UnityEngine::Light* sun = nullptr;
float nextSunSearch = 0.0f;
UnityEngine::Vector4 savedDirection;
UnityEngine::Vector4 savedColor;
std::array<bool, kLegacyKeywords.size()> savedKeywords{};

bool MapIsPlaying() {
  auto& runtime = Runtime::Instance();
  return runtime.GetCurrentBeatmapData() != nullptr && !runtime.IsResetting();
}

// The light the old pipeline gave the ForwardBase pass: the brightest
// directional one.
UnityEngine::Light* FindSun() {
  UnityEngine::Light* best = nullptr;
  float brightest = 0.0f;
  auto lights = UnityEngine::Object::FindObjectsOfType<UnityEngine::Light*>();
  for (int i = 0; lights && i < lights.size(); i++) {
    auto* light = lights[i];
    if (!IsManagedAlive(light) || !light->get_enabled()) continue;
    if (light->get_type().value__ != UnityEngine::LightType::Directional.value__) continue;
    auto const color = light->get_color();
    float const brightness = light->get_intensity() * std::max({color.r, color.g, color.b});
    if (brightness <= brightest) continue;
    best = light;
    brightest = brightness;
  }
  return best;
}

void SetSun() {
  float const now = UnityEngine::Time::get_unscaledTime();
  if (now >= nextSunSearch || now < nextSunSearch - 1.0f || (sun != nullptr && !IsManagedAlive(sun))) {
    sun = FindSun();
    nextSunSearch = now + 0.5f;
  }
  // The old pipeline's values with no directional light: from the front, black.
  UnityEngine::Vector4 direction(0.0f, 0.0f, 1.0f, 0.0f);
  UnityEngine::Vector4 color(0.0f, 0.0f, 0.0f, 0.0f);
  if (sun != nullptr) {
    auto const forward = sun->get_transform()->get_forward();
    direction = UnityEngine::Vector4(-forward.x, -forward.y, -forward.z, 0.0f);
    if (sun->get_isActiveAndEnabled()) {
      auto const set = sun->get_color();
      float const intensity = sun->get_intensity();
      // Colour times intensity, then to linear: the old pipeline's default.
      UnityEngine::Color lit(set.r * intensity, set.g * intensity, set.b * intensity, intensity);
      if (UnityEngine::QualitySettings::get_activeColorSpace().value__ == UnityEngine::ColorSpace::Linear.value__) {
        lit = lit.get_linear();
      }
      color = UnityEngine::Vector4(lit.r, lit.g, lit.b, lit.a);
    }
  }
  UnityEngine::Shader::SetGlobalVector(StringW("_WorldSpaceLightPos0"), direction);
  UnityEngine::Shader::SetGlobalVector(StringW("_LightColor0"), color);
}

void Start() {
  savedDirection = UnityEngine::Shader::GetGlobalVector(StringW("_WorldSpaceLightPos0"));
  savedColor = UnityEngine::Shader::GetGlobalVector(StringW("_LightColor0"));
  for (size_t i = 0; i < kLegacyKeywords.size(); i++) {
    savedKeywords[i] = UnityEngine::Shader::IsKeywordEnabled(StringW(kLegacyKeywords[i]));
    if (!savedKeywords[i]) UnityEngine::Shader::EnableKeyword(StringW(kLegacyKeywords[i]));
  }
  sun = nullptr;
  nextSunSearch = 0.0f;
  active = true;
  PaperLogger.info("Vivify shaders (URP): drawing the map's old-pipeline shader passes (ForwardBase, Always) too");
}

void Stop() {
  active = false;
  sun = nullptr;
  UnityEngine::Shader::SetGlobalVector(StringW("_WorldSpaceLightPos0"), savedDirection);
  UnityEngine::Shader::SetGlobalVector(StringW("_LightColor0"), savedColor);
  for (size_t i = 0; i < kLegacyKeywords.size(); i++) {
    if (!savedKeywords[i]) UnityEngine::Shader::DisableKeyword(StringW(kLegacyKeywords[i]));
  }
}
}  // namespace

// Both of URP's object passes, opaque and transparent, turn their tag list into
// draw settings here. The added tags are taken off again straight after, so the
// list is the game's own whenever anything else reads it.
MAKE_HOOK_MATCH(DrawObjectsPass_InitRendererLists, &UnityEngine::Rendering::Universal::Internal::DrawObjectsPass::InitRendererLists,
                void, UnityEngine::Rendering::Universal::Internal::DrawObjectsPass* self,
                UnityEngine::Rendering::Universal::UniversalRenderingData* renderingData,
                UnityEngine::Rendering::Universal::UniversalCameraData* cameraData,
                UnityEngine::Rendering::Universal::UniversalLightData* lightData,
                by_ref<UnityEngine::Rendering::Universal::Internal::DrawObjectsPass_PassData*> passData,
                UnityEngine::Rendering::ScriptableRenderContext context,
                UnityEngine::Rendering::RenderGraphModule::RenderGraph* renderGraph, bool useRenderGraph, bool zWriteOff) {
  auto* tags = active && !drawFailed ? self->m_ShaderTagIdList : nullptr;
  int const own = tags != nullptr ? tags->_size : 0;
  if (tags != nullptr) {
    try {
      auto const add = [tags](char const* name) {
        UnityEngine::Rendering::ShaderTagId tag;
        tag._ctor(StringW(name));
        tags->Add(tag);
      };
      for (auto const* name : kLegacyTags) add(name);
      for (auto const* name : BundleConvert::kRepeatedPassTags) add(name);
    } catch (...) {
      drawFailed = true;
      PaperLogger.error("Vivify shaders (URP): could not add the old pipeline's shader passes; objects using them are not drawn");
    }
  }
  DrawObjectsPass_InitRendererLists(self, renderingData, cameraData, lightData, passData, context, renderGraph, useRenderGraph, zWriteOff);
  if (tags != nullptr) tags->_size = own;
}

void UrpLegacyShaders::InstallHooks() { INSTALL_HOOK(PaperLogger, DrawObjectsPass_InitRendererLists); }

void UrpLegacyShaders::Update() {
  bool const wanted = MapIsPlaying();
  if (wanted && !active) Start();
  if (!wanted && active) Stop();
  if (active) SetSun();
}
#endif
