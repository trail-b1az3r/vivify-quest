#!/usr/bin/env python3
"""Compile the actual edited functions against a small command recorder.
Does not emulate Unity, compile the Android runtime, or test real GPU bindings.
Usage: python tools/blit-policy/test_vhs_runtime.py /path/to/Transmission-folder
"""
import pathlib, subprocess, tempfile, shutil, sys
root = pathlib.Path(__file__).resolve().parents[2]
assets = (root/'src/VivifyAssets.cpp').read_text()
converter = (root/'src/VivifyBundleConvert.cpp').read_text()
post = (root/'src/VivifyPostProcessing.cpp').read_text()
# Extract the exact production functions without pulling in Unity headers.
def function(text, start):
    p = text.index(start); q = text.index('{', p); depth=1
    for i in range(q+1, len(text)):
        if text[i]=='{': depth+=1
        elif text[i]=='}':
            depth-=1
            if depth==0: return text[p:i+1]
    raise ValueError(start)
select = function(assets, 'std::string ResolvePcBundlePath(')
magic = function(converter, 'bool IsUnityBundleFile(')
helper = post[post.index('int ScreenParamsId()'):post.index('// Effect-resolution reduction')]
# Check the actual command sequence in both runtime call sites, not just math.
immediate = function(post, 'void Runtime::ApplyBlits(')
mid = function(post, 'UnityEngine::Rendering::CommandBuffer* Runtime::BuildMidRenderCommandBuffer(')
for path in (immediate, mid):
    assert 'bool const correctScreenParams = UsingPcConversion();' in path
    assert path.index('RecordScreenParams(cb, destinationTexture)') < path.index('material = BlitMaterialFor(material, destinationTexture)')
assert immediate.index('renderEffects(_postEffects)') < immediate.index('RecordScreenParams(cb, src)') < immediate.index('UnityEngine::Graphics::ExecuteCommandBuffer(cb)')
assert mid.index('RecordScreenParams(cb, _cachedMainDescriptor.get_width()') > mid.index('for (auto it = effects.rbegin()')
assert 'UnityEngine::Shader::SetGlobalVector(ScreenParamsId(), prior)' in immediate
print('PASS: both PC-only command recording paths set per-target size and restore main size', flush=True)
cpp = r'''
#include <cassert>
#include <cmath>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
#include "VivifyBlitPolicy.hpp"
namespace UnityEngine {
struct Vector4 { float x,y,z,w; Vector4(float a,float b,float c,float d):x(a),y(b),z(c),w(d){} };
struct Shader { static int PropertyToID(char16_t const* name) { assert(std::u16string(name)==u"_ScreenParams"); return 7; } };
struct RenderTexture { int w,h; int get_width(){return w;} int get_height(){return h;} };
namespace Rendering { struct CommandBuffer { std::vector<Vector4> vectors; void SetGlobalVector(int id, Vector4 v) {assert(id==7); vectors.push_back(v);} }; }
}
namespace Vivify {
namespace BundleConvert {
std::filesystem::path Utf8Path(std::string const& p) { return p; }
''' + magic + '\n}\n' + select + '\n' + helper + r'''
}
int main(int argc, char** argv) {
  using namespace UnityEngine;
  using namespace Vivify;
  Rendering::CommandBuffer cb;
  RenderTexture camera{1440,1600}, small{320,180};
  RecordScreenParams(&cb,&camera); RecordScreenParams(&cb,&small); RecordScreenParams(&cb,&camera); RecordScreenParams(&cb,0,-1);
  assert(cb.vectors.size()==4);
  auto check=[](Vector4 v,int w,int h){assert(v.x==w && v.y==h && std::abs(v.z-(1.f+1.f/w))<1e-6f && std::abs(v.w-(1.f+1.f/h))<1e-6f);};
  check(cb.vectors[0],1440,1600); check(cb.vectors[1],320,180); check(cb.vectors[2],1440,1600); check(cb.vectors[3],1,1);
  std::cout << "PASS: actual ScreenParams helper handles per-target sizes, reset, invalid dimensions\n";
  for(int i=1;i<argc;i+=2){
    auto got=std::filesystem::path(ResolvePcBundlePath(argv[i])).filename().string();
    assert(got==argv[i+1]); std::cout << "PASS: " << std::filesystem::path(argv[i]).filename() << " -> " << got << "\n";
  }
}
'''
source=pathlib.Path(sys.argv[1]) if len(sys.argv)>1 else None
with tempfile.TemporaryDirectory() as temp:
    tmp=pathlib.Path(temp); (tmp/'test.cpp').write_text(cpp)
    exe=tmp/'test'; subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(root/'include'),str(tmp/'test.cpp'),'-o',str(exe)],check=True)
    a,b='bundleWindows2019.vivify','bundleWindows2021.vivify'
    cases=[]
    def fixture(folder, order, expected):
        d=tmp/folder; d.mkdir()
        for name in order:
            if source and (source/name).is_file(): shutil.copyfile(source/name,d/name)
            else: (d/name).write_bytes(b'UnityFS\0fixture')
        cases.extend([str(d),expected]); return d
    fixture('2019-first',[a,b],b)
    fixture('2021-first',[b,a],b)
    fixture('legacy-only',[a],a)
    fixture('2021-only',[b],b)
    d=fixture('invalid-2021',[a],a); (d/b).write_bytes(b'not UnityFS')
    fixture('generic-fallback',['custom.bundle'],'custom.bundle')
    d=fixture('renamed-2021',[a,'renamedWindows2021.vivify'],'renamedWindows2021.vivify')
    fixture('equal-priority',['zWindows2019.vivify','aWindows2019.vivify'],'aWindows2019.vivify')
    fixture('android-and-pc',['bundleAndroid2021.vivify',a,b],b)
    d=fixture('not-a-bundle',[],''); (d/'Info.dat').write_bytes(b'UnityFS\0not a candidate')
    subprocess.run([str(exe),*cases],check=True)
