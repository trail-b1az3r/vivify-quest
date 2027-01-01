#!/usr/bin/env python3
"""Structural runtime regression checks; no Unity execution or headset claims."""
from pathlib import Path
root=Path(__file__).resolve().parents[2]
def src(name):return (root/'src'/name).read_text()
def part(s,a,b):return s.split(a,1)[1].split(b,1)[0]
core=src('VivifyCore.cpp');eye=src('VivifySeparateEye.cpp');comp=src('VivifyComponents.cpp');events=src('VivifyEvents.cpp')
update=part(core,'void Runtime::Update()','void Runtime::DetectSongRestart()')
end=part(core,'void Runtime::EndCameraRender(','bool Runtime::ShouldBypassFluxBloom(')
reset=part(core,'void Runtime::ResetRuntime(','void Runtime::FinishPendingReset()')
prepare=part(eye,'void PrepareFrame(','bool TryRender(')
present=part(eye,'bool TryRender(','void NoteUrpPostPass(')
checks={
 'callback end only leaves render scope':'_lifecycle.LeaveRender()' in end and 'FinishPendingReset()' not in end,
 'update consumes pending reset and returns before background or gameplay work':'if (_pendingResetMode.has_value()) { FinishPendingReset(); return; }' in update and update.index('FinishPendingReset()')<update.index('AudioLink::Tick()'),
 'pending retirement cannot be destroyed by another reset request':'if (_pendingResetMode.has_value() || _lifecycle.RenderDepth() != 0)' in reset,
 'native live reset releases image command buffer before owned resources':reset.index('ReleaseImageBlitCommandBuffer(true)')<reset.index('for (auto& [id, prefab] : _livePrefabs)'),
 'old native Flux objects are deactivated before deferred destroy':'bool const retireFlux = !UsingPcConversion()' in reset and reset.index('prefab.gameObject->SetActive(false)')<reset.index('UnityEngine::Object::Destroy(prefab.gameObject)'),
 'seek consumes expired texture events without allocating them':'liveTextureEvents.try_emplace' in events and 'liveTextureEvents.erase(id)' in events and 'found->second != customEventData) continue;' in events,
 'historical stateful dispatch retained':'DispatchEvent(type, customEventData, *json);' in events,
 'staging copies before frame commit and culling suppression':prepare.index('UnityEngine::Graphics::CopyTexture')<prepare.index('completedFrame.Complete()')<prepare.index('main->set_cullingMask(0)'),
 'presentation no longer allocates or copies per eye':'staging->IsCreated()' in present and 'ApplyBlits(staging.ptr(), source' in present and 'Graphics::CopyTexture' not in present,
 'explicit eye callback does not nest main effect state':'ownMainEffectState = !SeparateEye::IsRenderingEye()' in comp and 'if (ownMainEffectState) mainEffectController->OnPreRender()' in comp and 'if (ownMainEffectState) mainEffectController->OnPostRender()' in comp,
 'wireframe sources cannot use native flat or perspective-empty substitute':eye.count('WireframePolicy::Shader(original->second.shader)')>=2,
 'real-use donor validation remains intact':'eye donor shader is unsupported: ' in eye and 'missing donor shader identity: ' in eye,
}
for name,passed in checks.items():
 assert passed,name
 print('PASS:',name)
print(f'{len(checks)}/{len(checks)} structural checks passed')
