#pragma once

// Screen effects (Blit events) on Beat Saber 1.45.3 and later. Vivify drew them
// inside the game's own post-processing pass, which does not run in every
// setup. When it did not run, Vivify now adds a pass of its own to the main
// camera, after the scene and before any post-processing.
namespace UnityEngine {
class Camera;
class RenderTexture;
}
namespace UnityEngine::Rendering {
class CommandBuffer;
}
namespace UnityEngine::Rendering::RenderGraphModule {
class UnsafeGraphContext;
}
namespace GlobalNamespace {
class MainEffectPostRenderPass_PassData;
}

namespace Vivify::UrpScreenPass {
void InstallHooks();
// Whether URP is drawing the main camera now.
bool IsMainCamera();
// The camera URP is drawing. Only for comparing.
UnityEngine::Camera* CurrentCamera();
// The game's post-processing pass is running for the main camera. Returns false
// when Vivify's own pass has already drawn this frame's effects.
bool GamePassRunning();
// The camera's colour texture, or null. Only while a pass is executed.
UnityEngine::RenderTexture* ColorTexture(GlobalNamespace::MainEffectPostRenderPass_PassData* data);
// Whether URP is drawing both eyes at once into the current camera's picture.
bool DrawsBothEyes();
// Turns two-eye drawing back on in the frame's commands. CommandBuffer.Blit
// can turn it off, and URP turns it on only once per camera: without this
// everything drawn after a blit, the final image included, was black.
void RestoreBothEyes(UnityEngine::Rendering::CommandBuffer* commands);
// Draws the effects if this is Vivify's own pass; false for the game's.
bool Execute(GlobalNamespace::MainEffectPostRenderPass_PassData* data,
             UnityEngine::Rendering::RenderGraphModule::UnsafeGraphContext* context);
}  // namespace Vivify::UrpScreenPass
