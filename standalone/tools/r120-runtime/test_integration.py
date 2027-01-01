#!/usr/bin/env python3
"""Structural checks only: no Unity/Android runtime execution."""
from pathlib import Path
import sys, zipfile
root=Path(__file__).resolve().parents[2]
def read(p): return (root/p).read_text()
def part(s,a,b): return s.split(a,1)[1].split(b,1)[0]
comp=read('src/VivifyComponents.cpp'); eye=read('src/VivifySeparateEye.cpp'); core=read('src/VivifyCore.cpp'); post=read('src/VivifyPostProcessing.cpp'); hooks=read('src/VivifyHooks.cpp'); obj=read('src/VivifyObjectPrefabs.cpp')
binding=part(eye,'bool BeginTextureCameraBindings(', 'void RecoverTextureCameraScopes(')
checks={
 'native binding-only guard is independent of PC donor mode':'protectAuthoredBindings) _importBindingScope = SeparateEye::BeginTextureCameraBindings' in comp and 'UsingPcConversion()' not in binding,
 'binding-only scopes never capture or change shaders':'CaptureMaterials(' not in binding and 'SetMaterials(' not in binding and 'scope.bindings.Capture(camera)' in binding,
 'authored prefab cameras opt in, game mirror registration stays unchanged':'guard->protectAuthoredBindings = true;' in part(obj,'int MakeTextureCamerasSingleView(', 'template <class T>') and 'protectAuthoredBindings' not in part(obj,'void Runtime::ConfigureMirrorCamera(', 'template<class Block>'),
 'guard restores on post render and disable':'if (_importSeparateScope || _importBindingScope) SeparateEye::EndTextureCamera(this);' in comp and 'void SingleViewCameraShaders::OnDisable() { OnPostRender(); }' in comp,
 'stale scopes recovered outside explicit eye and blit pass':'!rendering && blitEye < 0 && !textureScopes.empty()' in eye and 'SeparateEye::RecoverTextureCameraScopes();' in core and 'SeparateEye::RecoverTextureCameraScopes();' in comp,
 'binding-only scopes do not grow the donor reuse pool':'if (textureScopes.back().donors) freeTextureSwaps.push_back' in eye,
 'existing game effect bypass attempts stereo array transfer first':'if (!runtime.CopyStereoRenderTexture(src, dest))' in part(hooks,'if (runtime.ShouldSuppressOriginalImageEffect(self))', 'ImageEffectController_OnRenderImage(self, src, dest);'),
 'main effect temporaries retain color':'desc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);' in part(comp,'auto desc = src->get_descriptor();','auto temp = UnityEngine::RenderTexture::GetTemporary(desc);'),
 'cached ping-pong textures retain color and validate existing memoryless flag':'desc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);' in part(post,'UnityEngine::RenderTexture* Runtime::EnsureCachedBlitTexture(', 'void Runtime::ReleaseRenderTexture') and 'actual._memoryless_k__BackingField.value__ == UnityEngine::RenderTextureMemoryless::None.value__ &&' in post,
 'authored reflection quality and outstanding-job guard retained':'ReflectionBudget::' not in obj and 'probe->get_refreshMode().value__ != 2' in obj and '!probe->IsFinishedRendering(found->second)' in obj,
}
for label,ok in checks.items():
 assert ok,label
 print('PASS:',label)
print(f'{len(checks)}/{len(checks)} structural checks passed')
