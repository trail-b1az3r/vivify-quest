#!/usr/bin/env python3
"""Exercise R98's actual fragments with distinct eye depths, repeat wrap,
poisoned normals and capture alpha. Synthetic eye producer, not Unity.
Usage: test_stereo_edges.py outline.glsl blackhole.glsl
"""
from pathlib import Path
import sys
base=(Path(__file__).parent/'test_pixels.py').read_text()
exec(base[:base.index('# The two eyes')])
blackhole=ripple
# Two orthogonal depth edges, repeat wrapping intentionally enabled. A
# head-locked RGB and alpha strip and poisoned normals must not create lines.
colors=tex(0x8C1A,0)
colorbytes=(C.c_ubyte*(2*N*N*4))(*[c for eye in range(2) for y in range(N) for x in range(N) for c in ((255,255,255,255) if x in (4,5) else (0,0,0,0))])
image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,colorbytes)
normals=tex(0x8C1A,1)
poison=(C.c_ubyte*(2*N*N*4))(*[c for eye in range(2) for y in range(N) for x in range(N) for c in (255 if x<5 else 0,255 if y<7 else 0,0,255)])
image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,poison)
depth=tex(0x8C1A,2)
values=(F*(2*N*N))(*[.2 if (x if eye==0 else y)<N//2 else .95 for eye in range(2) for y in range(N) for x in range(N)])
image3(0x8C1A,0,0x822E,N,N,2,0,0x1903,0x1406,values)
for axis in (0x2802,0x2803): gl('glTexParameteri',None,U,U,I)(0x8C1A,axis,0x2901)
def fragment(s):return s.split('#ifdef FRAGMENT\n',1)[1].rsplit('#endif',1)[0].replace('#version 300 es','#version 310 es')
v='''#version 310 es
precision highp float;precision highp int;
uniform int testEye;
out highp vec2 vs_TEXCOORD0;flat out highp uint vs_BLENDINDICES0;flat out highp vec4 vivifyRayProjection;
void main(){ vec2 p=vec2(gl_VertexID==1?3.0:-1.0,gl_VertexID==2?3.0:-1.0);gl_Position=vec4(p,0,1);vs_TEXCOORD0=p*0.5+0.5;vs_BLENDINDICES0=uint(testEye);vivifyRayProjection=vec4(1,1,0,0); }
'''
def checks(pr,name):
 loc=lambda n:get_uniform(pr,n.encode())
 for eye in (0,1):
  uniform1i(loc('testEye'),eye);p=pixels();edge=0;outside=0;border=0
  for y in range(N):
   for x in range(N):
    val=p[4*(y*N+x)];along=x if eye==0 else y
    if abs(along-N//2)<=2:edge+=val
    else:outside+=val
    if along in (0,1,N-2,N-1):border+=val
  assert edge>1000 and outside<edge/20 and border==0,(name,eye,edge,outside,border)
  print(name,'eye',eye,'own edge',edge,'other/background',outside,'wrap border',border)
pr=program(v,fragment(outline));loc=lambda n:get_uniform(pr,n.encode());uniform1i(loc('_MainTex'),0);uniform1i(loc('_CameraDepthTexture'),2);uniform1i(loc('_CameraDepthNormalsTexture'),1);u4(loc('_MainTex_TexelSize'),1/N,1/N,N,N);u4(loc('_ZBufferParams'),0,0,-1,1);u4(loc('_Color'),0,0,0,0);u4(loc('_Time'),0,0,0,0);uniform1f(loc('_Radius'),1);uniform1f(loc('_Transition'),0)
checks(pr,'library: RGB/alpha strip + poisoned normals + repeat wrap')
# Black-hole material: suppress the rim in the synthetic geometry only,
# preserving the original fragment's actual rim and noise calculations.
v='''#version 310 es
precision highp float;precision highp int;
uniform int testEye;
out highp vec3 vs_TEXCOORD0;out highp float vs_TEXCOORD2;out highp vec3 vs_TEXCOORD1;out highp vec4 vs_TEXCOORD5;flat out highp uint vs_BLENDINDICES0;flat out highp vec4 vivifyRayProjection;
void main(){vec2 p=vec2(gl_VertexID==1?3.0:-1.0,gl_VertexID==2?3.0:-1.0);gl_Position=vec4(p,0,1);vs_TEXCOORD0=vec3(0,0,1);vs_TEXCOORD1=vec3(0);vs_TEXCOORD2=1000.0;vs_TEXCOORD5=vec4(p*0.5+0.5,0,1);vs_BLENDINDICES0=uint(testEye);vivifyRayProjection=vec4(1,1,0,0);}
'''
# Use the original shader's supported non-UBO branch for the synthetic
# producer; real linked shader is tested separately with original UBO.
f=fragment(blackhole).replace('#define HLSLCC_ENABLE_UNIFORM_BUFFERS 1','#define HLSLCC_ENABLE_UNIFORM_BUFFERS 0')
pr=program(v,f);loc=lambda n:get_uniform(pr,n.encode());uniform1i(loc('_BlackHoleGrabTex'),0);uniform1i(loc('_CameraDepthTexture'),2);uniform1i(loc('_CameraDepthNormalsTexture'),1);u4(loc('_ZBufferParams'),0,0,-1,1);u4(loc('_Color'),0,0,0,0);u4(loc('_EdgeColor'),1,1,1,1);u4(loc('_Time'),0,0,0,0);u3(loc('unity_StereoWorldSpaceCameraPos[0]'),0,0,1);u3(loc('unity_StereoWorldSpaceCameraPos[1]'),0,0,1);uniform1f(loc('_Radius'),1);uniform1f(loc('_Power'),1);uniform1f(loc('_NoiseScale'),1);uniform1f(loc('_NoiseFactor'),0);uniform1f(loc('_TimeFactor'),0)
checks(pr,'black hole: alpha strip + poisoned normals + repeat wrap')
assert gl('glGetError',U)()==0
