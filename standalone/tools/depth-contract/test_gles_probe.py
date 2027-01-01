#!/usr/bin/env python3
"""Optional Linux/Mesa EGL shader test. Input: four decoded ArraySlice program files.
Tests shader arithmetic and full coverage, not Unity/Quest integration."""
import ctypes as C,sys,re,struct
from pathlib import Path
I=C.c_int; U=C.c_uint; P=C.c_void_p; F=C.c_float; B=C.c_char_p
E=C.CDLL('libEGL.so.1')
def bind(name,ret,*args):
 f=getattr(E,name);f.restype=ret;f.argtypes=args;return f
get=bind('eglGetProcAddress',P,B)
def gl(name,ret,*args):
 addr=get(name.encode());assert addr,name
 return C.CFUNCTYPE(ret,*args)(addr)
display=C.CFUNCTYPE(P,U,P,P)(get(b'eglGetPlatformDisplayEXT'))(0x31DD,None,None)
a=I();b=I();assert bind('eglInitialize',U,P,P,P)(display,C.byref(a),C.byref(b))
assert bind('eglBindAPI',U,U)(0x30A0)
config=P();n=I();attrs=(I*5)(0x3033,1,0x3040,0x40,0x3038)
assert bind('eglChooseConfig',U,P,P,P,I,P)(display,attrs,C.byref(config),1,C.byref(n)) and n.value
surface=bind('eglCreatePbufferSurface',P,P,P,P)(display,config,(I*5)(0x3057,32,0x3056,32,0x3038))
context=bind('eglCreateContext',P,P,P,P,P)(display,config,None,(I*3)(0x3098,3,0x3038))
assert surface and context and bind('eglMakeCurrent',U,P,P,P,P)(display,surface,surface,context)
print('GLES:',gl('glGetString',B,U)(0x1F02).decode())
create_shader=gl('glCreateShader',U,U);source=gl('glShaderSource',None,U,I,P,P);compile_shader=gl('glCompileShader',None,U);shader_iv=gl('glGetShaderiv',None,U,U,P);shader_log=gl('glGetShaderInfoLog',None,U,I,P,P)
def shader(kind,code):
 sh=create_shader(kind); src=B(code.encode()); source(sh,1,C.byref(src),None);compile_shader(sh);v=I();shader_iv(sh,0x8B81,C.byref(v));buf=C.create_string_buffer(8192);shader_log(sh,len(buf),None,buf);assert v.value,buf.value;return sh
create_program=gl('glCreateProgram',U);attach=gl('glAttachShader',None,U,U);link=gl('glLinkProgram',None,U);program_iv=gl('glGetProgramiv',None,U,U,P);program_log=gl('glGetProgramInfoLog',None,U,I,P,P);use=gl('glUseProgram',None,U)
get_attrib=gl('glGetAttribLocation',I,U,B);get_uniform=gl('glGetUniformLocation',I,U,B);uniform1i=gl('glUniform1i',None,I,I);uniform1f=gl('glUniform1f',None,I,F)
gen_tex=gl('glGenTextures',None,I,P);bind_tex=gl('glBindTexture',None,U,U);param=gl('glTexParameteri',None,U,U,I);image3=gl('glTexImage3D',None,U,I,I,I,I,I,I,U,U,P)
tex=U();gen_tex(1,C.byref(tex));bind_tex(0x8C1A,tex)
for p in (0x2801,0x2800):param(0x8C1A,p,0x2600)
# 2x2 array layers; depths deliberately differ between both eyes.
depths=(F*8)(.125,.25,.375,.5,.625,.75,.875,1.)
image3(0x8C1A,0,0x822E,2,2,2,0,0x1903,0x1406,depths)
# RGBA8 FBO, independent of default surface channel bits.
out=U();gen_tex(1,C.byref(out));bind_tex(0x0DE1,out);gl('glTexStorage2D',None,U,I,U,I,I)(0x0DE1,1,0x8058,32,32)
fbo=U();gl('glGenFramebuffers',None,I,P)(1,C.byref(fbo));gl('glBindFramebuffer',None,U,U)(0x8D40,fbo);gl('glFramebufferTexture2D',None,U,U,U,U,I)(0x8D40,0x8CE0,0x0DE1,out,0)
assert gl('glCheckFramebufferStatus',U,U)(0x8D40)==0x8CD5
vao=U();gl('glGenVertexArrays',None,I,P)(1,C.byref(vao));gl('glBindVertexArray',None,U)(vao)
verts=(F*16)(0,0,0,1,1,0,0,1,0,1,0,1,1,1,0,1);vbo=U();gl('glGenBuffers',None,I,P)(1,C.byref(vbo));gl('glBindBuffer',None,U,U)(0x8892,vbo);gl('glBufferData',None,U,C.c_ssize_t,P,U)(0x8892,C.sizeof(verts),verts,0x88E4)
gl('glViewport',None,I,I,I,I)(0,0,32,32);gl('glClearColor',None,F,F,F,F)(0,0,0,0)
read=gl('glReadPixels',None,I,I,I,I,U,U,P);draw=gl('glDrawArrays',None,U,I,I);clear=gl('glClear',None,U)
for file in sys.argv[1:]:
 code=Path(file).read_text();v,frag=re.findall(r'#ifdef (?:VERTEX|FRAGMENT)\n(.*?)\n#endif',code,re.S)
 pr=create_program();attach(pr,shader(0x8B31,v));attach(pr,shader(0x8B30,frag));link(pr);ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,buf.value;use(pr)
 loc=get_attrib(pr,b'in_TEXCOORD0');assert loc>=0;gl('glEnableVertexAttribArray',None,U)(loc);gl('glVertexAttribPointer',None,U,I,U,U,I,P)(loc,4,0x1406,0,16,None)
 uniform1i(get_uniform(pr,b'_CameraDepthTexture'),0);s=get_uniform(pr,b'_ArraySliceIndex');assert s>=0
 for mode in [0,1,-1,-2,2,3,4,5]:
  clear(0x4000);uniform1f(s,mode);draw(0x0005,0,4);pixels=(C.c_ubyte*(32*32*4))();read(0,0,32,32,0x1908,0x1401,pixels)
  for y in range(32):
   for x in range(32):
    p=tuple(pixels[(y*32+x)*4:(y*32+x)*4+4]);eye=(-1-mode if mode<0 else mode%2);d=depths[eye*4+(y>=16)*2+(x>=16)]
    if mode>=4:assert p==(64,128,192,255),(file,mode,x,y,p)
    elif mode>=2:assert p[2:]==(0,255) and abs((p[0]*256+p[1])/65535-d)<=1/65535,(file,mode,x,y,p,d)
    else:assert abs(p[0]/255-(1-d if mode<0 else d))<=1/255 and p[3]==255,(file,mode,x,y,p,d)
 print(Path(file).name,': all 8 modes cover all 1024 pixels')
assert gl('glGetError',U)()==0
