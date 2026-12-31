#include "VivifyUrpScreenPass.hpp"

#ifdef VIVIFY_GAME_1_45_3
#include <algorithm>
#include <string>

#include "VivifyRuntimeInternal.hpp"
#include "GlobalNamespace/MainEffectPostRenderPass.hpp"
#include "System/Collections/Generic/List_1.hpp"
#include "UnityEngine/Rendering/CommandBufferHelpers.hpp"
#include "UnityEngine/Rendering/ContextContainer.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/AccessFlags.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/BaseRenderFunc_2.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/IUnsafeRenderGraphBuilder.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/RenderGraph.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/RenderGraphBuilders.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/TextureHandle.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/UnsafeGraphContext.hpp"
#include "UnityEngine/Rendering/RenderGraphModule/UnsafeRenderGraphPass_1.hpp"
#include "UnityEngine/Rendering/Universal/CameraData.hpp"
#include "UnityEngine/Rendering/Universal/RenderPassEvent.hpp"
#include "UnityEngine/Rendering/Universal/RenderingData.hpp"
#include "UnityEngine/Rendering/Universal/ScriptableRenderPass.hpp"
#include "UnityEngine/Rendering/Universal/ScriptableRenderer.hpp"
#include "UnityEngine/Rendering/Universal/UniversalCameraData.hpp"
#include "UnityEngine/Rendering/Universal/UniversalResourceData.hpp"
#include "UnityEngine/Rendering/UnsafeCommandBuffer.hpp"

using namespace Vivify;
namespace RG = UnityEngine::Rendering::RenderGraphModule;
namespace URP = UnityEngine::Rendering::Universal;

namespace {
using GamePass = GlobalNamespace::MainEffectPostRenderPass;
using PassData = GlobalNamespace::MainEffectPostRenderPass_PassData;
using RenderFunc = RG::BaseRenderFunc_2<PassData*, RG::UnsafeGraphContext*>;

// A second instance of the game's pass class. RecordRenderGraph and the drawing
// function are hooked, so for this instance neither does the game's work: the
// class only lends its types, which URP needs to know.
SafePtr<GamePass> ownPass;
SafePtr<RenderFunc> renderFunc;
// URP records and runs one camera's passes before setting up the next one's.
// Both only compared, never dereferenced.
UnityEngine::Camera* camera = nullptr;
PassData* ownData = nullptr;
int gamePassFrame = -10;
int drawnFrame = -10;
bool failed = false;
bool reportedDrawn = false;
bool reportedNoTexture = false;
bool reportedOtherCamera = false;
int skippedCameras = 0;

int Frame() { return UnityEngine::Time::get_frameCount(); }

void Fail(char const* where, std::string const& why) {
  failed = true;
  PaperLogger.error("Vivify screen effects (URP): {} failed ({}); a map's screen effects are not shown until the game restarts",
                    where, why);
}

std::string PassNames(System::Collections::Generic::List_1<URP::ScriptableRenderPass*>* queue) {
  std::string names;
  for (int i = 0; i < queue->_size; i++) {
    auto* pass = queue->_items[i];
    if (pass == nullptr) continue;
    names += fmt::format("{}{}@{}", names.empty() ? "" : ", ", reinterpret_cast<Il2CppObject*>(pass)->klass->name,
                         pass->get_renderPassEvent().value__);
  }
  return names;
}

void AddPass(URP::ScriptableRenderer* renderer) {
  auto* queue = renderer->m_ActiveRenderPassQueue;
  if (queue == nullptr) return;
  if (!ownPass) {
    ownPass = GamePass::New_ctor(URP::RenderPassEvent::BeforeRenderingPostProcessing);
    // Without it the camera may draw straight into the headset's image, which
    // no effect can read.
    ownPass->set_requiresIntermediateTexture(true);
    auto* method = i2c::metadata_getter<&GlobalNamespace::MainEffectPostRenderPass___c::_RecordRenderGraph_b__2_0>::method_info();
    if (method == nullptr) throw std::runtime_error("the game's draw function was not found");
    renderFunc = RenderFunc::New_ctor(GlobalNamespace::MainEffectPostRenderPass___c::New_ctor(),
                                      System::IntPtr(const_cast<void*>(static_cast<void const*>(method))));
    PaperLogger.info("Vivify screen effects (URP): the game's post-processing pass is not running for the main camera; "
                     "drawing them in a pass of Vivify's own. The camera's passes: {}", PassNames(queue));
  }
  // Before the game's post-processing, which may write straight to the
  // headset's image, but never before the transparent objects.
  int constexpr afterScene = 500;  // RenderPassEvent.AfterRenderingTransparents
  int event = 550;                 // RenderPassEvent.BeforeRenderingPostProcessing
  for (int i = 0; i < queue->_size; i++) {
    auto* pass = queue->_items[i];
    if (pass == nullptr) continue;
    std::string_view const name = reinterpret_cast<Il2CppObject*>(pass)->klass->name;
    if (name.find("PostProcess") == std::string_view::npos && name.find("MainEffect") == std::string_view::npos) continue;
    int const other = pass->get_renderPassEvent().value__;
    if (other >= afterScene) event = std::min(event, other);
  }
  ownPass->set_renderPassEvent(URP::RenderPassEvent(event));
  // First, because URP's sort keeps the order of passes with the same event.
  queue->Insert(0, ownPass.ptr());
}

void Record(RG::RenderGraph* graph, UnityEngine::Rendering::ContextContainer* frameData) {
  auto* resources = frameData->Get<URP::UniversalResourceData*>();
  auto color = resources->get_activeColorTexture();
  if (resources->get_isActiveTargetBackBuffer() || !color.IsValid()) {
    if (!reportedNoTexture) {
      reportedNoTexture = true;
      PaperLogger.warn("Vivify screen effects (URP): the main camera has no colour texture to draw into; "
                       "a map's screen effects are not shown");
    }
    return;
  }
  PassData* data = nullptr;
  auto* builder = reinterpret_cast<RG::RenderGraphBuilders*>(
      graph->AddUnsafePass<PassData*>(StringW("Vivify Screen Effects"), by_ref<PassData*>(data), StringW("Vivify"), 0));
  data->activeColorTexture = color;
  // The builder's own SetRenderFunc does just this.
  reinterpret_cast<RG::UnsafeRenderGraphPass_1<PassData*>*>(builder->m_RenderPass)->renderFunc = renderFunc.ptr();
  builder->UseTexture(by_ref<RG::TextureHandle const>(color), RG::AccessFlags::ReadWrite);
  builder->AllowPassCulling(false);
  builder->AllowGlobalStateModification(true);
  builder->Dispose();
  ownData = data;
}
}  // namespace

MAKE_HOOK_MATCH(ScriptableRenderer_AddRenderPasses, &URP::ScriptableRenderer::AddRenderPasses, void,
                URP::ScriptableRenderer* self, by_ref<URP::RenderingData> renderingData) {
  try {
    ownData = nullptr;
    // Not cameraData.get_camera(): it returns a reference, which the managed
    // call has already followed, so reading through it again gave a pointer
    // that was never the main camera, and no effect was ever drawn.
    auto* frameData = renderingData->frameData;
    auto* cameraData = frameData != nullptr ? frameData->Get<URP::UniversalCameraData*>() : nullptr;
    camera = cameraData != nullptr ? cameraData->___camera.unsafe_ptr() : nullptr;
  } catch (CSharpException const& ex) {
    camera = nullptr;
    Fail("finding the camera", ExceptionText(ex));
  } catch (...) {
    camera = nullptr;
    Fail("finding the camera", "unknown error");
  }
  ScriptableRenderer_AddRenderPasses(self, renderingData);
  try {
    auto& runtime = Runtime::Instance();
    bool const effects = runtime.HasScreenEffects(0);
    if (!UrpScreenPass::IsMainCamera()) {
      if (effects && !reportedOtherCamera && drawnFrame < Frame() - 120 && ++skippedCameras >= 240) {
        reportedOtherCamera = true;
        auto* main = VivifyMainCamera();
        PaperLogger.warn("Vivify screen effects (URP): not drawn for 240 cameras; URP is drawing '{}', the main camera is '{}'",
                         IsManagedAlive(camera) ? std::string(camera->get_name()) : std::string("<unknown>"),
                         IsManagedAlive(main) ? std::string(main->get_name()) : std::string("<none>"));
      }
      return;
    }
    // The game's pass, when it runs, runs every frame.
    if (gamePassFrame >= Frame() - 1) return;
    if (!effects || failed) {
      runtime.RecordScreenEffects(nullptr, nullptr, 0);  // still frees last frame's temporaries
      return;
    }
    AddPass(self);
  } catch (CSharpException const& ex) {
    Fail("adding the pass", ExceptionText(ex));
  } catch (std::exception const& ex) {
    Fail("adding the pass", ex.what());
  } catch (...) {
    Fail("adding the pass", "unknown error");
  }
}

MAKE_HOOK_MATCH(MainEffectPostRenderPass_RecordRenderGraph, &GamePass::RecordRenderGraph, void, GamePass* self,
                RG::RenderGraph* renderGraph, UnityEngine::Rendering::ContextContainer* frameData) {
  if (!ownPass || self != ownPass.ptr()) {
    MainEffectPostRenderPass_RecordRenderGraph(self, renderGraph, frameData);
    return;
  }
  try {
    Record(renderGraph, frameData);
  } catch (CSharpException const& ex) {
    Fail("recording the pass", ExceptionText(ex));
  } catch (std::exception const& ex) {
    Fail("recording the pass", ex.what());
  } catch (...) {
    Fail("recording the pass", "unknown error");
  }
}

void UrpScreenPass::InstallHooks() {
  INSTALL_HOOK(PaperLogger, ScriptableRenderer_AddRenderPasses);
  INSTALL_HOOK(PaperLogger, MainEffectPostRenderPass_RecordRenderGraph);
}

UnityEngine::Camera* UrpScreenPass::CurrentCamera() { return camera; }

bool UrpScreenPass::IsMainCamera() {
  auto* main = VivifyMainCamera();
  return camera != nullptr && main != nullptr && camera == main;
}

bool UrpScreenPass::GamePassRunning() {
  gamePassFrame = Frame();
  return drawnFrame != gamePassFrame;
}

// TextureHandle converts to four types through methods that differ only in what
// they return, and the generated wrappers look all four up by name and
// parameter: each gets the first, which returns a RenderTargetIdentifier. Its
// numbers, read as a texture, crashed the game on every map. The method is chosen by its return type here, and its result checked.
UnityEngine::RenderTexture* UrpScreenPass::ColorTexture(PassData* data) {
  static auto* const textureClass = i2c::class_of<UnityEngine::RenderTexture*>();
  static MethodInfo const* const convert = [] {
    void* iterator = nullptr;
    while (auto* method = i2c::functions::class_get_methods(i2c::class_of<RG::TextureHandle>(), &iterator)) {
      if (std::string_view(method->name) == "op_Implicit" && method->parameters_count == 1 &&
          i2c::functions::class_from_il2cpp_type(method->return_type) == textureClass) return method;
    }
    return static_cast<MethodInfo const*>(nullptr);
  }();
  if (convert == nullptr) throw std::runtime_error("the conversion of a texture handle to a texture was not found");
  auto* color = cordl_internals::RunMethodRethrow<UnityEngine::RenderTexture*>(nullptr, convert, data->activeColorTexture);
  if (color != nullptr && !i2c::functions::class_is_assignable_from(textureClass, reinterpret_cast<Il2CppObject*>(color)->klass))
    throw std::runtime_error("the camera's colour texture is not a render texture");
  return color;
}

bool UrpScreenPass::Execute(PassData* data, RG::UnsafeGraphContext* context) {
  if (data == nullptr || data != ownData) return false;
  ownData = nullptr;
  try {
    auto* commands = UnityEngine::Rendering::CommandBufferHelpers::GetNativeCommandBuffer(context->cmd);
    auto* color = ColorTexture(data);
    if (!IsManagedAlive(color)) {
      if (!reportedNoTexture) {
        reportedNoTexture = true;
        PaperLogger.warn("Vivify screen effects (URP): the main camera's colour texture is not a render texture; "
                         "a map's screen effects are not shown");
      }
      return true;
    }
    Runtime::Instance().RecordScreenEffects(commands, color, 0);
    drawnFrame = Frame();
    if (!reportedDrawn) {
      reportedDrawn = true;
      PaperLogger.info("Vivify screen effects (URP): drawn into '{}' ({}x{}, {} layer(s), {}x MSAA)",
                       std::string(color->get_name()), color->get_width(), color->get_height(), color->get_volumeDepth(),
                       color->get_antiAliasing());
    }
  } catch (CSharpException const& ex) {
    Fail("drawing", ExceptionText(ex));
  } catch (std::exception const& ex) {
    Fail("drawing", ex.what());
  } catch (...) {
    Fail("drawing", "unknown error");
  }
  return true;
}
#endif
