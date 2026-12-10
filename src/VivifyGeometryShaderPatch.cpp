// CPU mesh patch for the opt-in geometry-shader fallback. The converter moves
// a supported triangle-in/three-vertex geometry stage into the vertex stage
// (VivifyGeometryLowering.hpp). Each matching renderer gets a mesh copy in
// which every triangle has its own three vertices, each carrying all three
// corners (UV channels 5, 6 and 7) and its own corner index (UV channel 4).
// Other topologies and unsupported geometry programs continue through the
// converter's plain-mesh fallback; this patch cannot emulate arbitrary GS code.

#include "VivifyLoweredGeometry.hpp"

#include <mutex>
#include <chrono>
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "VivifyRuntimeInternal.hpp"
#include "VivifySeparateEye.hpp"
#include "UnityEngine/Bounds.hpp"
#include "UnityEngine/Application.hpp"
#include "UnityEngine/Color32.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/Mesh.hpp"
#include "UnityEngine/MeshFilter.hpp"
#include "UnityEngine/MeshRenderer.hpp"
#include "UnityEngine/MeshTopology.hpp"
#include "UnityEngine/Rendering/IndexFormat.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/SkinnedMeshRenderer.hpp"
#include "UnityEngine/Vector2.hpp"
#include "UnityEngine/Vector3.hpp"
#include "UnityEngine/Vector4.hpp"

namespace Vivify::LoweredGeometry {
namespace {
std::mutex gNamesMutex;
std::set<std::string> gShaderNames;
std::string gSelectedLevel;
std::set<std::string> gLevelGeometryShaderNames;
struct SuspendedRenderer { SafePtrUnity<UnityEngine::Renderer> renderer; bool wasEnabled = true; };
std::vector<SuspendedRenderer> gSuspendedRenderers;
enum class WatchdogState { Monitoring, RetryDisable, RequestExit, AwaitExit, Latched, FailedSafe };
WatchdogState gWatchdogState = WatchdogState::Monitoring;
float gLowFpsSeconds = 0.0f;
int gExitFrames = 0;
bool gPauseRequested = false;
bool gGeometryDisabledForLevel = false;

struct Prepared {
  SafePtrUnity<UnityEngine::Mesh> source;
  SafePtrUnity<UnityEngine::Mesh> mesh;  // null: the source could not be prepared
};
std::unordered_map<UnityEngine::Mesh*, Prepared> gPrepared;
std::set<UnityEngine::Mesh*> gOurs;
std::set<std::string> gReported;
int gMeshesMade = 0;

void ReportOnce(std::string const& key, std::string const& text) {
  if (gReported.insert(key).second) PaperLogger.info("{}", text);
}

bool UsesLoweredShader(UnityEngine::Renderer* renderer) {
  auto materials = renderer->get_sharedMaterials();
  if (!materials) return false;
  std::lock_guard lock(gNamesMutex);
  if (gShaderNames.empty()) return false;
  for (int i = 0; i < materials.size(); i++) {
    auto* material = materials[i].unsafePtr();
    if (!IsManagedAlive(material)) continue;
    auto shader = material->get_shader();
    if (!IsManagedAlive(shader.unsafePtr())) continue;
    if (gShaderNames.contains(static_cast<std::string>(shader->get_name()))) return true;
  }
  return false;
}

bool UsesAnyGeometryShader(UnityEngine::Renderer* renderer, std::unordered_set<std::string> const& names) {
  if (!renderer || !renderer->get_enabled()) return false;
  auto* gameObject = renderer->get_gameObject().unsafePtr();
  if (!IsManagedAlive(gameObject) || !gameObject->get_activeInHierarchy()) return false;
  auto materials = renderer->get_sharedMaterials();
  for (int i = 0; materials && i < materials.size(); ++i) {
    auto* material = materials[i].unsafePtr();
    if (!IsManagedAlive(material)) continue;
    auto* shader = material->get_shader().unsafePtr();
    if (!IsManagedAlive(shader)) continue;
    if (names.contains(static_cast<std::string>(shader->get_name()))) return true;
  }
  return false;
}

std::unordered_set<std::string> GeometryNamesSnapshot() {
  std::unordered_set<std::string> names;
  std::lock_guard lock(gNamesMutex);
  names.insert(gLevelGeometryShaderNames.begin(), gLevelGeometryShaderNames.end());
  names.insert(gShaderNames.begin(), gShaderNames.end());
  return names;
}

int CountEnabledGeometryRenderers(std::unordered_set<std::string> const& names) {
  int enabled = 0;
  auto renderers = UnityEngine::Object::FindObjectsOfType<UnityEngine::Renderer*>();
  for (int i = 0; renderers && i < renderers.size(); ++i) {
    try {
      if (UsesAnyGeometryShader(renderers[i], names)) ++enabled;
    } catch (...) {}
  }
  return enabled;
}

bool DisableRenderer(UnityEngine::Renderer* renderer) {
  if (!UsesAnyGeometryShader(renderer, GeometryNamesSnapshot())) return false;
  bool tracked = false;
  for (auto const& old : gSuspendedRenderers)
    if (old.renderer && old.renderer.ptr() == renderer) { tracked = true; break; }
  if (!tracked) gSuspendedRenderers.push_back({renderer, renderer->get_enabled()});
  renderer->set_enabled(false);
  return !renderer->get_enabled();
}

void TerminateGameSafely(std::string const& reason) {
  gWatchdogState = WatchdogState::FailedSafe;
  PaperLogger.error("Vivify geometry watchdog: {}; geometry settings were saved disabled; closing the game as a last resort",
                    reason);
  FlushVivifyLogs();
  try {
    UnityEngine::Application::Quit();
  } catch (std::exception const& ex) {
    PaperLogger.error("Vivify geometry watchdog: Unity application quit request threw: {}", ex.what());
    FlushVivifyLogs();
  } catch (...) {
    PaperLogger.error("Vivify geometry watchdog: Unity application quit request threw");
    FlushVivifyLogs();
  }
}

void RequestGameMenuExit() {
  try {
    if (gPauseRequested) {
      auto managers = UnityEngine::Object::FindObjectsOfType<GlobalNamespace::PauseMenuManager*>();
      if (managers && managers.size() > 0 && IsManagedAlive(managers[0])) {
        managers[0]->MenuButtonPressed();
        gWatchdogState = WatchdogState::AwaitExit;
        gExitFrames = 0;
        return;
      }
      return;  // PauseController::Pause is still building the menu.
    }
    auto managers = UnityEngine::Object::FindObjectsOfType<GlobalNamespace::PauseMenuManager*>();
    if (managers && managers.size() > 0 && IsManagedAlive(managers[0])) {
      managers[0]->MenuButtonPressed();
      gWatchdogState = WatchdogState::AwaitExit;
      gExitFrames = 0;
      return;
    }
    auto controllers = UnityEngine::Object::FindObjectsOfType<GlobalNamespace::PauseController*>();
    if (controllers && controllers.size() > 0 && IsManagedAlive(controllers[0])) {
      controllers[0]->Pause();
      gPauseRequested = true;
      gWatchdogState = WatchdogState::RequestExit;
      gExitFrames = 0;
      PaperLogger.error("Vivify geometry watchdog: unable to suspend all geometry renderers; opened the game's pause menu to request a safe exit");
      FlushVivifyLogs();
      return;
    }
  } catch (std::exception const& ex) {
    PaperLogger.error("Vivify geometry watchdog: safe pause/exit request threw: {}", ex.what());
    TerminateGameSafely("safe pause-menu exit failed");
    return;
  } catch (...) {
    PaperLogger.error("Vivify geometry watchdog: safe pause/exit request threw");
    TerminateGameSafely("safe pause-menu exit failed");
    return;
  }
  TerminateGameSafely("no pause menu or pause controller was available for a safe map exit");
}

UnityEngine::Mesh* Expand(UnityEngine::Mesh* source) {
  std::string const name = static_cast<std::string>(source->get_name());
  if (!source->get_isReadable()) {
    ReportOnce("unreadable:" + name, fmt::format("Vivify lowered geometry: mesh '{}' is not readable; it draws as "
                                                 "the plain mesh", name));
    return nullptr;
  }
  int const subMeshes = source->get_subMeshCount();
  std::vector<ArrayW<int32_t>> triangles;
  size_t total = 0;
  for (int s = 0; s < subMeshes; s++) {
    if (source->GetTopology(s) != UnityEngine::MeshTopology::Triangles) {
      ReportOnce("topology:" + name, fmt::format("Vivify lowered geometry: mesh '{}' is not all triangles; it draws "
                                                 "as the plain mesh", name));
      return nullptr;
    }
    triangles.push_back(source->GetTriangles(s));
    total += triangles.back() ? triangles.back().size() : 0;
  }
  if (total == 0 || total > 3'000'000) return nullptr;
  auto vertices = source->get_vertices();
  if (!vertices || vertices.size() == 0) return nullptr;
  auto normals = source->get_normals();
  auto uv = source->get_uv();
  auto colors = source->get_colors32();
  bool const hasNormals = normals && normals.size() == vertices.size();
  bool const hasUv = uv && uv.size() == vertices.size();
  bool const hasColors = colors && colors.size() == vertices.size();

  auto const count = static_cast<il2cpp_array_size_t>(total);
  auto outVertices = ArrayW<UnityEngine::Vector3>(count);
  auto outNormals = hasNormals ? ArrayW<UnityEngine::Vector3>(count) : ArrayW<UnityEngine::Vector3>();
  auto outUv = hasUv ? ArrayW<UnityEngine::Vector2>(count) : ArrayW<UnityEngine::Vector2>();
  auto outColors = hasColors ? ArrayW<UnityEngine::Color32>(count) : ArrayW<UnityEngine::Color32>();
  ArrayW<UnityEngine::Vector4> corner[4] = {ArrayW<UnityEngine::Vector4>(count), ArrayW<UnityEngine::Vector4>(count),
                                            ArrayW<UnityEngine::Vector4>(count), ArrayW<UnityEngine::Vector4>(count)};
  std::vector<ArrayW<int32_t>> outTriangles;
  size_t at = 0;
  int const vertexCount = static_cast<int>(vertices.size());
  for (auto const& tri : triangles) {
    size_t const n = tri ? tri.size() : 0;
    auto indices = ArrayW<int32_t>(static_cast<il2cpp_array_size_t>(n));
    for (size_t t = 0; t + 2 < n; t += 3) {
      int idx[3] = {tri[t], tri[t + 1], tri[t + 2]};
      for (int& i : idx)
        if (i < 0 || i >= vertexCount) i = 0;
      UnityEngine::Vector4 points[3];
      for (int c = 0; c < 3; c++) {
        auto const& p = vertices[idx[c]];
        points[c] = UnityEngine::Vector4(p.x, p.y, p.z, 1.0f);
      }
      for (int c = 0; c < 3; c++) {
        size_t const v = at + t + c;
        outVertices[v] = vertices[idx[c]];
        if (hasNormals) outNormals[v] = normals[idx[c]];
        if (hasUv) outUv[v] = uv[idx[c]];
        if (hasColors) outColors[v] = colors[idx[c]];
        corner[0][v] = UnityEngine::Vector4(static_cast<float>(c), 0.0f, 0.0f, 1.0f);
        corner[1][v] = points[0];
        corner[2][v] = points[1];
        corner[3][v] = points[2];
        indices[t + c] = static_cast<int32_t>(v);
      }
    }
    outTriangles.push_back(indices);
    at += n;
  }

  auto* mesh = UnityEngine::Mesh::New_ctor();
  if (!IsManagedAlive(mesh)) return nullptr;
  mesh->set_name(StringW(name + " (Vivify per-triangle)"));
  if (total > 65535) mesh->set_indexFormat(UnityEngine::Rendering::IndexFormat::UInt32);
  mesh->SetVertices(outVertices);
  if (hasNormals) mesh->set_normals(outNormals);
  if (hasUv) mesh->set_uv(outUv);
  if (hasColors) mesh->set_colors32(outColors);
  for (int c = 0; c < 4; c++) mesh->SetUVs(4 + c, corner[c]);
  mesh->set_subMeshCount(subMeshes);
  for (int s = 0; s < subMeshes; s++) mesh->SetTriangles(outTriangles[static_cast<size_t>(s)], s, false);
  mesh->set_bounds(source->get_bounds());
  gMeshesMade++;
  return mesh;
}

UnityEngine::Mesh* PreparedFor(UnityEngine::Mesh* source) {
  if (gOurs.contains(source)) return source;
  if (auto it = gPrepared.find(source); it != gPrepared.end()) {
    if (it->second.source && IsManagedAlive(it->second.source.ptr())) {
      return it->second.mesh && IsManagedAlive(it->second.mesh.ptr()) ? it->second.mesh.ptr() : nullptr;
    }
    gPrepared.erase(it);  // a mesh from an unloaded bundle, its address reused
  }
  UnityEngine::Mesh* mesh = nullptr;
  try {
    mesh = Expand(source);
  } catch (...) {
    mesh = nullptr;
  }
  Prepared entry;
  entry.source = source;
  if (mesh) {
    entry.mesh = mesh;
    gOurs.insert(mesh);
  }
  gPrepared.erase(source);
  gPrepared.emplace(source, std::move(entry));
  return mesh;
}
}  // namespace

void NoteShaders(std::vector<std::string> const& names) {
  if (names.empty()) return;
  std::lock_guard lock(gNamesMutex);
  for (auto const& name : names) gShaderNames.insert(name);
}

void SelectLevel(std::string const& levelPath) {
  RestoreSuspendedGeometryRenderers();
  ResetLowFpsWatchdog();
  std::lock_guard lock(gNamesMutex);
  gSelectedLevel = levelPath;
  gLevelGeometryShaderNames.clear();
  gGeometryDisabledForLevel = false;
}

void NoteGeometryShaders(std::string const& levelPath, std::vector<std::string> const& names) {
  if (levelPath.empty() || names.empty()) return;
  std::lock_guard lock(gNamesMutex);
  if (levelPath != gSelectedLevel) return;
  for (auto const& name : names) if (!name.empty()) gLevelGeometryShaderNames.insert(name);
}

bool HasGeometryShaders() {
  std::lock_guard lock(gNamesMutex);
  return !gLevelGeometryShaderNames.empty();
}

SuspendResult SuspendGeometryRenderers() {
  SuspendResult result;
  // SeparateEye swaps the live renderer materials to per-eye donor shaders.
  // Their names no longer match the source bundle inventory below, so use its
  // source-material-aware suspension path before checking live renderers.
  try {
    for (auto const& shader : SeparateEye::SuspendStalledGeometryEffects())
      PaperLogger.warn("Vivify geometry watchdog: suspended separate-eye geometry shader '{}'", shader);
  } catch (std::exception const& ex) {
    PaperLogger.warn("Vivify geometry watchdog: separate-eye geometry suspension failed: {}", ex.what());
  } catch (...) {
    PaperLogger.warn("Vivify geometry watchdog: separate-eye geometry suspension failed");
  }
  auto const names = GeometryNamesSnapshot();
  if (names.empty()) return result;
  auto renderers = UnityEngine::Object::FindObjectsOfType<UnityEngine::Renderer*>();
  for (int i = 0; renderers && i < renderers.size(); ++i) {
    auto* renderer = renderers[i];
    try {
      if (!UsesAnyGeometryShader(renderer, names)) continue;
      ++result.matched;
      bool tracked = false;
      for (auto const& old : gSuspendedRenderers)
        if (old.renderer && old.renderer.ptr() == renderer) { tracked = true; break; }
      if (!tracked) gSuspendedRenderers.push_back({renderer, renderer->get_enabled()});
      renderer->set_enabled(false);
      if (!renderer->get_enabled()) ++result.disabled;
    } catch (...) {}
  }
  result.remaining = CountEnabledGeometryRenderers(names);
  return result;
}

void RestoreSuspendedGeometryRenderers() {
  for (auto const& old : gSuspendedRenderers) {
    try {
      if (old.renderer && IsManagedAlive(old.renderer.ptr())) old.renderer->set_enabled(old.wasEnabled);
    } catch (...) {}
  }
  gSuspendedRenderers.clear();
}

void ReapplySuspensionIfGuarded() {
  if (gGeometryDisabledForLevel) SuspendGeometryRenderers();
}

void ResetLowFpsWatchdog() {
  gWatchdogState = WatchdogState::Monitoring;
  gLowFpsSeconds = 0.0f;
  gExitFrames = 0;
  gPauseRequested = false;
  gGeometryDisabledForLevel = false;
}

void UpdateLowFpsWatchdog(float deltaSeconds, bool paused, bool playing) {
  if (gWatchdogState == WatchdogState::AwaitExit && !playing) {
    PaperLogger.error("Vivify geometry watchdog: safe gameplay exit completed");
    gWatchdogState = WatchdogState::Latched;
    return;
  }
  if (!playing) return;
  if (gWatchdogState == WatchdogState::Latched || gWatchdogState == WatchdogState::FailedSafe) return;
  if (gWatchdogState == WatchdogState::RequestExit || gWatchdogState == WatchdogState::AwaitExit) {
    ++gExitFrames;
    if (gWatchdogState == WatchdogState::AwaitExit && gExitFrames >= 120) {
      TerminateGameSafely("pause-menu exit did not complete within 120 frames");
      return;
    }
    if (gWatchdogState == WatchdogState::RequestExit && gExitFrames >= 120) {
      TerminateGameSafely("pause menu did not become available within 120 frames");
      return;
    }
    if (gWatchdogState == WatchdogState::RequestExit && paused) RequestGameMenuExit();
    return;
  }
  if (gWatchdogState == WatchdogState::RetryDisable) {
    auto const second = SuspendGeometryRenderers();
    PaperLogger.warn("Vivify geometry watchdog disable check 2/2: matched={} disabled={} stillEnabled={}",
                     second.matched, second.disabled, second.remaining);
    if (second.remaining == 0) {
      PaperLogger.warn("Vivify geometry watchdog: geometry renderers are off for the rest of this map");
      gWatchdogState = WatchdogState::Latched;
    } else {
      gGeometryDisabledForLevel = true;
      gWatchdogState = WatchdogState::RequestExit;
      PaperLogger.error("COULD NOT TURN OFF GEOMETRY SHADERS WITHIN THE 2 CHECKS, KICKING USER FROM GAME");
      FlushVivifyLogs();
      RequestGameMenuExit();
    }
    return;
  }
  if (!HasGeometryShaders()) { gLowFpsSeconds = 0.0f; return; }
  if (paused || !(deltaSeconds > 0.0f) || !std::isfinite(deltaSeconds)) {
    gLowFpsSeconds = 0.0f;
    return;
  }
  constexpr float kLowFpsFrameSeconds = 1.0f / 15.0f;
  constexpr float kLowFpsDurationSeconds = 1.0f;
  if (deltaSeconds >= kLowFpsFrameSeconds) gLowFpsSeconds += deltaSeconds;
  else gLowFpsSeconds = 0.0f;
  if (gWatchdogState == WatchdogState::Monitoring && gLowFpsSeconds >= kLowFpsDurationSeconds) {
    PaperLogger.warn("Vivify geometry watchdog: map stayed below about 15 FPS for {:.2f}s; disabling geometry options and suspending geometry renderers",
                     gLowFpsSeconds);
    DisableGeometryShaderSettingsForWatchdog();
    gGeometryDisabledForLevel = true;
    auto const first = SuspendGeometryRenderers();
    PaperLogger.warn("Vivify geometry watchdog disable check 1/2: matched={} disabled={} stillEnabled={}",
                     first.matched, first.disabled, first.remaining);
    if (first.remaining == 0) {
      PaperLogger.warn("Vivify geometry watchdog: geometry renderers are off for the rest of this map");
      gWatchdogState = WatchdogState::Latched;
    } else {
      gWatchdogState = WatchdogState::RetryDisable;
    }
  }
}

void Prepare(UnityEngine::GameObject* root) {
  if (!IsManagedAlive(root)) return;
  if (gGeometryDisabledForLevel) {
    auto renderers = root->GetComponentsInChildren<UnityEngine::Renderer*>(true);
    for (int i = 0; renderers && i < renderers.size(); ++i) {
      try { DisableRenderer(renderers[i]); } catch (...) {}
    }
    return;
  }
  {
    std::lock_guard lock(gNamesMutex);
    if (gShaderNames.empty()) return;
  }
  int prepared = 0;
  auto renderers = root->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  for (int i = 0; renderers && i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (!IsManagedAlive(renderer) || !UsesLoweredShader(renderer)) continue;
    if (auto* skinned = il2cpp_utils::try_cast<UnityEngine::SkinnedMeshRenderer>(renderer).value_or(nullptr)) {
      ReportOnce("skinned:" + static_cast<std::string>(skinned->get_name()),
                 fmt::format("Vivify lowered geometry: '{}' is a skinned mesh; it draws as the plain mesh",
                             static_cast<std::string>(skinned->get_name())));
      continue;
    }
    auto filter = renderer->get_gameObject()->GetComponent<UnityEngine::MeshFilter*>();
    if (!IsManagedAlive(filter)) continue;
    auto source = filter->get_sharedMesh();
    if (!IsManagedAlive(source.unsafePtr()) || gOurs.contains(source.unsafePtr())) continue;
    if (auto* mesh = PreparedFor(source.unsafePtr())) {
      filter->set_sharedMesh(mesh);
      prepared++;
    }
  }
  if (prepared > 0) {
    ReportOnce("prepared:" + static_cast<std::string>(root->get_name()),
               fmt::format("Vivify lowered geometry: '{}' -- {} renderer(s) given per-triangle meshes for their "
                           "wireframe-style shaders ({} mesh(es) built so far)",
                           static_cast<std::string>(root->get_name()), prepared, gMeshesMade));
  }
}

}  // namespace Vivify::LoweredGeometry
