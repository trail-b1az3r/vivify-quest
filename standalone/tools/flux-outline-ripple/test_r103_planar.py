#!/usr/bin/env python3
"""Actual R98/R103 GLSL fragment comparison on synthetic two-eye depth.
Usage: test_r103_planar.py original-r98.glsl repaired-r103.glsl
No Unity/device capture: proves only the narrow planar rejection.
"""
from pathlib import Path
import sys
base=(Path(__file__).parent/'test_pixels.py').read_text()
exec(base[:base.index('# The two eyes')])
old,new=outline,ripple
colors=tex(0x8C1A,0);blank=(C.c_ubyte*(2*N*N*4))();image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,blank)
normals=tex(0x8C1A,1);image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,blank)
depth=tex(0x8C1A,2)
v='''#version 310 es
precision highp float;precision highp int;
uniform int testEye;
out highp vec2 vs_TEXCOORD0;flat out highp uint vs_BLENDINDICES0;flat out highp vec4 vivifyRayProjection;
void main(){ vec2 p=vec2(gl_VertexID==1?3.0:-1.0,gl_VertexID==2?3.0:-1.0);gl_Position=vec4(p,0,1);vs_TEXCOORD0=p*0.5+0.5;vs_BLENDINDICES0=uint(testEye);vivifyRayProjection=vec4(1,1,0,0); }
'''
def create(s):
 f=s.split('#ifdef FRAGMENT\n',1)[1].rsplit('#endif',1)[0].replace('#version 300 es','#version 310 es')
 pr=program(v,f);loc=lambda name:get_uniform(pr,name.encode());uniform1i(loc('_MainTex'),0);uniform1i(loc('_CameraDepthTexture'),2);uniform1i(loc('_CameraDepthNormalsTexture'),1);u4(loc('_MainTex_TexelSize'),1/N,1/N,N,N);u4(loc('_ZBufferParams'),0,0,-9.9998,10);u4(loc('_Color'),0,0,0,0);u4(loc('_Time'),0,0,0,0);uniform1f(loc('_Radius'),1);uniform1f(loc('_Transition'),0);return pr
programs=[create(s) for s in (old,new)]
def render(pr,eye,r):
 use(pr);uniform1i(get_uniform(pr,b'testEye'),eye);uniform1f(get_uniform(pr,b'_Radius'),r);return pixels()
def upload(fn):
 gl('glActiveTexture',None,U)(0x84C0+2);gl('glBindTexture',None,U,U)(0x8C1A,depth)
 data=(F*(2*N*N))(*[fn(eye,x,y) for eye in (0,1) for y in range(N) for x in range(N)])
 image3(0x8C1A,0,0x822E,N,N,2,0,0x1903,0x1406,data)
# Quantized 24-bit affine plane, opposite gradients per eye. At grazing angles
# linear eye depth changes sharply even though projected raw depth is affine.
upload(lambda e,x,y: round((.92+.0025*(x if e==0 else y))*16777215)/16777215)
for eye in (0,1):
 a,b=[render(pr,eye,3) for pr in programs]
 coords=[4*(y*N+x) for y in range(3,N-3) for x in range(3,N-3)]
 aa=sum(a[i] for i in coords);bb=sum(b[i] for i in coords)
 assert aa>0 and bb==0,(eye,aa,bb)
 print('planar eye',eye,'old false edge signal',aa,'guarded',bb)
# True discontinuous edges remain byte-identical across both eye layers.
upload(lambda e,x,y: .85 if (x if e==0 else y)<N//2 else .995)
for eye in (0,1):
 a,b=[render(pr,eye,1) for pr in programs]
 assert a==b and sum(b[::4])>0,(eye,sum(a[::4]),sum(b[::4]))
 print('true edge eye',eye,'pixel-identical',sum(b[::4]))
assert gl('glGetError',U)()==0
