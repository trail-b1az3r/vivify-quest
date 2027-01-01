#!/usr/bin/env python3
"""Actual R104/R105 shader comparison, synthetic RGBA8 stereo inputs.
Usage: test_r105_mask.py old-outline.glsl new-outline.glsl old-terrain.glsl new-terrain.glsl
No Unity/device capture: proves marker/consumer math, not on-device transport.
"""
from pathlib import Path
import sys
base=(Path(__file__).parent/'test_pixels.py').read_text()
exec(base[:base.index('# The two eyes')])
old,new=outline,ripple
colors=tex(0x8C1A,0);normals=tex(0x8C1A,1);depth=tex(0x8C1A,2)
blank=(C.c_ubyte*(2*N*N*4))()
def bind(unit,texid,target=0x8C1A):
 gl('glActiveTexture',None,U)(0x84C0+unit);gl('glBindTexture',None,U,U)(target,texid)
bind(1,normals);image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,blank)
bind(2,depth)
# Two strong depth discontinuities in each eye; one is tagged terrain and the
# other is an untagged object. The perpendicular eye layouts catch cross-eye masks.
values=(F*(2*N*N))(*[.95 if 8<=(x if e==0 else y)<22 else .2 for e in (0,1) for y in range(N) for x in range(N)])
image3(0x8C1A,0,0x822E,N,N,2,0,0x1903,0x1406,values)
v='''#version 310 es
precision highp float;precision highp int;
uniform int testEye;
out highp vec2 vs_TEXCOORD0;flat out highp uint vs_BLENDINDICES0;flat out highp vec4 vivifyRayProjection;
void main(){ vec2 p=vec2(gl_VertexID==1?3.0:-1.0,gl_VertexID==2?3.0:-1.0);gl_Position=vec4(p,0,1);vs_TEXCOORD0=p*0.5+0.5;vs_BLENDINDICES0=uint(testEye);vivifyRayProjection=vec4(1,1,0,0); }
'''
def frag(s):return s.split('#ifdef FRAGMENT\n',1)[1].rsplit('#endif',1)[0].replace('#version 300 es','#version 310 es')
def make(s):
 pr=program(v,frag(s));loc=lambda name:get_uniform(pr,name.encode());uniform1i(loc('_MainTex'),0);uniform1i(loc('_CameraDepthTexture'),2);uniform1i(loc('_CameraDepthNormalsTexture'),1);u4(loc('_MainTex_TexelSize'),1/N,1/N,N,N);u4(loc('_ZBufferParams'),0,0,-1,1);u4(loc('_Color'),0,0,0,0);u4(loc('_Time'),0,0,0,0);uniform1f(loc('_Radius'),1);return pr
programs=[make(s) for s in (old,new)]
def render(pr,eye,transition):
 use(pr);uniform1i(get_uniform(pr,b'testEye'),eye);uniform1f(get_uniform(pr,b'_Transition'),transition);return pixels()
def upload(tag):
 bind(0,colors)
 data=(C.c_ubyte*(2*N*N*4))(*[c for e in (0,1) for y in range(N) for x in range(N) for c in (64,96,128,113 if tag and (x if e==0 else y)<15 else 0)])
 image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,data)
for eye in (0,1):
 for transition in (0.,.5,1.):
  upload(False);a,b=[render(pr,eye,transition) for pr in programs];assert a==b
  upload(True);c=render(programs[1],eye,transition)
  for y in range(N):
   for x in range(N):
    p=4*(y*N+x);along=x if eye==0 else y
    if along<15:
     assert all(abs(c[p+i]-round(transition*val))<=1 for i,val in enumerate((64,96,128,0))),(eye,transition,x,y,c[p:p+4])
    else: assert c[p:p+4]==a[p:p+4],(eye,transition,x,y)
  if transition==0:
   assert sum(a[4*(y*N+x)] for y in range(N) for x in range(N) if (x if eye==0 else y)<15)>0
   assert sum(c[4*(y*N+x)] for y in range(N) for x in range(N) if (x if eye==0 else y)>=15)>0
 print('eye',eye,'tagged ground edges removed, untagged pixels identical, transition/alpha restored')
# Test actual terrain fragment: synthetic varyings and 1x1 textures.
oldterrain,newterrain=[Path(p).read_text() for p in sys.argv[3:5]]
terrain_v='''#version 310 es
precision highp float;precision highp int;
out highp vec2 vs_TEXCOORD0;out highp vec3 vs_TEXCOORD1,vs_TEXCOORD2,vs_TEXCOORD5,vs_TEXCOORD3;out highp vec4 vs_TEXCOORD4;
void main(){vec2 p=vec2(gl_VertexID==1?3.0:-1.0,gl_VertexID==2?3.0:-1.0);gl_Position=vec4(p,0,1);vs_TEXCOORD0=p*.5+.5;vs_TEXCOORD1=vec3(0,1,0);vs_TEXCOORD2=vec3(1,0,0);vs_TEXCOORD5=vec3(0,0,1);vs_TEXCOORD3=vec3(0,0,10);vs_TEXCOORD4=vec4(.5,0,0,1);}
'''
normal=tex(0x0DE1,0);image2(0x0DE1,0,0x8058,1,1,0,0x1908,0x1401,(C.c_ubyte*4)(128,128,128,128))
main=tex(0x0DE1,1);image2(0x0DE1,0,0x8058,1,1,0,0x1908,0x1401,(C.c_ubyte*4)(128,160,192,255))
def drawterrain(code,alpha):
 pr=program(terrain_v,frag(code));loc=lambda name:get_uniform(pr,name.encode());uniform1i(loc('_NormalTex'),0);uniform1i(loc('_MainTex'),1);u4(loc('_Color'),.7,.5,.3,alpha);u3(loc('_LightDir'),0,1,0);uniform1f(loc('_Scale'),40);uniform1f(loc('_BumpScale'),.1);u4(loc('_Aeroluna_FogColor'),0,0,0,0);uniform1f(loc('_Aeroluna_FogDistance'),.01);uniform1f(loc('_Aeroluna_FogFalloff'),5);return pixels()
a=drawterrain(oldterrain,0.);b=drawterrain(newterrain,0.);c=drawterrain(newterrain,2.)
assert a==b and any(a[::4]);assert all(c[i]==a[i] for i in range(len(a)) if i%4!=3);assert set(c[3::4])=={113} and set(a[3::4])=={0}
print('actual terrain fragment: opt-in writes exact RGBA8 marker; RGB and untagged RGBA pixel-identical')
assert gl('glGetError',U)()==0
