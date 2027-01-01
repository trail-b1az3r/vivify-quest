#!/usr/bin/env python3
"""Exercise the *actual* rewritten outline fragment and atlas block on Mesa.
A synthetic vertex producer supplies separate eye indices; this is not a
Unity or headset draw test. Use linked-stage test_gles.py separately.
Usage: test_pixels.py outline.glsl ripple.glsl [actual ASTC payload]
"""
from pathlib import Path
import sys, math
p=(Path(__file__).resolve().parents[1]/'depth-contract/test_gles_probe.py').read_text()
exec(p[:p.index('gen_tex=')])
outline,ripple=map(lambda x:Path(x).read_text(),sys.argv[1:3])
def program(v,f):
 pr=create_program();attach(pr,shader(0x8B31,v));attach(pr,shader(0x8B30,f));link(pr)
 ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,buf.value;use(pr);return pr
def tex(target,unit):
 gl('glActiveTexture',None,U)(0x84C0+unit);t=U();gl('glGenTextures',None,I,P)(1,C.byref(t));gl('glBindTexture',None,U,U)(target,t)
 for p,v in [(0x2801,0x2600),(0x2800,0x2600),(0x2802,0x812F),(0x2803,0x812F)]:gl('glTexParameteri',None,U,U,I)(target,p,v)
 return t
u4=gl('glUniform4f',None,I,F,F,F,F)
u3=gl('glUniform3f',None,I,F,F,F)
u2=gl('glUniform2f',None,I,F,F)
image3=gl('glTexImage3D',None,U,I,I,I,I,I,I,U,U,P)
image2=gl('glTexImage2D',None,U,I,I,I,I,I,U,U,P)
read=gl('glReadPixels',None,I,I,I,I,U,U,P);draw=gl('glDrawArrays',None,U,I,I)
viewport=gl('glViewport',None,I,I,I,I)
N=32;out=tex(0x0DE1,4);image2(0x0DE1,0,0x8058,N,N,0,0x1908,0x1401,None)
fbo=U();gl('glGenFramebuffers',None,I,P)(1,C.byref(fbo));gl('glBindFramebuffer',None,U,U)(0x8D40,fbo);gl('glFramebufferTexture2D',None,U,U,U,U,I)(0x8D40,0x8CE0,0x0DE1,out,0)
assert gl('glCheckFramebufferStatus',U,U)(0x8D40)==0x8CD5
vao=U();gl('glGenVertexArrays',None,I,P)(1,C.byref(vao));gl('glBindVertexArray',None,U)(vao);viewport(0,0,N,N)
def pixels(w=N,h=N):
 draw(4,0,3);p=(C.c_ubyte*(w*h*4))();read(0,0,w,h,0x1908,0x1401,p);return list(p)
# The two eyes have orthogonal depth edges, and the normal buffer is
# intentionally unusable (black in both eyes). The fragment must derive its
# outline from its own depth layer and retain the correct color layer.
colors=tex(0x8C1A,0);blank=(C.c_ubyte*(2*N*N*4))();image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,blank)
normals=tex(0x8C1A,1);image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,blank)
depth=tex(0x8C1A,2);values=(F*(2*N*N))(*[.2 if (x if eye==0 else y)<N//2 else .95 for eye in range(2) for y in range(N) for x in range(N)])
image3(0x8C1A,0,0x822E,N,N,2,0,0x1903,0x1406,values)
f=outline.split('#ifdef FRAGMENT\n',1)[1].rsplit('#endif',1)[0].replace('#version 300 es','#version 310 es')
v='''#version 310 es
precision highp float;precision highp int;
uniform int testEye;
out highp vec2 vs_TEXCOORD0;flat out highp uint vs_BLENDINDICES0;flat out highp vec4 vivifyRayProjection;
void main(){ vec2 p=vec2(gl_VertexID==1?3.0:-1.0,gl_VertexID==2?3.0:-1.0);gl_Position=vec4(p,0,1);vs_TEXCOORD0=p*0.5+0.5;vs_BLENDINDICES0=uint(testEye);vivifyRayProjection=vec4(1,1,0,0); }
'''
pr=program(v,f);loc=lambda name:get_uniform(pr,name.encode());uniform1i(loc('_MainTex'),0);uniform1i(loc('_CameraDepthTexture'),2);uniform1i(loc('_CameraDepthNormalsTexture'),1);u4(loc('_MainTex_TexelSize'),1/N,1/N,N,N);u4(loc('_ZBufferParams'),0,0,-1,1);u4(loc('_Color'),0,0,0,0);u4(loc('_Time'),0,0,0,0);uniform1f(loc('_Radius'),1);uniform1f(loc('_Transition'),0)
for eye in (0,1):
 uniform1i(loc('testEye'),eye);p=pixels();edge=0;outside=0
 for y in range(3,N-3):
  for x in range(3,N-3):
   val=p[4*(y*N+x)];along=x if eye==0 else y
   if abs(along-N//2)<=2:edge+=val
   else:outside+=val
 assert edge>1000 and outside<edge/20,(eye,edge,outside)
 print('outline eye',eye,'own edge signal',edge,'other/background',outside)
# Transition=1 must recover original RGB/alpha on either eye, independent of edge.
gl('glActiveTexture',None,U)(0x84C0);gl('glBindTexture',None,U,U)(0x8C1A,colors)
rgba=[(32,64,96,128),(192,160,128,64)]
colorbytes=(C.c_ubyte*(2*N*N*4))(*[c for eye in (0,1) for _ in range(N*N) for c in rgba[eye]])
image3(0x8C1A,0,0x8058,N,N,2,0,0x1908,0x1401,colorbytes)
uniform1f(loc('_Transition'),1)
for eye in (0,1):
 uniform1i(loc('testEye'),eye);p=pixels();assert all(max(abs(p[i+j]-rgba[eye][j]) for j in range(4))<=1 for i in range(0,len(p),4))
print('outline transition=1 preserves both distinct color/alpha layers')
# Test precisely the atlas block extracted from the actual repaired source.
a=ripple.index('// vivify:r96f-ripple-atlas');end='u_xlat16_20.xy = textureLod(_RippleTex, u_xlat20.xy, 0.0).yw;';b=ripple.index(end,a)+len(end);block=ripple[a:b]
v='''#version 310 es
void main(){gl_Position=vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0,1);}
'''
f='''#version 310 es
precision highp float;uniform sampler2D _RippleTex;uniform vec4 _Time;uniform vec2 phase;uniform vec2 localUV;out vec4 color;
void main(){vec4 u_xlat1=vec4(phase,0,0);vec3 u_xlat10=vec3(0.5,localUV);vec2 u_xlat20,u_xlat16_20;
'''+block+'\ncolor=vec4(u_xlat16_20, vivifyFrame/15.0,1);}\n'
pr=program(v,f);loc=lambda name:get_uniform(pr,name.encode());uniform1i(loc('_RippleTex'),0)
atlas=tex(0x0DE1,0);size=1024;data=bytearray(size*size*4)
for y in range(size):
 for x in range(size):
  n=(x//256)+4*(y//256);i=4*(y*size+x);data[i:i+4]=bytes((0,8+15*n,0,240-15*n))
arr=(C.c_ubyte*len(data)).from_buffer(data);image2(0x0DE1,0,0x8058,size,size,0,0x1908,0x1401,arr);viewport(0,0,1,1)
cases=0
for phase in [(0.125,.25),(.125,.75),(.625,.25),(.625,.75)]:
 u2(loc('phase'),*phase)
 for local in [(0.0,0.0),(.25,.75),(.999,.999)]:
  u2(loc('localUV'),*local)
  for k in range(16):
   t=(k+.25)/20;u4(loc('_Time'),t/20,t,t*2,t*3);p=pixels(1,1)
   fr=math.floor((t*20+16*phase[0])%16);x=fr%4;y=(4-fr//4)%4
   if phase[0]>.5:x=3-x
   if phase[1]>.5:y=3-y
   n=x+4*y;assert p==[8+15*n,240-15*n,round(fr/15*255),255],(phase,local,k,p,n)
   cases+=1
print(cases,'atlas phase/time/border cases select expected texels even with clamp wrap')
if len(sys.argv)>3:
 # The authored ASTC has a 6x6 block format. Test variation across all 16
 # frames of the real normal atlas, not just a synthetic colored sheet.
 data=Path(sys.argv[3]).read_bytes()[:171*171*16];assert len(data)==171*171*16
 buf=C.create_string_buffer(data);gl('glCompressedTexImage2D',None,U,I,U,I,I,I,I,P)(0x0DE1,0,0x93B4,1024,1024,0,len(data),buf)
 u2(loc('phase'),.125,.25);varying=0;maximum=0
 # Flat regions of a normal atlas are intentionally neutral (the center of
 # every frame is (128,128)). Sample a grid, including the actual ripple ring.
 for x in (.12,.28,.44,.60,.76,.92):
  for y in (.12,.28,.44,.60,.76,.92):
   u2(loc('localUV'),x,y);samples=[]
   for k in range(16):
    t=(k+.25)/20;u4(loc('_Time'),t/20,t,t*2,t*3);samples.append(tuple(pixels(1,1)[:2]))
   maximum=max(maximum,len(set(samples)));varying+=len(set(samples))>1
 assert varying>=4 and maximum>=4,(varying,maximum)
 print('authored ASTC atlas:',varying,'/36 positions animate, up to',maximum,'distinct normal samples across 16 frames')
assert gl('glGetError',U)()==0
