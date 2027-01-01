"""R139F integration guards, not an Android runtime/device test."""
from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(p):return (r/p).read_text()
h=read('include/VivifyShaderPerformanceR138.hpp');c=read('src/VivifyComponents.cpp');p=read('src/VivifyPostProcessing.cpp');b=read('src/VivifyCameraBindings.cpp');m=read('src/VivifyMirrorProbe.cpp')
checks={
 'cache 79': 'kShaderConversionVersion = 79' in read('include/VivifyBundleConvert.hpp'),
 'canonical integer loop': 'r.integerLoops=CanonicalizeIntegerLoops(f)' in h,
 'boundary raw materialization': 'if(preserveLiveOut)' in h and ' = floatBitsToInt(vivify_fp_' in h,
 'original scopes': 'body.replace(p,10,prefix)' in h,
 'nested break proof': 'tok[i-4].text!="while"' in h,
 'integer overflow excluded': 'bound.size()>8' in h,
 'one-sided compositor': 'if(boundary==Boundary::PreOnly)' in c and 'if(boundary==Boundary::PostOnly)' in c,
 'keep original two-sided compositor': 'runtime.ApplyBlits(src, temp.unsafePtr(), cameraName, 1);' in c and 'renderMain(temp.unsafePtr(), temp2.unsafePtr());' in c,
 'main-effect lifecycle preserved': 'beginMain();renderMain(temp.unsafePtr(),dest);endMain();return;' in c and 'beginMain();renderMain(src,temp2.unsafePtr());endMain();' in c,
 'native and explicit eyes excluded': '!cheapFlux && cameraName=="_Main" && !SeparateEye::IsRenderingEye()' in c and 'runtime.UsingPcConversion(),true,src!=dest' in c,
 'actual image contract': 'a.get_depthStencilFormat().value__' in c and 'a._flags.value__==fixed._flags.value__' in c,
 'multiview direct input only on exact proof': 'CanCopyStereoArray(src,main)' in p and 'SeparateEye::CanUseNativeMaterial(single->data.material)' in p,
 'single main only': 'single->data.targets.size()==1' in p,
 'fallback scratch transfer': 'if(!directInput&&!QueueStereoArrayCopy(cb, src, main))' in p,
 'mirror scans after actual draw': 'if (!Wanted() || !IsManagedAlive(eyeTexture)) return;' in m,
 'all camera binding restoration remains': 'DepthParamIds()[i]' in b and 'TextureIds()[i]' in b and '++_depthParamsCaptured' in b and '++_captured' in b,
 'authored depth remains': 'mode |= props.depthTextureMode' not in p and 'int mode = props.depthTextureMode->value__;' in p,
}
assert all(checks.values()),[k for k,v in checks.items() if not v]
print(f'{len(checks)} R139 integration guards passed')
