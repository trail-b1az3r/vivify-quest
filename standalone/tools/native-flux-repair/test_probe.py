#!/usr/bin/env python3
"""Host state/cleanup test with fake Unity and GLES APIs; not Android ABI or GPU validation."""
from pathlib import Path
import subprocess, tempfile, shutil, os
root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp); (p/'GLES3').mkdir(); (p/'UnityEngine/Rendering').mkdir(parents=True)
    (p/'UnityEngine/Rendering/CommandBuffer.hpp').write_text('#pragma once\n#include "VivifyTypes.hpp"\n')
    (p/'UnityEngine/Graphics.hpp').write_text('#pragma once\n#include "VivifyTypes.hpp"\n')
    shutil.copy(root/'src/VivifyNativeFluxRuntime.cpp',p/'probe.cpp')
    shutil.copy(root/'include/VivifyNativeFluxRuntime.hpp',p/'VivifyNativeFluxRuntime.hpp')
    (p/'VivifyTypes.hpp').write_text(r'''
#pragma once
#include <string>
#include <string_view>
#include <cstdint>
extern int scenario;
extern void(*queued)(int);
namespace fmt {template<typename... T> std::string format(const char* x,T&&...){return x;}}
struct Logger {template<typename... T> void info(T&&...){} template<typename... T> void warn(T&&...){}};
inline Logger PaperLogger;
inline void FlushVivifyLogs(){}
struct MethodInfo {int kind;}; struct Il2CppException {};
extern int cbCreated,cbDisposed,cbExecuted;
namespace UnityEngine {
struct SystemInfo{struct API{int value__;};static API get_graphicsDeviceType(){return {scenario==4?0:11};}};
namespace Rendering {struct CommandBuffer{void(*callback)(int)=nullptr;int id=0;static CommandBuffer* New_ctor(){++cbCreated;return new CommandBuffer;}void Dispose(){++cbDisposed;delete this;}};}
struct Graphics {static void ExecuteCommandBuffer(Rendering::CommandBuffer* cb){++cbExecuted;if(cb->callback)cb->callback(cb->id);}};
}
namespace il2cpp_utils {
inline MethodInfo const* FindMethodUnsafe(const char*,const char* type,const char* name,int count){
  static MethodInfo gl{0},cb{1};if(count!=2||std::string_view(name)!="IssuePluginEvent")return nullptr;
  if((scenario==9||scenario==12)&&std::string_view(type)=="GL")return &gl;
  if(scenario==10&&std::string_view(type)=="CommandBuffer")return &cb;
  return nullptr;
}
}
namespace il2cpp_functions {
inline int* method_get_param(MethodInfo const*,int i){static int params[2]={0,1};return &params[i];}
inline int* class_from_type(int* p){return p;}
inline const char* class_get_name(int* p){return *p==0?(scenario==12?"WrongType":"IntPtr"):"Int32";}
inline void Issue(void* f,int n){queued=reinterpret_cast<void(*)(int)>(f);if(scenario!=7){queued(n);queued=nullptr;}}
inline void CBIssue(UnityEngine::Rendering::CommandBuffer* cb,void* f,int n){cb->callback=reinterpret_cast<void(*)(int)>(f);cb->id=n;}
inline void* resolve_icall(const char* name){
  std::string_view key(name);if(scenario==3||scenario==10||scenario==12)return nullptr;
  if(scenario==11)return key.find("CommandBuffer")!=key.npos?reinterpret_cast<void*>(&CBIssue):nullptr;
  if(scenario==8&&key.find('(')==key.npos)return nullptr;
  if(key.find("CommandBuffer")!=key.npos)return nullptr;
  return reinterpret_cast<void*>(&Issue);
}
inline void runtime_invoke(MethodInfo const* m,void* obj,void** args,Il2CppException** e){
  *e=nullptr;auto f=reinterpret_cast<void*>(*static_cast<intptr_t*>(args[0]));int id=*static_cast<int*>(args[1]);
  if(m->kind==0)Issue(f,id);else CBIssue(static_cast<UnityEngine::Rendering::CommandBuffer*>(obj),f,id);
}
}

''')
    (p/'GLES3/gl3.h').write_text(r'''
#pragma once
#include <cstring>
using GLenum=unsigned;using GLuint=unsigned;using GLint=int;using GLsizei=int;using GLubyte=unsigned char;using GLchar=char;
#define GL_VERSION 1
#define GL_RENDERER 2
#define GL_SHADING_LANGUAGE_VERSION 3
#define GL_EXTENSIONS 4
#define GL_MAJOR_VERSION 5
#define GL_MINOR_VERSION 6
#define GL_NUM_EXTENSIONS 7
#define GL_VERTEX_SHADER 8
#define GL_FRAGMENT_SHADER 9
#define GL_COMPILE_STATUS 10
#define GL_LINK_STATUS 11
extern int scenario,created,deleted,programCreated,programDeleted,cbCreated,cbDisposed,cbExecuted;
inline const GLubyte* str(const char* s){return reinterpret_cast<const GLubyte*>(s);}
inline const GLubyte* glGetString(GLenum x){if(x==GL_VERSION&&scenario==2)return nullptr;return str(x==GL_VERSION?"OpenGL ES 3.2 fake":x==GL_EXTENSIONS?"GL_OVR_multiview2 GL_EXT_multiview_tessellation_geometry_shader":"fake");}
inline const GLubyte* glGetStringi(GLenum,GLuint i){return str(i==0?"GL_OVR_multiview2":scenario==0?"GL_EXT_multiview_tessellation_geometry_shader_extra":"GL_EXT_multiview_tessellation_geometry_shader");}
inline void glGetIntegerv(GLenum x,GLint* out){*out=x==GL_MAJOR_VERSION?3:x==GL_MINOR_VERSION?2:2;}
inline GLuint glCreateShader(GLenum){return ++created;}
inline void glShaderSource(GLuint,GLsizei,const GLchar*const*,const GLint*){}
inline void glCompileShader(GLuint){}
inline void glGetShaderiv(GLuint,GLenum,GLint* out){*out=scenario==5?0:1;}
inline void glGetShaderInfoLog(GLuint,GLsizei,GLsizei*,GLchar* out){std::strcpy(out,"simulated compile failure");}
inline void glDeleteShader(GLuint){++deleted;}
inline GLuint glCreateProgram(){return ++programCreated;}
inline void glAttachShader(GLuint,GLuint){}
inline void glLinkProgram(GLuint){}
inline void glGetProgramiv(GLuint,GLenum,GLint* out){*out=scenario==6?0:1;}
inline void glGetProgramInfoLog(GLuint,GLsizei,GLsizei*,GLchar* out){std::strcpy(out,"simulated link failure");}
inline void glDeleteProgram(GLuint){++programDeleted;}
''')
    (p/'main.cpp').write_text(r'''
#include "VivifyNativeFluxRuntime.hpp"
#include <cassert>
#include <cstdlib>
int scenario,created,deleted,programCreated,programDeleted,cbCreated,cbDisposed,cbExecuted;void(*queued)(int)=nullptr;
int main(int argc,char** argv){assert(argc==2);scenario=std::atoi(argv[1]);using namespace Vivify::NativeFluxRuntime;assert(GeometryProbeStatus()==-2);TickGeometryProbe();
const int expect[]={0,1,-2,3,-2,6,6,-1,1,1,1,1,3};assert(GeometryProbeStatus()==expect[scenario]);
if(scenario==7){assert(queued);queued(90);TickGeometryProbe();assert(GeometrySupported());}else assert(GeometrySupported()==(scenario==1||scenario==8||scenario==9||scenario==10||scenario==11));
assert(cbCreated==cbDisposed);assert(cbExecuted==((scenario==10||scenario==11)?1:0));assert(created==deleted);assert(programCreated==programDeleted);if(scenario==0||scenario==2||scenario==3||scenario==4)assert(created==0);return 0;}
''')
    exe=p/'test';subprocess.run([os.environ.get('CXX','g++'),'-std=c++20','-Wall','-Wextra','-I',str(p),str(p/'main.cpp'),str(p/'probe.cpp'),'-o',str(exe)],check=True)
    for i in range(13):subprocess.run([str(exe),str(i)],check=True)
print('R90F geometry probe: 13 mocked scenarios passed (old scenarios plus managed GL, managed CommandBuffer, native CommandBuffer, wrong signature); GL and command buffer objects released.')
