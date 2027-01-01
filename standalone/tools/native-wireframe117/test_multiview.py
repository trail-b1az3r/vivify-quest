#!/usr/bin/env python3
"""Draw repaired *actual* native shaders to two texture-array layers on Mesa.
Not a Unity binding test. Input: linked GLES source files extracted from the repaired shader stores.
"""
from pathlib import Path
import sys
p=(Path(__file__).resolve().parents[1]/'depth-contract/test_gles_probe.py').read_text()
exec(p[:p.index('gen_tex=')])
W=64
new=lambda name: (lambda x: (gl(name,None,I,P)(1,C.byref(x)),x.value)[1])(U())
bind_fb=gl('glBindFramebuffer',None,U,U); bind_buf=gl('glBindBuffer',None,U,U)
attach_mv=gl('glFramebufferTextureMultiviewOVR',None,U,U,U,I,I,I)
attach_layer=gl('glFramebufferTextureLayer',None,U,U,U,I,I)
status=gl('glCheckFramebufferStatus',U,U);viewport=gl('glViewport',None,I,I,I,I)
clear=gl('glClear',None,U); read=gl('glReadPixels',None,I,I,I,I,U,U,P)
texture=new('glGenTextures'); gl('glBindTexture',None,U,U)(0x8c1a,texture)
gl('glTexStorage3D',None,U,I,U,I,I,I)(0x8c1a,1,0x8058,W,W,2)
fbo=new('glGenFramebuffers'); reader=new('glGenFramebuffers');bind_fb(0x8d40,fbo)
attach_mv(0x8d40,0x8ce0,texture,0,0,2);assert status(0x8d40)==0x8cd5
vao=new('glGenVertexArrays');gl('glBindVertexArray',None,U)(vao)
# Actual R117 packet: p0, UV1 marker and corner slot, p1, p2.
data=[]
for slot in range(3):data+= [-.3,-.4,0,1, 0,0,slot,93.25, .3,-.4,0,0, 0,.4,0,0]
vertices=(F*len(data))(*data);vb=new('glGenBuffers');bind_buf(0x8892,vb)
gl('glBufferData',None,U,C.c_ssize_t,P,U)(0x8892,C.sizeof(vertices),vertices,0x88e4)
def matrix(x=0):return [1,0,0,0,0,1,0,0,0,0,1,0,x,0,0,1]
block=[0.0]*272
block[96:112]=matrix(-.45);block[112:128]=matrix(.45)
block[256:260]=[0,0,2,0];block[260:264]=[0,0,2,0]
buffer=new('glGenBuffers');bind_buf(0x8a11,buffer);ubo=(F*len(block))(*block)
gl('glBufferData',None,U,C.c_ssize_t,P,U)(0x8a11,C.sizeof(ubo),ubo,0x88e4)
gl('glBindBufferBase',None,U,U,U)(0x8a11,0,buffer)
for path in sys.argv[1:]:
 v,f=Path(path).read_text().split('#ifdef FRAGMENT\n',1);v=v.split('#ifdef VERTEX\n',1)[1].rsplit('#endif',1)[0];f=f.rsplit('#endif',1)[0]
 if 'layout(num_views=2)' not in v or 'unity_BaseInstanceID' in v:continue
 pr=create_program();attach(pr,shader(0x8b31,v));attach(pr,shader(0x8b30,f));link(pr);ok=I();program_iv(pr,0x8b82,C.byref(ok));assert ok.value;use(pr)
 bind_buf(0x8892,vb)
 real_corners='vec4 world=model*vec4(in_POSITION0.xyz,1.0);' in v
 packet=list(data)
 if real_corners:
  for slot,position in enumerate([(-.3,-.4,0,1),(.3,-.4,0,1),(0,.4,0,1)]):packet[slot*16:slot*16+4]=position
 vertices=(F*len(packet))(*packet)
 gl('glBufferData',None,U,C.c_ssize_t,P,U)(0x8892,C.sizeof(vertices),vertices,0x88e4)
 for i,name in enumerate([b'in_POSITION0',b'in_TEXCOORD1',b'in_TEXCOORD2',b'in_TEXCOORD3']):
  loc=get_attrib(pr,name)
  if real_corners and i>=2 and loc<0:continue
  assert loc>=0;gl('glEnableVertexAttribArray',None,U)(loc);gl('glVertexAttribPointer',None,U,I,U,U,I,P)(loc,4,0x1406,0,64,P(i*16))
 loc=get_uniform(pr,b'hlslcc_mtx4x4unity_ObjectToWorld[0]');assert loc>=0
 gl('glUniform4fv',None,I,I,P)(loc,4,(F*16)(*matrix()))
 loc=get_uniform(pr,b'_WireThickness');
 if loc>=0:uniform1f(loc,760)
 bind_fb(0x8d40,fbo);viewport(0,0,W,W);gl('glClearColor',None,F,F,F,F)(0,0,0,0);clear(0x4000);gl('glDrawArrays',None,U,I,I)(4,0,3)
 centers=[]
 for eye in range(2):
  bind_fb(0x8d40,reader);attach_layer(0x8d40,0x8ce0,texture,0,eye);assert status(0x8d40)==0x8cd5
  pixels=(C.c_ubyte*(W*W*4))();read(0,0,W,W,0x1908,0x1401,pixels)
  pts=[(x,y) for y in range(W) for x in range(W) if pixels[4*(y*W+x)+3]>8];assert len(pts)>12,(path,eye,len(pts));centers.append(sum(x for x,y in pts)/len(pts))
 assert centers[0]<23 and centers[1]>40 and centers[1]-centers[0]>25,(path,centers)
 print(Path(path).name,'separate eye edge coverage, centers:',centers)
 assert gl('glGetError',U)()==0
