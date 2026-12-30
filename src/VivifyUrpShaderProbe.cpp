#include "VivifyUrpShaderProbe.hpp"

#ifdef VIVIFY_GAME_1_45_3
#include <GLES3/gl31.h>
#include <dlfcn.h>

#include <atomic>
#include <cstring>
#include <string>
#include <vector>

#include "VivifyRuntimeInternal.hpp"
#include "UnityEngine/Graphics.hpp"
#include "UnityEngine/Rendering/CommandBuffer.hpp"
#include "UnityEngine/Rendering/GraphicsDeviceType.hpp"
#include "UnityEngine/SystemInfo.hpp"

namespace Vivify::UrpShaderProbe {
namespace {

// Early enough for a player who quits a black map after a few seconds.
constexpr float kProbeTime = 3.0f;
constexpr int kProbesPerSession = 3;
constexpr GLuint kLastProgram = 8192;
constexpr GLint kStereoVpOffset = 384;  // unity_StereoMatrixVP in UnityStereoGlobals

enum State { kIdle, kRequested, kReady };
std::atomic<int> state{kIdle};
std::vector<std::string> lines;  // written on the render thread before kReady, read after it
bool ranThisLevel = false;
int probes = 0;

struct Gl {
#define VIVIFY_GL(name) decltype(&::name) name = nullptr;
#define VIVIFY_GL_ALL(X)                                                                                              \
  X(glIsProgram) X(glGetProgramiv) X(glGetUniformBlockIndex) X(glGetActiveUniformBlockiv) X(glGetUniformIndices)       \
  X(glGetUniformLocation) X(glGetUniformfv) X(glGetIntegeri_v) X(glGetInteger64i_v) X(glGetIntegerv) X(glBindBuffer)   \
  X(glGetBufferParameteriv) X(glMapBufferRange) X(glUnmapBuffer) X(glGetError)
  VIVIFY_GL_ALL(VIVIFY_GL)
#undef VIVIFY_GL
  bool Load() {
    void* library = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) return false;
    bool all = true;
#define VIVIFY_GL(name)                                                   \
  name = reinterpret_cast<decltype(name)>(dlsym(library, #name));         \
  all = all && name != nullptr;
    VIVIFY_GL_ALL(VIVIFY_GL)
#undef VIVIFY_GL
    return all;
  }
};

std::string Four(float const* v) { return fmt::format("({:.3g}, {:.3g}, {:.3g}, {:.3g})", v[0], v[1], v[2], v[3]); }
bool AllZero(float const* v, int count) {
  for (int i = 0; i < count; i++) if (v[i] != 0.0f) return false;
  return true;
}

// Reads the first eye's view-projection from the buffer now on a block's binding.
std::string DescribeStereoBlock(Gl const& gl, GLuint binding) {
  GLint buffer = 0, size = 0, previous = 0;
  GLint64 start = 0;
  gl.glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, binding, &buffer);
  gl.glGetInteger64i_v(GL_UNIFORM_BUFFER_START, binding, &start);
  if (buffer == 0) return "no buffer bound";
  gl.glGetIntegerv(GL_COPY_READ_BUFFER_BINDING, &previous);
  gl.glBindBuffer(GL_COPY_READ_BUFFER, static_cast<GLuint>(buffer));
  gl.glGetBufferParameteriv(GL_COPY_READ_BUFFER, GL_BUFFER_SIZE, &size);
  std::string text = fmt::format("buffer {} ({} bytes, from {})", buffer, size, static_cast<long long>(start));
  constexpr GLsizeiptr length = 16 * sizeof(float);
  if (start + kStereoVpOffset + length <= size) {
    if (void* data = gl.glMapBufferRange(GL_COPY_READ_BUFFER, start + kStereoVpOffset, length, GL_MAP_READ_BIT)) {
      float vp[16];
      std::memcpy(vp, data, sizeof(vp));
      gl.glUnmapBuffer(GL_COPY_READ_BUFFER);
      text += AllZero(vp, 16) ? ", left eye matrix all zero" : fmt::format(", left eye matrix {} .. {}", Four(vp), Four(vp + 12));
    } else {
      text += ", not readable";
    }
  } else {
    text += ", too small for the eye matrices";
  }
  gl.glBindBuffer(GL_COPY_READ_BUFFER, static_cast<GLuint>(previous));
  return text;
}

struct Totals {
  int programs = 0, withBlock = 0, zeroObject = 0, noObject = 0;
  std::vector<std::string> samples;
};

void Inspect(Gl const& gl, GLuint program, Totals& converted, Totals& native) {
  GLint linked = 0;
  gl.glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked == 0) return;
  GLuint const block = gl.glGetUniformBlockIndex(program, "UnityStereoGlobals");
  if (block == GL_INVALID_INDEX) return;
  char const* member = "vivify_cb_UnityStereoGlobals[0]";
  GLuint index = GL_INVALID_INDEX;
  gl.glGetUniformIndices(program, 1, &member, &index);
  Totals& totals = index != GL_INVALID_INDEX ? converted : native;
  totals.programs++;
  GLint binding = 0, size = 0;
  gl.glGetActiveUniformBlockiv(program, block, GL_UNIFORM_BLOCK_BINDING, &binding);
  gl.glGetActiveUniformBlockiv(program, block, GL_UNIFORM_BLOCK_DATA_SIZE, &size);
  totals.withBlock++;
  GLint const object = gl.glGetUniformLocation(program, "hlslcc_mtx4x4unity_ObjectToWorld[0]");
  GLint const position = gl.glGetUniformLocation(program, "hlslcc_mtx4x4unity_ObjectToWorld[3]");
  std::string objectText = "object matrix not a plain uniform";
  if (object >= 0 && position >= 0) {
    float first[4] = {}, last[4] = {};
    gl.glGetUniformfv(program, object, first);
    gl.glGetUniformfv(program, position, last);
    bool const zero = AllZero(first, 4) && AllZero(last, 4);
    if (zero) totals.zeroObject++;
    objectText = zero ? "object matrix all zero" : fmt::format("object matrix {} .. {}", Four(first), Four(last));
  } else {
    totals.noObject++;
  }
  if (totals.samples.size() < 4)
    totals.samples.push_back(fmt::format("program {}: {}; eye block of {} bytes on binding {}, {}", program, objectText, size,
                                         binding, DescribeStereoBlock(gl, static_cast<GLuint>(binding))));
}

// On Unity's render thread, where the GL context is.
void RenderThread(int) noexcept {
  try {
    lines.clear();
    Gl gl;
    if (!gl.Load()) {
      lines.push_back("the graphics library's functions were not found");
    } else {
      Totals converted, native;
      for (GLuint program = 1; program <= kLastProgram; program++)
        if (gl.glIsProgram(program)) Inspect(gl, program, converted, native);
      auto report = [](char const* kind, Totals const& totals) {
        lines.push_back(fmt::format("{} two-eye programs: {}; object matrix all zero in {}, elsewhere in {}", kind,
                                    totals.programs, totals.zeroObject, totals.noObject));
        for (auto const& sample : totals.samples) lines.push_back("  " + sample);
      };
      report("converted", converted);
      report("Quest-built", native);
      // Leave no error of this probe's for Unity to find.
      for (int i = 0; i < 16 && gl.glGetError() != GL_NO_ERROR; i++) {}
    }
  } catch (...) {
  }
  state.store(kReady, std::memory_order_release);
}

}  // namespace

void Update(bool convertedBundle, float songTime) {
  if (state.load(std::memory_order_acquire) == kReady) {
    for (auto const& line : lines) PaperLogger.info("Vivify converted shader check: {}", line);
    lines.clear();
    state.store(kIdle);
  }
  if (songTime < kProbeTime) {
    ranThisLevel = false;
    return;
  }
  if (ranThisLevel || !convertedBundle || probes >= kProbesPerSession || state.load() != kIdle) return;
  ranThisLevel = true;
  probes++;
  if (UnityEngine::SystemInfo::get_graphicsDeviceType() != UnityEngine::Rendering::GraphicsDeviceType::OpenGLES3) return;
  auto* commands = UnityEngine::Rendering::CommandBuffer::New_ctor();
  commands->IssuePluginEvent(System::IntPtr(reinterpret_cast<void*>(&RenderThread)), 0);
  state.store(kRequested);
  UnityEngine::Graphics::ExecuteCommandBuffer(commands);
  commands->Dispose();
}

}  // namespace Vivify::UrpShaderProbe
#endif
