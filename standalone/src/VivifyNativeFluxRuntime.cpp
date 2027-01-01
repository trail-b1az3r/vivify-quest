#include "VivifyNativeFluxRuntime.hpp"
#include "VivifyTypes.hpp"
#include <GLES3/gl3.h>
#include <atomic>
#include <chrono>
#include <string>
#include <string_view>
#include <array>
#include <fstream>
#include "UnityEngine/Rendering/CommandBuffer.hpp"
#include "UnityEngine/Graphics.hpp"
#include <cstdint>
namespace Vivify::NativeFluxRuntime {
namespace {
// Single producer on Unity's render thread, main-thread consumer after release.
// A pending callback is never scheduled again (it might still be queued).
enum ProbeState { Idle=-2, Pending=-1, Unsupported=0, Supported=1, NoContext=2, NoBinding=3, WrongApi=4, Failed=5, LinkFailed=6 };
std::atomic<int> state{Idle};
struct ProbeReport {
  std::string version,extensions;
  int major=0,minor=0,count=0;
  bool ovr=false,ovr2=false,mvGeometry=false,extGeometry=false,oesGeometry=false;
};
ProbeReport report;
using Clock=std::chrono::steady_clock;
Clock::time_point submitted{},retryAt{};
int attempts=0;


std::string GLString(GLenum key){const auto* p=glGetString(key);return p?reinterpret_cast<char const*>(p):"";}

bool HasExtension(std::string_view all,std::string_view word){
  size_t i=0;while((i=all.find(word,i))!=std::string_view::npos){
    if((i==0||all[i-1]==' ')&&(i+word.size()==all.size()||all[i+word.size()]==' '))return true;
    i+=word.size();
  }return false;
}
// Create/compile/link/delete only. No glUseProgram, framebuffer, draw, texture,
// viewport or Unity camera state changes. Test the same stages/requirements as
// RepairGeometry, not just ordinary geometry support.
bool CompileMultiviewGeometry(){
  constexpr GLenum geometryStage=0x8DD9; // GL_GEOMETRY_SHADER, ES 3.2
  constexpr char const* vert=R"GLSL(#version 320 es
#extension GL_OVR_multiview2 : require
layout(num_views=2) in;
void main(){ gl_Position=vec4(0.0,0.0,0.0,1.0); }
)GLSL";
  constexpr char const* geo=R"GLSL(#version 320 es
#extension GL_OVR_multiview2 : require
#extension GL_EXT_multiview_tessellation_geometry_shader : require
layout(num_views=2) in;
layout(points) in;
layout(triangle_strip,max_vertices=3) out;
flat out highp uint eye;
void main(){
 for(int i=0;i<3;i++){eye=gl_ViewID_OVR;gl_Position=vec4(float(i-1)*0.1+float(eye)*0.01,float(i%2)*0.1,0.0,1.0);EmitVertex();}
 EndPrimitive();
}
)GLSL";
  constexpr char const* frag=R"GLSL(#version 320 es
precision highp float;
flat in highp uint eye;
layout(location=0) out vec4 color;
void main(){color=vec4(float(eye),0.0,0.0,1.0);}
)GLSL";
  std::array<GLuint,3> shaders{};
  GLuint program=0;
  struct Release {std::array<GLuint,3>& s;GLuint& p;~Release(){if(p)glDeleteProgram(p);for(auto x:s)if(x)glDeleteShader(x);}} release{shaders,program};
  const std::array<GLenum,3> stages{GL_VERTEX_SHADER,geometryStage,GL_FRAGMENT_SHADER};
  const std::array<char const*,3> sources{vert,geo,frag};
  for(size_t i=0;i<shaders.size();++i){
    auto s=shaders[i]=glCreateShader(stages[i]);if(!s){return false;}
    auto code=sources[i];glShaderSource(s,1,&code,nullptr);glCompileShader(s);
    GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){return false;}
  }
  program=glCreateProgram();if(!program){return false;}
  for(auto s:shaders)glAttachShader(program,s);
  glLinkProgram(program);GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);
  if(!ok){return false;}
  return true;
}
void GeometryProbe(int) {
  try {
    report.version=GLString(GL_VERSION);
    if(report.version.empty()){state.store(NoContext,std::memory_order_release);return;}
    
    // Indexed extension enumeration is authoritative for ES 3.x. Retain the
    // string fallback if enumeration is unavailable; log which path was used.
    glGetIntegerv(GL_MAJOR_VERSION,&report.major);glGetIntegerv(GL_MINOR_VERSION,&report.minor);
    glGetIntegerv(GL_NUM_EXTENSIONS,&report.count);
    for(int i=0;i<report.count && i<4096;++i){auto* p=glGetStringi(GL_EXTENSIONS,static_cast<GLuint>(i));if(p){if(!report.extensions.empty())report.extensions+=' ';report.extensions+=reinterpret_cast<char const*>(p);}}
    if(report.extensions.empty())report.extensions=GLString(GL_EXTENSIONS);
    report.ovr=HasExtension(report.extensions,"GL_OVR_multiview");
    report.ovr2=HasExtension(report.extensions,"GL_OVR_multiview2");
    report.mvGeometry=HasExtension(report.extensions,"GL_EXT_multiview_tessellation_geometry_shader");
    report.extGeometry=HasExtension(report.extensions,"GL_EXT_geometry_shader");
    report.oesGeometry=HasExtension(report.extensions,"GL_OES_geometry_shader");
    const bool es32=report.major>3||(report.major==3&&report.minor>=2)||report.version.find("OpenGL ES 3.2")!=std::string::npos;
    if(!es32||!report.ovr2||!report.mvGeometry){state.store(Unsupported,std::memory_order_release);return;}
    const bool linked=CompileMultiviewGeometry();
    
    state.store(linked?Supported:LinkFailed,std::memory_order_release);
  }catch(...){state.store(Failed,std::memory_order_release);}
}
// Use the documented Unity 2021 managed entry points with validated IntPtr/int
// parameters. The old guessed GL internal-call name was not present on Quest.
MethodInfo const* PluginMethod(char const* ns,char const* type,char const* name) {
  try {
    auto* m=il2cpp_utils::FindMethodUnsafe(ns,type,name,2);
    if(!m)return nullptr;
    auto* p0=il2cpp_functions::class_from_type(il2cpp_functions::method_get_param(m,0));
    auto* p1=il2cpp_functions::class_from_type(il2cpp_functions::method_get_param(m,1));
    if(!p0||!p1||std::string_view(il2cpp_functions::class_get_name(p0))!="IntPtr"||
       std::string_view(il2cpp_functions::class_get_name(p1))!="Int32")return nullptr;
    return m;
  }catch(...){return nullptr;}
}
bool InvokePlugin(MethodInfo const* m,void* target) {
  intptr_t callback=reinterpret_cast<intptr_t>(&GeometryProbe);int eventId=90;
  void* args[]={&callback,&eventId};Il2CppException* exception=nullptr;
  il2cpp_functions::runtime_invoke(m,target,args,&exception);
  return exception==nullptr;
}
void QueueGeometryProbe() {
  for(auto name:{"IssuePluginEvent","GLIssuePluginEvent","IssuePluginEventInternal"}) {
    if(auto* method=PluginMethod("UnityEngine","GL",name)) {
      
      (void)0;
      // Do not schedule a second callback after attempting a managed call:
      // an exception does not prove that no event was queued.
      (void)InvokePlugin(method,nullptr);
      return;
    }
  }
  using CB=UnityEngine::Rendering::CommandBuffer;
  auto* method=PluginMethod("UnityEngine.Rendering","CommandBuffer","IssuePluginEvent");
  if(!method)method=PluginMethod("UnityEngine.Rendering","CommandBuffer","IssuePluginEventInternal");
  // Native bindings used by the documented public wrappers, when the managed
  // wrapper has been stripped. GLIssuePluginEvent is the legacy Unity name.
  using Issue=void(*)(void*,int);
  for(auto name:{"UnityEngine.GL::GLIssuePluginEvent(System.IntPtr,System.Int32)","UnityEngine.GL::GLIssuePluginEvent","UnityEngine.GL::IssuePluginEventInternal(System.IntPtr,System.Int32)","UnityEngine.GL::IssuePluginEventInternal"}) {
    if(auto issue=reinterpret_cast<Issue>(il2cpp_functions::resolve_icall(name))){
      (void)0;
      issue(reinterpret_cast<void*>(&GeometryProbe),90);return;
    }
  }
  using CBIssue=void(*)(CB*,void*,int);
  CBIssue native=nullptr;
  if(!method){
    native=reinterpret_cast<CBIssue>(il2cpp_functions::resolve_icall("UnityEngine.Rendering.CommandBuffer::IssuePluginEventInternal(System.IntPtr,System.Int32)"));
    if(!native)native=reinterpret_cast<CBIssue>(il2cpp_functions::resolve_icall("UnityEngine.Rendering.CommandBuffer::IssuePluginEventInternal"));
  }
  if(method||native){
    auto* cb=CB::New_ctor();
    if(!cb){state.store(NoBinding,std::memory_order_release);return;}
    struct Cleanup{CB* cb;~Cleanup(){try{cb->Dispose();}catch(...){}}} cleanup{cb};
    
    if(method&&!InvokePlugin(method,cb)){state.store(NoBinding,std::memory_order_release);return;}
    if(native)native(cb,reinterpret_cast<void*>(&GeometryProbe),90);
    (void)0;
    UnityEngine::Graphics::ExecuteCommandBuffer(cb);return;
  }
  
  state.store(NoBinding,std::memory_order_release);
}

}
void TickGeometryProbe() {
  static bool handled=false;
  auto value=state.load(std::memory_order_acquire);
  if(handled && value>=0)return;
  auto now=Clock::now();
  if(value==Idle&&now>=retryAt){
    ++attempts;handled=false;report={};submitted=now;
    state.store(Pending,std::memory_order_release);
    try {
      if(UnityEngine::SystemInfo::get_graphicsDeviceType().value__!=11){state.store(WrongApi,std::memory_order_release);}
      else {
        QueueGeometryProbe();
      }
    }catch(...){(void)0;}
    value=state.load(std::memory_order_acquire);
  }
  if(!handled&&value>=0){
    handled=true;
    // Retry an actual no-context result (not a pending event), or an early
    // non-GL Unity startup state, at most three times. Never force unsupported.
    if((value==NoContext||value==WrongApi)&&attempts<3){retryAt=now+std::chrono::seconds(2);state.store(Idle,std::memory_order_release);}
  }
}


bool GeometrySupported(){return state.load(std::memory_order_acquire)==Supported;}
bool NativeTriangleSupported(){auto value=state.load(std::memory_order_acquire);return (value==Supported||value==Unsupported||value==LinkFailed)&&report.ovr2&&(report.major>3||(report.major==3&&report.minor>=2)||report.version.find("OpenGL ES 3.2")!=std::string::npos);}
int GeometryProbeStatus(){return state.load(std::memory_order_acquire);}
}
