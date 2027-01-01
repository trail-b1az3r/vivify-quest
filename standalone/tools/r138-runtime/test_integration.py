"""R138F source integration guards. Not an Android runtime test."""
from pathlib import Path
r=Path(__file__).resolve().parents[2]
def read(p): return (r/p).read_text()
h=read('include/VivifyShaderPerformanceR138.hpp'); c=read('src/VivifyBundleConvert.cpp'); p=read('src/VivifyPostProcessing.cpp'); s=read('src/VivifySeparateEye.cpp')
checks={
 'version bump': 'kShaderConversionVersion = 79' in read('include/VivifyBundleConvert.hpp'),
 'linked performance pass retired': 'ShaderPerformanceR138::OptimizeLinked' not in c,
 'protect AreaLit repairs ahead of retired pass': 'AreaLitBounds::Apply(shader.name,source)' in c and 'retired the R138/R139/R142 linked shader performance rewrite' in c,
 'retain flat and instance varyings': 'in.qualifiers.find("flat")!=std::string::npos||name.starts_with("vs_SV_InstanceID")' in h,
 'retain instancing contract suffix': 'vivify:r126-native-instance-contract' in h and 'vivify:r128-standard-particle-contract' in h,
 'unknown texture usage is all': 'if (!parametersRead) { required = StereoBindings::All; cameraTextures=CameraTextureUsageR138::All; }' in c,
 'union shader metadata and GLSL': 'cameraTextures |= CameraTextureUsageR138::Named(parameter.name)' in c and 'cameraTextures |= CameraTextureUsageR138::UsedByProgram(text)' in c,
 'exact donor identity': 'auto at=shaderCameraTextures.find(donor)' in s and 'for(int mode:{3,4})' in s,
 'unknown donor keeps copies': 'if(!Alive(donor))return CameraTextureUsageR138::All;' in s,
 'clear mask caches': 'shaderCameraTextures.clear()' in s and 'for (auto& catalog : cameraTextureCatalogs) catalog.clear()' in s,
 'skip only proven unused camera textures': 'if(!CameraTextureUsageR138::Needs(cameraTextures,i))continue;' in p,
 'keep existing bridge guards': 'HasSharedEyeEffectTargets() || descriptor.get_dimension()' in p,
 'two complete images before destination writes': p.index('if (!bindings.Restore())')<p.index('CopyTexture(output.get(),0,0,dest,0,0)'),
 'fallback stereo staging': 'else ApplyBlits(stereo->get(), dest, cameraName, -1)' in p,
 'direct input scoped to bridge': 'UsingPcConversion()&&SeparateEye::IsBlitEye()&&src!=main&&src!=scratch' in p,
 'single main effect only': 'if(count==1&&single&&single->data.material&&single->data.source==kMainCameraId' in p,
 'retain copy fallback': 'if(!directInput&&!QueueStereoArrayCopy(cb, src, main))' in p,
 'identity recheck native material': 'shader != original->second.sourceShader.ptr()' in s,
 'memoized donor choice': 'SmallMaterialCache<UnityEngine::Material*> donorNeeded;' in s and 'needsDonor(saved[i]) ? CopyMaterial(saved[i], 5) : saved[i]' in s,
}
assert all(checks.values()), [k for k,v in checks.items() if not v]
print(f'{len(checks)} R138F performance integration guards passed')
