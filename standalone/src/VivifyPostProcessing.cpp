#include "VivifyCameraTextureUsageR138.hpp"
#include "VivifyFluxR100Policy.hpp"
#include "VivifySeparateEye.hpp"
#include "VivifyLegacyMapPolicy.hpp"
#include <sstream>
#include "VivifyCameraBindings.hpp"
#include "VivifyMirrorProbe.hpp"
#include "VivifyBlitPolicy.hpp"
#include "VivifyDepthCopy.hpp"
#include "VivifyDepthContract.hpp"
#include "UnityEngine/Texture2D.hpp"
#include "UnityEngine/TextureFormat.hpp"
#include "UnityEngine/Rect.hpp"
#include <map>
#include "UnityEngine/RenderTextureMemoryless.hpp"
#include <memory>
#include "VivifyRuntimeInternal.hpp"
#include <ctime>
#include "VivifyComponents.hpp"
#include "UnityEngine/Rendering/CameraEvent.hpp"
#include "UnityEngine/Rendering/TextureDimension.hpp"
#include "UnityEngine/Graphics.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/Vector2.hpp"
#include "UnityEngine/Color.hpp"
#include "VivifyFluxOutroPolicy.hpp"

namespace Vivify {

bool Runtime::CanUseNativeStereoEffects() const {
  for (auto const* effects : {&_preEffects, &_postEffects}) for (auto const& effect : *effects) {
    auto* material = effect.data.material;
    if (!SeparateEye::CanUseNativeMaterial(material)) return false;
    if (material && (material->get_passCount() <= 0 ||
                     (effect.data.pass >= 0 && effect.data.pass >= material->get_passCount()))) return false;
  }
  return true;
}

namespace {

void BlitSlice(UnityEngine::Rendering::CommandBuffer* cb, UnityEngine::Rendering::RenderTargetIdentifier source,
               int sourceSlice, UnityEngine::Rendering::RenderTargetIdentifier dest, int destSlice,
               UnityEngine::Material* material = nullptr, int pass = -1) {
  cb->Blit_Identifier(byref(source), byref(dest), material, pass, UnityEngine::Vector2(1.0f, 1.0f),
                      UnityEngine::Vector2(0.0f, 0.0f), sourceSlice, destSlice);
}

bool UsesTextureArrayStereo();

// Donor 0.15.8 screen-effect fix: camera setup owns this built-in, so
// a secondary camera or reflection probe can leave a stale render size.
// Record the actual target dimensions in command order, not at recording
// time on Shader, since one chain can draw into differently-sized targets.
int ScreenParamsId() {
  static int const id = UnityEngine::Shader::PropertyToID(u"_ScreenParams");
  return id;
}
void RecordScreenParams(UnityEngine::Rendering::CommandBuffer* cb, int width, int height) {
  auto const values = BlitPolicy::ScreenParams(width, height);
  cb->SetGlobalVector(ScreenParamsId(), UnityEngine::Vector4(values[0], values[1], values[2], values[3]));
}
void RecordScreenParams(UnityEngine::Rendering::CommandBuffer* cb, UnityEngine::RenderTexture* target) {
  RecordScreenParams(cb, target->get_width(), target->get_height());
}

// Effect-resolution reduction is safe for ordinary 2D targets. The Quest
// multiview path uses two-slice texture arrays and explicit CopyTexture/eye
// handling; until a per-slice downsample path is available, keep full size there
// rather than silently blitting only the active eye.
int EffectSize(int size) {
  if (UsesTextureArrayStereo()) return size;
  float const scale = GetEffectResolutionScale();
  if (scale >= 1.0f) return size;
  return std::max(1, static_cast<int>(static_cast<float>(size) * scale + 0.5f));
}

UnityEngine::Rendering::RenderTargetIdentifier ToTargetId(UnityEngine::Texture* texture) {
  return UnityEngine::Rendering::RenderTargetIdentifier::op_Implicit___UnityEngine__Rendering__RenderTargetIdentifier(texture);
}
UnityEngine::Rendering::RenderTargetIdentifier CameraTargetId() {
  return UnityEngine::Rendering::RenderTargetIdentifier::op_Implicit___UnityEngine__Rendering__RenderTargetIdentifier(
      UnityEngine::Rendering::BuiltinRenderTextureType::CameraTarget);
}

void ImportRecordBlit(UnityEngine::Rendering::CommandBuffer* cb,
    UnityEngine::Rendering::RenderTargetIdentifier source, UnityEngine::Rendering::RenderTargetIdentifier destination,
    UnityEngine::RenderTexture* dst, UnityEngine::Material* material = nullptr, int pass = -1) {
  if (Runtime::Instance().UsingPcConversion() && IsManagedAlive(dst) &&
      dst->get_descriptor().get_dimension() == UnityEngine::Rendering::TextureDimension::Tex2DArray) {
    destination.m_DepthSlice = -1;
    BlitSlice(cb, source, -1, destination, -1, material, pass);
  } else if (material) cb->Blit(source, destination, material, pass);
  else cb->Blit(source, destination);
}

bool UsesTextureArrayStereo() {
  if (!UnityEngine::XR::XRSettings::get_enabled()) return false;
  int const mode = UnityEngine::XR::XRSettings::get_stereoRenderingMode().value__;
  return mode == 2 || mode == 3;
}

void ConfigureStereoRenderTextureDescriptor(UnityEngine::RenderTextureDescriptor& descriptor,
                                            bool stereo) {
  if (!stereo) return;
  descriptor.set_vrUsage(UnityEngine::VRTextureUsage::TwoEyes);
  if (UsesTextureArrayStereo()) {
    descriptor.set_dimension(UnityEngine::Rendering::TextureDimension::Tex2DArray);
    descriptor.set_volumeDepth(2);
  }
}

bool IsTextureArray(UnityEngine::RenderTextureDescriptor descriptor) {
  return descriptor.get_dimension().value__ ==
             UnityEngine::Rendering::TextureDimension::Tex2DArray.value__ &&
         descriptor.get_volumeDepth() >= 2;
}

bool CanCopyStereoArray(UnityEngine::RenderTexture* source,
                        UnityEngine::RenderTexture* destination) {
  if (!IsManagedAlive(source) || !IsManagedAlive(destination)) return false;
  auto sourceDescriptor = source->get_descriptor();
  auto destinationDescriptor = destination->get_descriptor();
  return IsTextureArray(sourceDescriptor) && IsTextureArray(destinationDescriptor) &&
         sourceDescriptor.get_width() == destinationDescriptor.get_width() &&
         sourceDescriptor.get_height() == destinationDescriptor.get_height() &&
         sourceDescriptor.get_volumeDepth() == destinationDescriptor.get_volumeDepth() &&
         sourceDescriptor.get_graphicsFormat().value__ ==
             destinationDescriptor.get_graphicsFormat().value__ &&
         sourceDescriptor.get_msaaSamples() == 1 &&
         destinationDescriptor.get_msaaSamples() == 1;
}

bool CopyStereoArrayNow(UnityEngine::RenderTexture* source,
                        UnityEngine::RenderTexture* destination) {
  if (source==destination && IsManagedAlive(source)) return true;
  if (!CanCopyStereoArray(source, destination)) return false;
  try {
    // A regular full-screen Blit is allowed to address only the active layer
    // on Quest Multiview. A full CopyTexture retains both array elements and
    // is the correct operation for a material-free transfer.
    UnityEngine::Graphics::CopyTexture(source, destination);
    return true;
  } catch (...) {
    // Some XR backends reject a whole-array copy but accept explicit slices.
    // Do not report success until every layer has been submitted.
    try {
      auto const count = source->get_descriptor().get_volumeDepth();
      for (int layer = 0; layer < count; ++layer)
        UnityEngine::Graphics::CopyTexture(source, layer, 0, destination, layer, 0);
      return true;
    } catch (...) { return false; }
  }
}

bool QueueStereoArrayCopy(UnityEngine::Rendering::CommandBuffer* commandBuffer,
                          UnityEngine::RenderTexture* source,
                          UnityEngine::RenderTexture* destination) {
  if (commandBuffer!=nullptr && source==destination && IsManagedAlive(source)) return true;
  if (commandBuffer == nullptr || !CanCopyStereoArray(source, destination)) return false;
  commandBuffer->CopyTexture(ToTargetId(source), ToTargetId(destination));
  return true;
}

int StereoActiveEyePropertyId();

bool NeedsLegacyPerEyeBlitRecipe(UnityEngine::Material* material) {
  // Performance-first stereo policy: keep the expensive per-eye Tex2D bridge
  // only for 3 Big Shots' Hidden/Old freeze effect. Luminescent's legacy
  // Glitch/Pixelate shaders intentionally stay on the native XR path; on Quest
  // Multiview that can mirror one eye, but avoids the large per-frame bridge
  // cost that causes the visible Lumi lag.
  if (!IsManagedAlive(material)) return false;
  auto shader = material->get_shader();
  auto* rawShader = shader.unsafePtr();
  if (!IsManagedAlive(rawShader)) return false;
  return NormalizeAssetKey(ShaderNameForLog(rawShader)) == "hidden/old";
}

struct LegacyDeclaredTextureInput {
  std::string name;
  int propertyId = 0;
  UnityEngine::RenderTexture* texture = nullptr;
};

std::string LegacyShaderName(UnityEngine::Material* material) {
  if (!IsManagedAlive(material)) return {};
  auto shader = material->get_shader();
  auto* rawShader = shader.unsafePtr();
  if (!IsManagedAlive(rawShader)) return {};
  return NormalizeAssetKey(ShaderNameForLog(rawShader));
}

// Inspected native Flux shaders expect reversed raw depth. DistortNotes and
// Scram compare scene and note depth; Tile tests only note depth > 0.
// Ordinary Unity-linearized depth users retain the original global bindings.
std::string RawComparatorNoteTexture(std::string const& name) {
  if(name=="postprocessing/distortnotes") return "_NotesOne_Depth";
  if(name=="postprocessing/scram" || name=="postprocessing/tile") return "_Notes_Depth";
  return {};
}
UnityEngine::RenderTexture* GlobalDepthRT(std::string const& name) {
  auto* raw=UnityEngine::Shader::GetGlobalTexture(StringW(name)).unsafePtr();
  return IsManagedAlive(raw) ? il2cpp_utils::try_cast<UnityEngine::RenderTexture>(raw).value_or(nullptr) : nullptr;
}
UnityEngine::RenderTexture* FloatDepthArray(UnityEngine::RenderTexture* raw, bool invert, int size=0) {
  if(!IsManagedAlive(raw) || !IsTextureArray(raw->get_descriptor()) || raw->get_descriptor().get_volumeDepth()!=2 ||
      !UnityEngine::SystemInfo::SupportsRenderTextureFormat(UnityEngine::RenderTextureFormat::RFloat)) return nullptr;
  UnityEngine::RenderTexture* out=nullptr;
  CameraBindings saved;
  bool ok=false;
  try {
    saved.Capture(UnityEngine::Camera::get_main().unsafePtr());
    auto d=raw->get_descriptor();
    d.set_colorFormat(UnityEngine::RenderTextureFormat::RFloat);d.set_depthBufferBits(0);d.set_msaaSamples(1);
    d.set_memoryless(UnityEngine::RenderTextureMemoryless::None);d.set_useMipMap(false);d.set_autoGenerateMips(false);
    if(size>0){d.set_width(size);d.set_height(size);}
    out=UnityEngine::RenderTexture::GetTemporary(d).unsafePtr();
    if(IsManagedAlive(out)) {
      UnityEngine::Shader::SetGlobalTexture(u"_CameraDepthTexture",raw);
      ok=DepthCopy::Copy(out,invert);
    }
  } catch(...) {ok=false;}
  if(!saved.Restore())ok=false;
  if(!ok){if(IsManagedAlive(out))UnityEngine::RenderTexture::ReleaseTemporary(out);return nullptr;}
  return out;
}
// A byte probe avoids mobile RFloat ReadPixels format/driver ambiguity. A
// known color checks the identical fullscreen draw and readback path first.
// A failed calibration yields no polarity evidence and never changes rendering.


// Adapt only during a raw comparator blit. Reuse the two normalized arrays
// within this image-effect chain and put the original global textures back
// in command order before every subsequent shader. No native map asset edit.
struct RawDepthBlitScope {
  struct Binding {std::string name;UnityEngine::RenderTexture* raw=nullptr;UnityEngine::RenderTexture* adjusted=nullptr;};
  std::map<std::string,Binding> bindings;
  ~RawDepthBlitScope(){
    for(auto& [name,b]:bindings)if(IsManagedAlive(b.adjusted)) {
      // Also recover a partially executed buffer; never leave an adjusted
      // temporary bound globally after it has returned to the texture pool.
      try {
        if(UnityEngine::Shader::GetGlobalTexture(StringW(name)).unsafePtr()==b.adjusted)
          UnityEngine::Shader::SetGlobalTexture(StringW(name),b.raw);
      }catch(...){}
      try { UnityEngine::RenderTexture::ReleaseTemporary(b.adjusted); }catch(...){}
    }
  }
  Binding* Get(std::string const& name,UnityEngine::RenderTexture* raw) {
    auto [it,inserted]=bindings.try_emplace(name,Binding{name,raw,nullptr});
    if(inserted)it->second.adjusted=FloatDepthArray(raw,true);
    return it->second.adjusted ? &it->second : nullptr;
  }
  static void Record(UnityEngine::Rendering::CommandBuffer* cb,Binding* b,bool adjusted) {
    if(b)cb->SetGlobalTexture(StringW(b->name),ToTargetId(adjusted?b->adjusted:b->raw));
  }
};

bool IsLegacyOldFrameShader(UnityEngine::Material* material) {
  return LegacyShaderName(material) == "hidden/old";
}

bool IsOldFrameDeclaredTexture(std::string const& name) {
  return name.rfind("_Old", 0) == 0 || name.rfind("_old", 0) == 0;
}

bool MaterialUsesDeclaredScreenTexture(
    UnityEngine::Material* material,
    std::unordered_map<std::string, DeclaredTextureData> const& declaredTextures) {
  if (!IsManagedAlive(material)) return false;
  bool const oldFrameShader = IsLegacyOldFrameShader(material);
  for (auto const& [name, data] : declaredTextures) {
    if (data.propertyId == 0) continue;
    if ((oldFrameShader && IsOldFrameDeclaredTexture(name)) ||
        material->HasProperty(data.propertyId)) {
      return true;
    }
  }
  return false;
}

std::vector<LegacyDeclaredTextureInput> CollectLegacyDeclaredTextureInputs(
    UnityEngine::Material* material,
    std::unordered_map<std::string, DeclaredTextureData> const& declaredTextures) {
  std::vector<LegacyDeclaredTextureInput> result;
  if (!IsManagedAlive(material)) return result;
  bool const oldFrameShader = IsLegacyOldFrameShader(material);
  result.reserve(declaredTextures.size());
  for (auto const& [name, data] : declaredTextures) {
    bool const referenced = data.propertyId != 0 &&
        ((oldFrameShader && IsOldFrameDeclaredTexture(name)) ||
         material->HasProperty(data.propertyId));
    if (!referenced || !IsManagedAlive(data.texture) ||
        !IsTextureArray(data.texture->get_descriptor())) {
      continue;
    }
    result.push_back(LegacyDeclaredTextureInput{name, data.propertyId, data.texture});
  }
  return result;
}

// Hidden/Old's _Old1.._Old4 are serialized as material texture properties in
// 3 Big Shots.  A shader global cannot override those material-local slots;
// the null serialized values resolve to the shader default (white).  For the
// immediate OnRenderImage path, make one private material per eye and bind
// genuine Tex2D copies of the authored stereo captures directly on it.
UnityEngine::Material* BuildLegacyEyeMaterial(
    UnityEngine::Rendering::CommandBuffer* commandBuffer,
    UnityEngine::Material* sourceMaterial, int eye,
    std::vector<LegacyDeclaredTextureInput> const& inputs,
    std::vector<UnityEngine::RenderTexture*>* retainedTextures,
    std::vector<UnityEngine::Material*>* retainedMaterials) {
  if (!IsLegacyOldFrameShader(sourceMaterial) || inputs.empty() ||
      retainedTextures == nullptr || retainedMaterials == nullptr) {
    return sourceMaterial;
  }

  auto* clone = UnityEngine::Material::New_ctor(sourceMaterial);
  if (!IsManagedAlive(clone)) return sourceMaterial;

  bool boundAny = false;
  for (auto const& input : inputs) {
    if (!IsManagedAlive(input.texture) || input.propertyId == 0) continue;
    auto descriptor = input.texture->get_descriptor();
    if (!IsTextureArray(descriptor)) continue;
    descriptor.set_dimension(UnityEngine::Rendering::TextureDimension::Tex2D);
    descriptor.set_volumeDepth(1);
    descriptor.set_vrUsage(UnityEngine::VRTextureUsage::None);
    descriptor.set_msaaSamples(1);
    descriptor.set_depthBufferBits(0);

    auto temp = UnityEngine::RenderTexture::GetTemporary(descriptor);
    auto* tempPtr = temp.unsafePtr();
    if (!IsManagedAlive(tempPtr)) continue;
    tempPtr->set_filterMode(input.texture->get_filterMode());
    retainedTextures->push_back(tempPtr);

    // Use the exact array-slice -> Tex2D copy convention from Commit 109,
    // which is already proven on-device by Luminescent's mirroring fix.
    auto declaredEyeId = ToTargetId(input.texture);
    declaredEyeId.m_MipLevel = 0;
    declaredEyeId.m_DepthSlice = eye;
    commandBuffer->CopyTexture(declaredEyeId, ToTargetId(tempPtr));
    clone->SetTexture(input.propertyId, static_cast<UnityEngine::Texture*>(tempPtr));
    boundAny = true;
  }

  if (!boundAny) {
    UnityEngine::Object::Destroy(clone);
    return sourceMaterial;
  }
  retainedMaterials->push_back(clone);
  return clone;
}

bool QueueStereoMaterialBlit(
    UnityEngine::Rendering::CommandBuffer* commandBuffer,
    UnityEngine::RenderTexture* source,
    UnityEngine::RenderTexture* destination,
    UnityEngine::Material* material, int pass,
    bool forceLegacyPerEye,
    std::vector<LegacyDeclaredTextureInput> const& legacyDeclaredInputs,
    std::vector<UnityEngine::RenderTexture*>* retainedTextures = nullptr,
    std::vector<UnityEngine::Material*>* retainedMaterials = nullptr) {
  if (commandBuffer == nullptr || !IsManagedAlive(source) ||
      !IsManagedAlive(destination) || !IsManagedAlive(material) ||
      !UsesTextureArrayStereo()) {
    return false;
  }

  auto sourceDescriptor = source->get_descriptor();
  auto destinationDescriptor = destination->get_descriptor();
  if (!IsTextureArray(sourceDescriptor) || !IsTextureArray(destinationDescriptor)) {
    return false;
  }

  static int const perEyeProperty = UnityEngine::Shader::PropertyToID(u"_VivifyPerEyeBlit");
  bool const materialOptIn = forceLegacyPerEye ||
                             (material->HasProperty(perEyeProperty) &&
                              material->GetFloat(perEyeProperty) > 0.5f);
  if (!materialOptIn) return false;

  // Commit 109's proven compatibility bridge: the old fullscreen shaders use
  // sampler2D _MainTex, so each XR array eye is first copied to a real Tex2D.
  auto sourceId = ToTargetId(source);
  auto destinationId = ToTargetId(destination);
  UnityEngine::Vector2 const scale(1.0f, 1.0f);
  UnityEngine::Vector2 const offset(0.0f, 0.0f);

  static int const legacyEyeSourceId =
      UnityEngine::Shader::PropertyToID(u"_VivifyLegacyEyeSource");
  auto eyeSourceId =
      UnityEngine::Rendering::RenderTargetIdentifier::op_Implicit___UnityEngine__Rendering__RenderTargetIdentifier(
          legacyEyeSourceId);
  commandBuffer->GetTemporaryRT(legacyEyeSourceId, sourceDescriptor.get_width(),
                                sourceDescriptor.get_height(), 0,
                                source->get_filterMode(),
                                sourceDescriptor.get_graphicsFormat());

  for (int eye = 0; eye < 2; ++eye) {
    auto sourceEyeId = sourceId;
    sourceEyeId.m_MipLevel = 0;
    sourceEyeId.m_DepthSlice = eye;
    commandBuffer->CopyTexture(sourceEyeId, eyeSourceId);

    UnityEngine::Material* eyeMaterial = BuildLegacyEyeMaterial(
        commandBuffer, material, eye, legacyDeclaredInputs,
        retainedTextures, retainedMaterials);

    commandBuffer->SetGlobalFloat(StereoActiveEyePropertyId(),
                                  static_cast<float>(eye));
    commandBuffer->Blit_Identifier(eyeSourceId, destinationId, eyeMaterial, pass,
                                   scale, offset, -1, eye);
  }

  commandBuffer->ReleaseTemporaryRT(legacyEyeSourceId);
  commandBuffer->SetGlobalFloat(StereoActiveEyePropertyId(), 0.0f);
  return true;
}

int PerEyeBlitPropertyId() {
  static int id = UnityEngine::Shader::PropertyToID(u"_VivifyPerEyeBlit");
  return id;
}

int StereoActiveEyePropertyId() {
  static int id = UnityEngine::Shader::PropertyToID(u"_StereoActiveEye");
  return id;
}

// CopyTexture preserves an owned capture without running another full-screen
// fragment pass. The destination follows Vivify's XR consumer contract; when a
// targetless Quest helper camera exposes a mono source in Multiview, duplicate
// that source into both slices so sampler2DArray consumers never see a missing eye.
bool CopyCapturedTexture(UnityEngine::RenderTexture* source,
                         UnityEngine::RenderTexture* destination,
                         int sourceEye) {
  if (!IsManagedAlive(source) || !IsManagedAlive(destination)) return false;
  try {
    auto sourceDescriptor = source->get_descriptor();
    auto destinationDescriptor = destination->get_descriptor();
    bool const sourceIsArray = IsTextureArray(sourceDescriptor);
    bool const destinationIsArray = IsTextureArray(destinationDescriptor);
    if (!sourceIsArray && destinationIsArray) {
      if (sourceEye == 0 || sourceEye == 1) {
        // Some Quest/Unity versions invoke OnRenderImage once per physical eye
        // even in Multiview while exposing a mono source. Preserve that eye in
        // its matching array slice instead of cloning one eye into both.
        UnityEngine::Graphics::CopyTexture(source, 0, 0, destination, sourceEye, 0);
      } else {
        // Last-resort fallback for a genuinely mono callback. This is preferable
        // to leaving one array slice undefined, and diagnostics make it visible.
        UnityEngine::Graphics::CopyTexture(source, 0, 0, destination, 0, 0);
        UnityEngine::Graphics::CopyTexture(source, 0, 0, destination, 1, 0);
      }
    } else if (sourceIsArray && !destinationIsArray) {
      int const slice = sourceEye == 1 ? 1 : 0;
      UnityEngine::Graphics::CopyTexture(source, slice, 0, destination, 0, 0);
    } else {
      UnityEngine::Graphics::CopyTexture(source, destination);
    }
    return true;
  } catch (std::exception const& ex) {
  } catch (...) {
  }
  return false;
}
}  // namespace

bool Runtime::CopyStereoRenderTexture(UnityEngine::RenderTexture* src,
                                      UnityEngine::RenderTexture* dest) {
  return CopyStereoArrayNow(src, dest);
}

bool Runtime::TryApplyStereoBlits(UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest,
                                 std::string const& cameraName, int phase) {

  auto descriptor = src->get_descriptor();
  if (!GetExperimentalSeparateEye() || SeparateEye::IsRenderingEye() || cameraName != kMainCameraId ||
      HasSharedEyeEffectTargets() || descriptor.get_dimension() != UnityEngine::Rendering::TextureDimension::Tex2DArray ||
      descriptor.get_volumeDepth() != 2 || descriptor.get_msaaSamples() != 1) return false;
  auto* camera = UnityEngine::Camera::get_current().unsafePtr();
  if (!IsAlive(camera) && IsAlive(_lastMainCameraGO)) camera = _lastMainCameraGO->GetComponent<UnityEngine::Camera*>();
  if (!IsAlive(camera) || camera->get_gameObject().unsafePtr() != _lastMainCameraGO) return false;
  // A PC effect can declare sampler2D even in its stereo program. An array
  // bound to it supplies default/unrelated pixels (Dealer becomes solid yellow).
  // Use the explicit-eye blit donors on ordinary slices of the native image.
  struct Temporary {
    SafePtr<UnityEngine::RenderTexture> value;
    explicit Temporary(UnityEngine::RenderTextureDescriptor d)
        : value(ClampWrap(UnityEngine::RenderTexture::GetTemporary(d).unsafePtr())) {
      if (!value || !IsManagedAlive(value.ptr())) throw std::runtime_error("stereo effect texture allocation failed");
    }
    ~Temporary() { if (value && IsManagedAlive(value.ptr())) UnityEngine::RenderTexture::ReleaseTemporary(value.ptr()); }
    UnityEngine::RenderTexture* get() const { return value.ptr(); }
  };
  struct EyeScope { ~EyeScope() { SeparateEye::EndBlitEye(); } } eyeScope;
  CameraBindings bindings;
  try {
    if (!SeparateEye::BeginBlitEye(camera, 0)) return false;
    bindings.Capture(camera);
    descriptor.set_vrUsage(UnityEngine::VRTextureUsage::None);
    descriptor.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
    descriptor.set_useDynamicScale(false);
    descriptor.set_useMipMap(false); descriptor.set_autoGenerateMips(false);
    descriptor.set_depthBufferBits(0);
    // When the callback provides a compatible persistent array, retain the two
    // completed mono outputs until BOTH eyes and camera restoration succeed.
    // Then publish their slices directly. No intermediate stereo color copy.
    bool directOutput=false;
    if(src!=dest&&CanCopyStereoArray(src,dest)){
      auto actual=dest->get_descriptor(),fixed=actual;
      fixed.set_useDynamicScale(false);fixed.set_useMipMap(false);fixed.set_autoGenerateMips(false);
      directOutput=actual._flags.value__==fixed._flags.value__&&
          actual._memoryless_k__BackingField.value__==UnityEngine::RenderTextureMemoryless::None.value__;
    }
    std::unique_ptr<Temporary> stereo;
    if(!directOutput)stereo=std::make_unique<Temporary>(descriptor);
    descriptor.set_dimension(UnityEngine::Rendering::TextureDimension::Tex2D);
    descriptor.set_volumeDepth(1);
    Temporary input(descriptor), output(descriptor);
    std::unique_ptr<Temporary> rightOutput;
    if(directOutput)rightOutput=std::make_unique<Temporary>(descriptor);
    auto const& names=CameraTextureUsageR138::Names;
    // Union exact donor identities for every effect in this phase, including
    // every runnable shader variant. Missing proof retains the old copies.
    CameraTextureUsageR138::Mask cameraTextures=0;
    auto collect=[&](auto const& effects){for(auto const& effect:effects)cameraTextures|=SeparateEye::BlitCameraTextureMask(effect.data.material);};
    if(phase==0||phase==1)collect(_preEffects);
    if(phase==0||phase==2)collect(_postEffects);
    std::array<SafePtr<UnityEngine::RenderTexture>, 5> globals;
    std::array<std::unique_ptr<Temporary>, 5> slices;
    for (size_t i = 0; i != globals.size(); ++i) {
      if(!CameraTextureUsageR138::Needs(cameraTextures,i))continue;
      if ((i == 0 || i == 4) && !MapShadersNeedSceneDepth().value_or(true)) continue;
      auto* texture = UnityEngine::Shader::GetGlobalTexture(StringW(std::string(names[i]))).unsafePtr();
      if (!IsAlive(texture)) continue;
      auto* rt = il2cpp_utils::try_cast<UnityEngine::RenderTexture>(texture).value_or(nullptr);
      if (!IsAlive(rt)) continue;
      auto d = rt->get_descriptor();
      if (d.get_dimension() != UnityEngine::Rendering::TextureDimension::Tex2DArray) continue;
      if (d.get_volumeDepth() != 2 || d.get_msaaSamples() != 1) throw std::runtime_error("unsupported stereo effect camera texture layout");
      globals[i] = rt;
      d.set_dimension(UnityEngine::Rendering::TextureDimension::Tex2D); d.set_volumeDepth(1);
      d.set_vrUsage(UnityEngine::VRTextureUsage::None); d.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
      d.set_useDynamicScale(false);
      slices[i] = std::make_unique<Temporary>(d);
    }
    for (int eye = 0; eye != 2; ++eye) {
      if (eye != 0 && !SeparateEye::BeginBlitEye(camera, eye)) throw std::runtime_error("right-eye screen effect scope unavailable");
      for (size_t i = 0; i != globals.size(); ++i) if (slices[i]) {
        UnityEngine::Graphics::CopyTexture(globals[i].ptr(), eye, 0, slices[i]->get(), 0, 0);
        UnityEngine::Shader::SetGlobalTexture(StringW(std::string(names[i])), slices[i]->get());
      }
      UnityEngine::Graphics::CopyTexture(src, eye, 0, input.get(), 0, 0);
      auto* eyeOutput=eye==1&&directOutput?rightOutput->get():output.get();
      ApplyBlits(input.get(), eyeOutput, cameraName, phase);
      if(!directOutput)UnityEngine::Graphics::CopyTexture(eyeOutput, 0, 0, stereo->get(), eye, 0);
      SeparateEye::EndBlitEye();
    }
    if (!bindings.Restore()) { SeparateEye::RejectCameraBindings(); return false; }
    if(directOutput){
      UnityEngine::Graphics::CopyTexture(output.get(),0,0,dest,0,0);
      UnityEngine::Graphics::CopyTexture(rightOutput->get(),0,0,dest,1,0);
    }else ApplyBlits(stereo->get(), dest, cameraName, -1);
    return true;
  } catch (Vivify::CSharpException const& ex) {
  } catch (std::exception const& ex) {
  } catch (...) {
  }
  return false;
}


void Runtime::ApplyBlits(UnityEngine::RenderTexture* src, UnityEngine::RenderTexture* dest,
                         std::string const& cameraName, int phase) {

  if (!IsAlive(src) || (dest != nullptr && !IsAlive(dest))) return;

  bool const passthroughOnly = phase < 0 || GetDisableAllBlits() || _isResetting || IsRenderSuspended() ||
                               _currentBeatmapData == nullptr ||
                               (phase == 1 ? _preEffects.empty()
                                           : (phase == 2 ? _postEffects.empty()
                                                         : (_preEffects.empty() && _postEffects.empty())));
  auto destId = (dest != nullptr) ? ToTargetId(dest) : CameraTargetId();
  if (passthroughOnly) {
    if (!CopyStereoArrayNow(src, dest)) UnityEngine::Graphics::Blit(src, dest);
    return;
  }

  if (UsingPcConversion() && TryApplyStereoBlits(src, dest, cameraName, phase)) return;

  bool const nativeFlux=!UsingPcConversion()&&cameraName==kMainCameraId&&LegacyMaps::Key(_selectedLevelPath)=="bs:43999";
  if(nativeFlux) {
    if(_nativeDepthMode<0) {
      std::string mode;std::ifstream("/sdcard/ModData/com.beatgames.beatsaber/Mods/Vivify/FluxDepthMode.txt")>>mode;
      _nativeDepthMode=mode=="raw"?1:mode=="scene"?2:mode=="both"?3:mode=="note"?4:0;
      (void)0;
    }
  }
  RawDepthBlitScope depthScope;

  // R100F: library-only fast path for a single verified full-screen outline
  // pass. No library shader changes. Direct distinct stereo RTs remove both
  // scratch copies and prevent stale scratch pixels/slices. Keep other chains
  // (including overlapping chromatic aberration) on their original path.
  if(nativeFlux && FluxR99LibraryActive() && FluxR100Policy::Enabled(_r99FluxMode) &&
      FluxR99Policy::StripRouting(_r99FluxMode) && !FluxR99Policy::SkipLibraryOutline(_r99FluxMode) && UsesTextureArrayStereo() &&
      src!=dest && CanCopyStereoArray(src,dest)) {
    ActiveBlitEffect const* single=nullptr; size_t count=0;
    auto collect=[&](auto const& effects){for(auto const& e:effects){++count;single=&e;}};
    if(phase==0||phase==1)collect(_preEffects);
    if(phase==0||phase==2)collect(_postEffects);
    if(count==1 && single && single->data.source==kMainCameraId && single->data.targets.size()==1 &&
       single->data.targets.front()==kMainCameraId && !single->data.legacyPerEyeBlit &&
       LegacyShaderName(single->data.material)=="postprocessing/outline" && CanUseBlitMaterial(single->data.material,single->data.pass) &&
       !(single->data.material->HasProperty(PerEyeBlitPropertyId()) && single->data.material->GetFloat(PerEyeBlitPropertyId())>0.5f)) {
      auto* cb=AcquireImageBlitCommandBuffer();
      if(cb) {
        auto prior=UnityEngine::Shader::GetGlobalVector(ScreenParamsId());
        try {
          for(auto* temp:_imageSelfBlitTemps)if(IsAlive(temp))UnityEngine::RenderTexture::ReleaseTemporary(temp);
          _imageSelfBlitTemps.clear();
          cb->SetGlobalFloat(StereoActiveEyePropertyId(),0.0f);
          RecordScreenParams(cb,dest);
          auto target=ToTargetId(dest);target.m_DepthSlice=-1;
          BlitSlice(cb,ToTargetId(src),-1,target,-1,single->data.material,single->data.pass);
          RecordScreenParams(cb,src);
          UnityEngine::Graphics::ExecuteCommandBuffer(cb);
          return;
        } catch(...) {
          // Fall back to the full compositor. Restore the built-in even if
          // the command failed halfway through a draw.
          try { UnityEngine::Shader::SetGlobalVector(ScreenParamsId(),prior); } catch(...) {}
          cb->Clear();
        }
      }
    }
  }

  // Luminescent's legacy Glitch/Pixelate shaders intentionally stay on the
  // normal compositor path. Vivify 0.5.5 (the on-device known-good reference)
  // renders this overlap without the later mono-eye bridge/held-frame special
  // cases; those compatibility layers are what introduced the end hitch and
  // premature blackout regression.

  auto* main = EnsureCachedBlitTexture(_mainBlitTexture, src);
  auto* scratch = EnsureCachedBlitTexture(_scratchBlitTexture, src);
  if (!IsAlive(main) || !IsAlive(scratch)) {
    if (!CopyStereoArrayNow(src, dest)) UnityEngine::Graphics::Blit(src, dest);
    return;
  }

  auto* cb = AcquireImageBlitCommandBuffer();
  if (cb == nullptr) {
    if (!CopyStereoArrayNow(src, dest)) UnityEngine::Graphics::Blit(src, dest);
    return;
  }
  for (auto* temp : _imageSelfBlitTemps) {
    if (IsAlive(temp)) UnityEngine::RenderTexture::ReleaseTemporary(temp);
  }
  _imageSelfBlitTemps.clear();
  // Native stereo is the default. Only explicit _VivifyPerEyeBlit opt-ins
  // use the legacy per-slice path below.
  if (UsesTextureArrayStereo()) {
    cb->SetGlobalFloat(StereoActiveEyePropertyId(), 0.0f);
  }
  bool directInput=false;
  // No changes to native maps, HDR/array/MSAA resolves, multi-effect ordering,
  // self blits or scratch output contents. The mono slice passed by our own
  // explicit-eye bridge is a resolved ordinary texture with no shared writes.
  if(UsingPcConversion()&&SeparateEye::IsBlitEye()&&src!=main&&src!=scratch){
    ActiveBlitEffect const* single=nullptr;size_t count=0;
    auto collect=[&](auto const& effects){for(auto const& e:effects){++count;single=&e;}};
    if(phase==0||phase==1)collect(_preEffects);
    if(phase==0||phase==2)collect(_postEffects);
    if(count==1&&single&&single->data.material&&single->data.source==kMainCameraId&&single->data.targets.size()==1&&
       single->data.targets.front()==kMainCameraId&&!single->data.legacyPerEyeBlit&&CanUseBlitMaterial(single->data.material,single->data.pass)){
      auto a=src->get_descriptor(),b=main->get_descriptor();
      auto fixedA=a,fixedB=b;fixedA.set_useDynamicScale(false);fixedB.set_useDynamicScale(false);
      directInput=a.get_dimension()==UnityEngine::Rendering::TextureDimension::Tex2D&&b.get_dimension()==a.get_dimension()&&
        a.get_volumeDepth()==1&&b.get_volumeDepth()==1&&a.get_msaaSamples()==1&&b.get_msaaSamples()==1&&
        a.get_width()==b.get_width()&&a.get_height()==b.get_height()&&a.get_graphicsFormat().value__==b.get_graphicsFormat().value__&&
        a._flags.value__==fixedA._flags.value__&&b._flags.value__==fixedB._flags.value__&&a._flags.value__==b._flags.value__&&
        a._memoryless_k__BackingField.value__==UnityEngine::RenderTextureMemoryless::None.value__&&
        b._memoryless_k__BackingField.value__==UnityEngine::RenderTextureMemoryless::None.value__&&
        src->get_filterMode().value__==main->get_filterMode().value__&&src->get_wrapMode().value__==main->get_wrapMode().value__;
    }
  }
  // R139: same single-pass optimization for a converted native multiview
  // effect when the original staging transfer would be an exact array copy.
  // The actual effect still renders to the existing scratch; do not use a
  // camera output directly as a write target or modify eye routing.
  if(!directInput&&UsingPcConversion()&&cameraName==kMainCameraId&&!SeparateEye::IsRenderingEye()&&
     !SeparateEye::IsBlitEye()&&src!=main&&src!=scratch&&src!=dest&&CanCopyStereoArray(src,main)){
    ActiveBlitEffect const* single=nullptr;size_t count=0;
    auto collect=[&](auto const& effects){for(auto const& e:effects){++count;single=&e;}};
    if(phase==0||phase==1)collect(_preEffects);
    if(phase==0||phase==2)collect(_postEffects);
    if(count==1&&single&&single->data.material&&single->data.source==kMainCameraId&&single->data.targets.size()==1&&
       single->data.targets.front()==kMainCameraId&&!single->data.legacyPerEyeBlit&&
       CanUseBlitMaterial(single->data.material,single->data.pass)&&SeparateEye::CanUseNativeMaterial(single->data.material)&&
       !(single->data.material->HasProperty(PerEyeBlitPropertyId())&&single->data.material->GetFloat(PerEyeBlitPropertyId())>0.5f)){
      auto a=src->get_descriptor(),b=main->get_descriptor(),fixedA=a,fixedB=b;
      for(auto* fixed:{&fixedA,&fixedB}){fixed->set_useDynamicScale(false);fixed->set_useMipMap(false);fixed->set_autoGenerateMips(false);}
      directInput=src->IsCreated()&&main->IsCreated()&&a.get_volumeDepth()==2&&b.get_volumeDepth()==2&&
        a.get_depthStencilFormat().value__==b.get_depthStencilFormat().value__&&
        a._flags.value__==fixedA._flags.value__&&b._flags.value__==fixedB._flags.value__&&a._flags.value__==b._flags.value__&&
        a._memoryless_k__BackingField.value__==UnityEngine::RenderTextureMemoryless::None.value__&&
        b._memoryless_k__BackingField.value__==UnityEngine::RenderTextureMemoryless::None.value__&&
        src->get_vrUsage().value__==main->get_vrUsage().value__&&src->get_filterMode().value__==main->get_filterMode().value__&&
        src->get_wrapMode().value__==main->get_wrapMode().value__;
    }
  }
  if(!directInput&&!QueueStereoArrayCopy(cb, src, main)) ImportRecordBlit(cb, ToTargetId(src), ToTargetId(main), main);
  auto* mainCurrent = directInput?src:main;
  auto* mainScratch = scratch;
  std::vector<UnityEngine::Material*> legacyMaterialClones;
  bool const r99Library=nativeFlux && FluxR99LibraryActive();
  bool const r99Main=nativeFlux && FluxR99Active() && (r99Library || FluxBloomCompatibilityActive());
  bool const r99ExplicitStereo=r99Library && FluxR99Policy::StripRouting(_r99FluxMode);
  bool const correctScreenParams = UsingPcConversion() || r99Main;

  auto emitBlit = [&](UnityEngine::Rendering::RenderTargetIdentifier srcId,
                      UnityEngine::RenderTexture* sourceTexture,
                      UnityEngine::Rendering::RenderTargetIdentifier dstId,
                      UnityEngine::RenderTexture* destinationTexture,
                      UnityEngine::Material* material, int pass, bool forceLegacyPerEye,
                      std::vector<LegacyDeclaredTextureInput> const& legacyDeclaredInputs) {
    RawDepthBlitScope::Binding* sceneBinding=nullptr;
    RawDepthBlitScope::Binding* noteBinding=nullptr;
    if(nativeFlux&&_nativeDepthMode!=1) {
      auto const shaderName=LegacyShaderName(material);
      auto noteName=RawComparatorNoteTexture(shaderName);
      bool const noteMaskOnly=shaderName=="postprocessing/tile";
      if(!noteName.empty()) for(auto& [name,cam]:_secondaryCameras) {
        if(cam.depthTextureName.value_or("")!=noteName || cam.depthFloatExportFailed || !IsAlive(cam.depthRTs[2]) ||
            cam.depthCapturedFrame!=UnityEngine::Time::get_frameCount())continue;
        auto z=UnityEngine::Shader::GetGlobalVector(u"_ZBufferParams");
        auto const polarity=static_cast<DepthContract::Polarity>(cam.rawDepthPolarity);
        auto decision=noteMaskOnly ? DepthContract::SelectNoteMask(_nativeDepthMode,z.x<0.0f,polarity)
                                   : DepthContract::Select(_nativeDepthMode,z.x<0.0f,polarity);
        auto* rawScene=GlobalDepthRT("_CameraDepthTexture");
        if(decision.scene)sceneBinding=depthScope.Get("_CameraDepthTexture",rawScene);
        if(decision.note)noteBinding=depthScope.Get(noteName,cam.depthRTs[2]);
        bool ok=(!decision.scene||sceneBinding)&&(!decision.note||noteBinding);
        if(!ok){sceneBinding=nullptr;noteBinding=nullptr;}
        break;
      }
      RawDepthBlitScope::Record(cb,sceneBinding,true);RawDepthBlitScope::Record(cb,noteBinding,true);
    }
    if (correctScreenParams) RecordScreenParams(cb, destinationTexture);
    material = BlitMaterialFor(material, destinationTexture);
    if (material == nullptr) {
      if (!QueueStereoArrayCopy(cb, sourceTexture, destinationTexture)) ImportRecordBlit(cb, srcId, dstId, destinationTexture);
    }
    else if (QueueStereoMaterialBlit(cb, sourceTexture, destinationTexture, material, pass,
                                     forceLegacyPerEye, legacyDeclaredInputs,
                                     &_imageSelfBlitTemps, &legacyMaterialClones)) {
      // The material opted in or matched the cached legacy per-slice recipe.
    }
    else if (r99ExplicitStereo && IsAlive(sourceTexture) && IsAlive(destinationTexture) &&
             IsTextureArray(sourceTexture->get_descriptor()) && IsTextureArray(destinationTexture->get_descriptor())) {
      // Explicitly address the whole multiview array. Do not select only the
      // active eye or edit the already headset-confirmed library shader.
      dstId.m_DepthSlice=-1;
      BlitSlice(cb,srcId,-1,dstId,-1,material,pass);
    }
    else if (pass >= 0) ImportRecordBlit(cb, srcId, dstId, destinationTexture, material, pass);
    else ImportRecordBlit(cb, srcId, dstId, destinationTexture, material);
    RawDepthBlitScope::Record(cb,noteBinding,false);RawDepthBlitScope::Record(cb,sceneBinding,false);
  };
  auto renderEffects = [&](std::vector<ActiveBlitEffect> const& effects) {
    // Preserve authored stacking/order exactly. In particular, Lumi's long
    // Glitch and the final Pixelate overlap are both rendered, matching the
    // known-good 0.5.5 behavior instead of suppressing one effect.
    for (auto it = effects.rbegin(); it != effects.rend(); ++it) {
      auto const& data = it->data;
      (void)0;
      if (data.material != nullptr && !CanUseBlitMaterial(data.material, data.pass)) continue;
      // Optional A/B for the one-eye artifact, never enabled by default.
      if(nativeFlux && FluxR99Policy::Library(CurrentSongTime())) {
        if(FluxR99Policy::SkipLibraryOutline(_r99FluxMode) &&
            (LegacyShaderName(data.material)=="postprocessing/outline" || NormalizeAssetKey(data.asset)=="assets/shaders/outline.mat"))continue;
        if(FluxR99Policy::SkipLibraryChroma(_r99FluxMode) &&
            (LegacyShaderName(data.material)=="postprocessing/transversechromaticaberration" || NormalizeAssetKey(data.asset)=="assets/shaders/transversechromaticaberration.mat"))continue;
      }
      // Only BuildLegacyEyeMaterial's Hidden/Old clone consumes these inputs.
      // Avoid scanning all named textures on every ordinary fullscreen pass.
      auto const legacyDeclaredInputs = IsLegacyOldFrameShader(data.material)
          ? CollectLegacyDeclaredTextureInputs(data.material, _declaredTextures)
          : std::vector<LegacyDeclaredTextureInput>{};
      bool const sourceIsMain = data.source == kMainCameraId;
      UnityEngine::RenderTexture* blitSrc = nullptr;
      if (sourceIsMain) blitSrc = mainCurrent;
      else if (auto found = _declaredTextures.find(data.source); found != _declaredTextures.end()) blitSrc = found->second.texture;
      else if (auto found = _secondaryCameras.find(data.source); found != _secondaryCameras.end()) blitSrc = SecondaryCameraColorRT(found->second);
      if (!IsAlive(blitSrc)) continue;
      auto blitSrcId = ToTargetId(blitSrc);
      for (auto const& targetName : data.targets) {
        if (targetName == kMainCameraId) {
          if (sourceIsMain) {
            emitBlit(blitSrcId, blitSrc, ToTargetId(mainScratch), mainScratch,
                     data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
            std::swap(mainCurrent, mainScratch);
            blitSrc = mainCurrent;
            blitSrcId = ToTargetId(mainCurrent);
          } else {
            emitBlit(blitSrcId, blitSrc, ToTargetId(mainCurrent), mainCurrent,
                     data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
          }
        } else if (auto found = _declaredTextures.find(targetName); found != _declaredTextures.end()) {
          auto* target = found->second.texture;
          if (!IsAlive(target)) continue;
          if (target == blitSrc) {
            auto desc = target->get_descriptor();
            auto temp = UnityEngine::RenderTexture::GetTemporary(desc);
            auto* tempPtr = temp.unsafePtr();
            if (!IsManagedAlive(tempPtr)) continue;
            _imageSelfBlitTemps.emplace_back(tempPtr);
            emitBlit(blitSrcId, blitSrc, ToTargetId(tempPtr), tempPtr,
                     data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
            if (!QueueStereoArrayCopy(cb, tempPtr, target)) {
              cb->Blit(ToTargetId(tempPtr), ToTargetId(target));
            }
          } else {
            emitBlit(blitSrcId, blitSrc, ToTargetId(target), target,
                     data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
          }
        }
      }
    }
  };
  if (phase == 0 || phase == 1) renderEffects(_preEffects);
  if (phase == 0 || phase == 2) renderEffects(_postEffects);

  // R98F: R95F bypasses the game's fade along with the expensive pyramid.
  // Reuse the chart's verified stereo BlackOut material *after* map bloom.
  // Only the final 1.4s of native Flux compatibility need this extra draw.
  // Clone for the command lifetime; never mutate the chart's shared asset.
  if(nativeFlux && FluxBloomCompatibilityActive() && (phase==0 || phase==2)){
    float const fade=FluxOutroPolicy::FinalFade(CurrentSongTime());
    if(fade>0.0f){
      auto* original=GetAssetAs<UnityEngine::Material>("assets/shaders/blackout.mat");
      if(IsAlive(original) && CanUseBlitMaterial(original,0)){
        auto* mat=UnityEngine::Material::New_ctor(original);
        if(IsAlive(mat)){
          legacyMaterialClones.emplace_back(mat);
          mat->SetFloat(UnityEngine::Shader::PropertyToID(u"_Transition"),fade);
          mat->SetColor(UnityEngine::Shader::PropertyToID(u"_Color"),UnityEngine::Color(0,0,0,1));
          emitBlit(ToTargetId(mainCurrent),mainCurrent,ToTargetId(mainScratch),mainScratch,mat,0,false,{});
          std::swap(mainCurrent,mainScratch);
        }
      }
    }
  }

  // Return the built-in to the actual camera image size, not the last
  // named texture's size or a stale reflection camera's value.
  if (correctScreenParams) RecordScreenParams(cb, src);
  if (dest != nullptr) {
    if (!QueueStereoArrayCopy(cb, mainCurrent, dest)) {
      ImportRecordBlit(cb, ToTargetId(mainCurrent), destId, dest);
    }
  } else if (UsesTextureArrayStereo() && IsTextureArray(mainCurrent->get_descriptor())) {
    // In Multiview both eyes live in the camera target array. A plain Blit can
    // address only the active layer here; preserve the complete authored array.
    cb->CopyTexture(ToTargetId(mainCurrent), destId);
  } else {
    ImportRecordBlit(cb, ToTargetId(mainCurrent), destId, dest);
  }
  // If execution aborts before the final reset command, restore the
  // incoming value. Do not touch the native Android-only render path.
  if (correctScreenParams) {
    auto const prior = UnityEngine::Shader::GetGlobalVector(ScreenParamsId());
    try {
      UnityEngine::Graphics::ExecuteCommandBuffer(cb);
    } catch (...) {
      try { UnityEngine::Shader::SetGlobalVector(ScreenParamsId(), prior); } catch (...) {}
      throw;
    }
  } else {
    UnityEngine::Graphics::ExecuteCommandBuffer(cb);
  }
  for (auto* material : legacyMaterialClones) {
    if (IsManagedAlive(material)) UnityEngine::Object::Destroy(material);
  }
  legacyMaterialClones.clear();
  for (auto* temp : _imageSelfBlitTemps) {
    if (IsAlive(temp)) UnityEngine::RenderTexture::ReleaseTemporary(temp);
  }
  _imageSelfBlitTemps.clear();
}

UnityEngine::Material* Runtime::BlitMaterialFor(UnityEngine::Material* material,
                                                UnityEngine::RenderTexture* destination) {
  if (UsingPcConversion()) { auto* copy = SeparateEye::BlitMaterial(material); if (copy != material) return copy; }
  if (material == nullptr || _singleViewShaders.empty() || !IsAlive(material) || !IsAlive(destination)) {
    return material;
  }
  auto descriptor = destination->get_descriptor();
  if (descriptor.get_dimension() == UnityEngine::Rendering::TextureDimension::Tex2DArray ||
      descriptor.get_volumeDepth() > 1) {
    return material;
  }
  auto* shader = material->get_shader().unsafePtr();
  if (!IsAlive(shader)) return material;
  auto const singleView = _singleViewShaders.find(ShaderNameForLog(shader));
  if (singleView == _singleViewShaders.end() || !IsAlive(singleView->second)) return material;
  auto& copy = _singleViewBlitMaterials[material];
  if (!IsAlive(copy)) {
    copy = UnityEngine::Material::New_ctor(material);
    copy->set_shader(singleView->second);
    copy->set_hideFlags(UnityEngine::HideFlags::DontUnloadUnusedAsset);
    (void)0;
  } else {
    copy->CopyPropertiesFromMaterial(material);
    if(copy->get_shader().unsafePtr()!=singleView->second)copy->set_shader(singleView->second);
  }
  return copy;
}

// Keeps each single-view blit copy in step with its original, which the map
// animates (SetMaterialProperty, AnimateTrack). Once a frame, before blits run.
void Runtime::SyncSingleViewBlitMaterials() {
  for (auto const& [original, copy] : _singleViewBlitMaterials) {
    if (!IsAlive(original) || !IsAlive(copy)) continue;
    copy->CopyPropertiesFromMaterial(original);
  }
}


void Runtime::CacheMainRenderDescriptor(UnityEngine::RenderTexture* src) {
  if (!IsAlive(src)) return;
  auto desc = src->get_descriptor();

  desc.set_msaaSamples(1);
  desc.set_depthBufferBits(0);
  desc.set_width(EffectSize(desc.get_width()));
  desc.set_height(EffectSize(desc.get_height()));
  if(FluxR99Active() && (FluxR99LibraryActive() || FluxBloomCompatibilityActive())) {
    // The owned scratch buffers must not be memoryless or dynamically scaled
    // a second time; the source descriptor already reflects the XR allocation.
    desc.set_useDynamicScale(false);
    desc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
    auto xr=FluxR99Policy::XRStamp{UnityEngine::XR::XRSettings::get_eyeTextureWidth(),
      UnityEngine::XR::XRSettings::get_eyeTextureHeight(),UnityEngine::XR::XRSettings::get_stereoRenderingMode().value__,
      UnityEngine::XR::XRSettings::get_renderViewportScale()};
    bool const changed=_hasMainDescriptor && (_cachedMainDescriptor.get_width()!=desc.get_width() ||
      _cachedMainDescriptor.get_height()!=desc.get_height() || _cachedMainDescriptor.get_graphicsFormat().value__!=desc.get_graphicsFormat().value__ ||
      _cachedMainDescriptor.get_dimension().value__!=desc.get_dimension().value__ || _cachedMainDescriptor.get_volumeDepth()!=desc.get_volumeDepth() ||
      (xr.valid() && _r99CompositorXR.valid() && !(xr==_r99CompositorXR)));
    if(changed) {
      ReleaseCachedBlitTextures();
      // Declared textures are recreated by their existing descriptor check;
      // do not discard temporal history just because the viewport scale moved.
      (void)0;
    }
    if(xr.valid())_r99CompositorXR=xr;
  }
  _cachedMainDescriptor = desc;
  _cachedMainVrUsage = src->get_vrUsage().value__;
  _hasMainDescriptor = true;
  EnsureDeclaredTextures();
}

void Runtime::EnsureDeclaredTextures() {
  if (!_hasMainDescriptor || _declaredTextures.empty()) return;

  int const maxTextureSize = std::max(1, UnityEngine::SystemInfo::get_maxTextureSize());
  bool const cheapOutro=FluxBloomCompatibilityActive() && !UsingPcConversion() &&
      LegacyMaps::Key(_selectedLevelPath)=="bs:43999" && _preloadedBundlePath.ends_with(".r94f.vivify") &&
      _preloadedBundlePath.find("triangle-")!=std::string::npos &&
      _preloadedBundlePath.find("triangle-r133-full-")==std::string::npos &&
      _preloadedBundlePath.find("triangle-r100f-r102f-r134-")==std::string::npos && CurrentSongTime()>=151.75f;
  for (auto& [name, data] : _declaredTextures) {
    auto descriptor = _cachedMainDescriptor;
    int width = std::clamp(data.width.value_or(descriptor.get_width()), 1, maxTextureSize);
    int height = std::clamp(data.height.value_or(descriptor.get_height()), 1, maxTextureSize);
    width = std::clamp(static_cast<int>(width / data.xRatio), 1, maxTextureSize);
    height = std::clamp(static_cast<int>(height / data.yRatio), 1, maxTextureSize);
    if(cheapOutro && FluxOutroPolicy::BloomTarget(name)){
      width=std::max(1,width*3/4);height=std::max(1,height*3/4);
    }
    descriptor.set_width(width);
    descriptor.set_height(height);
    descriptor.set_msaaSamples(1);
    descriptor.set_depthBufferBits(0);
    if (data.format.has_value()) {
      descriptor.set_colorFormat(
          SupportedRenderTextureFormat(data.format.value(), "CreateScreenTexture:" + name));
    }

    bool recreate = !IsAlive(data.texture) || !data.texture->IsCreated();
    if (!recreate) {
      auto current = data.texture->get_descriptor();
      recreate = current.get_width() != descriptor.get_width() ||
                 current.get_height() != descriptor.get_height() ||
                 current.get_graphicsFormat().value__ != descriptor.get_graphicsFormat().value__ ||
                 current.get_depthStencilFormat().value__ != descriptor.get_depthStencilFormat().value__ ||
                 current.get_dimension().value__ != descriptor.get_dimension().value__ ||
                 current.get_volumeDepth() != descriptor.get_volumeDepth() ||
                 current.get_msaaSamples() != descriptor.get_msaaSamples() ||
                 data.texture->get_vrUsage().value__ != _cachedMainVrUsage;
    }
    if (recreate) {
      if (IsAlive(data.texture)) UnityEngine::Object::Destroy(data.texture);
      data.texture = UnityEngine::RenderTexture::New_ctor(descriptor);
      if (IsAlive(data.texture) && data.filterMode.has_value()) {
        data.texture->set_filterMode(data.filterMode.value());
      }
      if (!IsAlive(data.texture) || !data.texture->Create()) {
        (void)0;
        if (IsAlive(data.texture)) UnityEngine::Object::Destroy(data.texture);
        data.texture = nullptr;
        UnityEngine::Shader::SetGlobalTexture(
            data.propertyId, static_cast<UnityEngine::Texture*>(nullptr));
        continue;
      }
      ClearRenderTexture(data.texture);
      (void)0;
    }
    UnityEngine::Shader::SetGlobalTexture(
        data.propertyId, static_cast<UnityEngine::Texture*>(data.texture));
  }
}

bool Runtime::EnsureMidRenderTextures() {
  if (!_hasMainDescriptor) return false;
  auto matchesMainDescriptor = [this](UnityEngine::RenderTexture* texture) {
    if (!IsAlive(texture) || !texture->IsCreated()) return false;
    auto actual = texture->get_descriptor();
    return actual.get_width() == _cachedMainDescriptor.get_width() &&
           actual.get_height() == _cachedMainDescriptor.get_height() &&
           actual.get_graphicsFormat().value__ == _cachedMainDescriptor.get_graphicsFormat().value__ &&
           actual.get_dimension().value__ == _cachedMainDescriptor.get_dimension().value__ &&
           actual.get_volumeDepth() == _cachedMainDescriptor.get_volumeDepth() &&
           texture->get_vrUsage().value__ == _cachedMainVrUsage;
  };
  bool const mismatch = !matchesMainDescriptor(_midMainRT) ||
                        !matchesMainDescriptor(_midScratchRT);
  if (!mismatch) return true;
  // Persistent command buffers retain these render-target identifiers across
  // frames. Detach them before replacing a descriptor-owned texture.
  RemoveMidRenderCommandBuffers();
  ReleaseMidRenderTextures();
  _midMainRT = UnityEngine::RenderTexture::New_ctor(_cachedMainDescriptor);
  _midScratchRT = UnityEngine::RenderTexture::New_ctor(_cachedMainDescriptor);
  if (!IsAlive(_midMainRT) || !IsAlive(_midScratchRT) || !_midMainRT->Create() || !_midScratchRT->Create()) {
    ReleaseMidRenderTextures();
    return false;
  }
  ClearRenderTexture(_midMainRT);
  ClearRenderTexture(_midScratchRT);
  return true;
}

void Runtime::ReleaseMidRenderTextures() {
  if (IsAlive(_midMainRT)) {
    UnityEngine::Object::Destroy(_midMainRT);
  }
  if (IsAlive(_midScratchRT)) {
    UnityEngine::Object::Destroy(_midScratchRT);
  }
  _midMainRT = nullptr;
  _midScratchRT = nullptr;
}

UnityEngine::Rendering::CommandBuffer* Runtime::AcquireImageBlitCommandBuffer() {
  if (!_imageBlitCommandBuffer) {
    auto* created = UnityEngine::Rendering::CommandBuffer::New_ctor();
    if (created == nullptr) return nullptr;
    _imageBlitCommandBuffer.emplace(created);
    _imageCommandBufferCreates++;
  }
  auto* commandBuffer = _imageBlitCommandBuffer.ptr();
  if (commandBuffer != nullptr) {
    commandBuffer->Clear();
    _imageBlitExecutions++;
  }
  return commandBuffer;
}

void Runtime::ReleaseImageBlitCommandBuffer(bool canTouchNative) {
  if (canTouchNative) {
    for (auto* temp : _imageSelfBlitTemps) {
      if (IsAlive(temp)) UnityEngine::RenderTexture::ReleaseTemporary(temp);
    }
  }
  _imageSelfBlitTemps.clear();
  if (_imageBlitCommandBuffer) {
    auto* commandBuffer = _imageBlitCommandBuffer.ptr();
    if (canTouchNative && commandBuffer != nullptr) {
      commandBuffer->ReleaseBuffer();
      commandBuffer->Dispose();
    }
    _imageBlitCommandBuffer.clear();
  }
}

UnityEngine::Rendering::CommandBuffer* Runtime::BuildMidRenderCommandBuffer(
    std::vector<ActiveBlitEffect> const& effects) {
  using RTI = UnityEngine::Rendering::RenderTargetIdentifier;
  auto* cb = UnityEngine::Rendering::CommandBuffer::New_ctor();
  if (cb == nullptr) return nullptr;
  // Same safety rule as the OnRenderImage chain: Unity's Multiview instance
  // ID selects the eye, while the legacy selector remains neutral.
  if (UsesTextureArrayStereo()) {
    cb->SetGlobalFloat(StereoActiveEyePropertyId(), 0.0f);
  }
  RTI srcId{};
  srcId._ctor(UnityEngine::Rendering::BuiltinRenderTextureType::CurrentActive);
  RTI dstId{};
  dstId._ctor(UnityEngine::Rendering::BuiltinRenderTextureType::CameraTarget);
  // The main Quest camera is a two-slice Multiview target. Preserve both slices
  // when entering the mid-render chain; a normal Blit only follows the active
  // eye and caused one-eye/black feedback in maps with layered camera effects.
  if (UsesTextureArrayStereo() && IsTextureArray(_midMainRT->get_descriptor())) {
    cb->CopyTexture(srcId, ToTargetId(_midMainRT));
  } else {
    cb->Blit(srcId, ToTargetId(_midMainRT));
  }

  auto* mainCurrent = _midMainRT;
  auto* mainScratch = _midScratchRT;
  bool const correctScreenParams = UsingPcConversion();

  auto emitBlit = [&](RTI blitSrc, UnityEngine::RenderTexture* sourceTexture,
                      RTI blitDst, UnityEngine::RenderTexture* destinationTexture,
                      UnityEngine::Material* material, int pass, bool forceLegacyPerEye,
                      std::vector<LegacyDeclaredTextureInput> const& legacyDeclaredInputs) {
    if (correctScreenParams) RecordScreenParams(cb, destinationTexture);
    material = BlitMaterialFor(material, destinationTexture);
    if (material == nullptr) {
      if (!QueueStereoArrayCopy(cb, sourceTexture, destinationTexture)) {
        ImportRecordBlit(cb, blitSrc, blitDst, destinationTexture);
      }
    } else if (pass >= 0) {
      if (!QueueStereoMaterialBlit(cb, sourceTexture, destinationTexture, material, pass,
                                   forceLegacyPerEye, legacyDeclaredInputs)) {
        ImportRecordBlit(cb, blitSrc, blitDst, destinationTexture, material, pass);
      }
    } else {
      if (!QueueStereoMaterialBlit(cb, sourceTexture, destinationTexture, material, -1,
                                   forceLegacyPerEye, legacyDeclaredInputs)) {
        ImportRecordBlit(cb, blitSrc, blitDst, destinationTexture, material);
      }
    }
  };

  for (auto it = effects.rbegin(); it != effects.rend(); ++it) {
    auto const& data = it->data;
    if (data.material != nullptr && !CanUseBlitMaterial(data.material, data.pass)) continue;
    auto const legacyDeclaredInputs =
        CollectLegacyDeclaredTextureInputs(data.material, _declaredTextures);
    bool const sourceIsMain = data.source == kMainCameraId;
    UnityEngine::RenderTexture* blitSrcTexture = nullptr;
    if (sourceIsMain) {
      blitSrcTexture = mainCurrent;
    } else if (auto found = _declaredTextures.find(data.source); found != _declaredTextures.end()) {
      blitSrcTexture = found->second.texture;
    } else if (auto found = _secondaryCameras.find(data.source); found != _secondaryCameras.end()) {
      blitSrcTexture = SecondaryCameraColorRT(found->second);
    }
    if (!IsAlive(blitSrcTexture)) continue;
    auto blitSrcId = ToTargetId(blitSrcTexture);
    for (auto const& targetName : data.targets) {
      if (targetName == kMainCameraId) {
        if (sourceIsMain) {
          emitBlit(blitSrcId, blitSrcTexture, ToTargetId(mainScratch), mainScratch,
                   data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
          std::swap(mainCurrent, mainScratch);
          blitSrcTexture = mainCurrent;
          blitSrcId = ToTargetId(mainCurrent);
        } else {

          emitBlit(blitSrcId, blitSrcTexture, ToTargetId(mainCurrent), mainCurrent,
                   data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
        }
      } else if (auto found = _declaredTextures.find(targetName); found != _declaredTextures.end()) {
        auto* target = found->second.texture;
        if (!IsAlive(target)) continue;
        if (target == blitSrcTexture) {
          auto descriptor = target->get_descriptor();
          descriptor.set_msaaSamples(1);
          descriptor.set_depthBufferBits(0);
          auto* tempPtr = UnityEngine::RenderTexture::New_ctor(descriptor);
          if (!IsAlive(tempPtr) || !tempPtr->Create()) {
            if (IsAlive(tempPtr)) UnityEngine::Object::Destroy(tempPtr);
            continue;
          }
          ClearRenderTexture(tempPtr);
          _midSelfBlitTemps.emplace_back(tempPtr);
          emitBlit(blitSrcId, blitSrcTexture, ToTargetId(tempPtr), tempPtr,
                   data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
          if (!QueueStereoArrayCopy(cb, tempPtr, target)) {
            cb->Blit(ToTargetId(tempPtr), ToTargetId(target));
          }
        } else {
          emitBlit(blitSrcId, blitSrcTexture, ToTargetId(target), target,
                   data.material, data.pass, data.legacyPerEyeBlit, legacyDeclaredInputs);
        }
      }
    }
  }

  // The buffer executes again every frame: restore the main target's
  // dimensions inside the recorded commands, not via a CPU-side snapshot.
  if (correctScreenParams) {
    RecordScreenParams(cb, _cachedMainDescriptor.get_width(), _cachedMainDescriptor.get_height());
  }
  if (UsesTextureArrayStereo() && IsTextureArray(mainCurrent->get_descriptor())) {
    cb->CopyTexture(ToTargetId(mainCurrent), dstId);
  } else {
    cb->Blit(ToTargetId(mainCurrent), dstId);
  }
  return cb;
}

std::size_t Runtime::ComputeMidRenderSignature() {
  std::size_t signature = 0xcbf29ce484222325ULL;
  auto combine = [&signature](std::size_t value) {
    signature ^= value + 0x9e3779b97f4a7c15ULL + (signature << 6) + (signature >> 2);
  };
  auto combineString = [&combine](std::string const& value) {
    combine(std::hash<std::string>{}(value));
  };
  auto resolveTexture = [this](std::string const& name) -> UnityEngine::RenderTexture* {
    if (name == kMainCameraId) return _midMainRT;
    if (auto found = _declaredTextures.find(name); found != _declaredTextures.end()) {
      return found->second.texture;
    }
    if (auto found = _secondaryCameras.find(name); found != _secondaryCameras.end()) {
      return SecondaryCameraColorRT(found->second);
    }
    return nullptr;
  };

  combine(static_cast<std::size_t>(_cachedMainDescriptor.get_width()));
  combine(static_cast<std::size_t>(_cachedMainDescriptor.get_height()));
  combine(static_cast<std::size_t>(_cachedMainDescriptor.get_graphicsFormat().value__));
  combine(static_cast<std::size_t>(_cachedMainDescriptor.get_dimension().value__));
  combine(static_cast<std::size_t>(_cachedMainDescriptor.get_volumeDepth()));
  combine(static_cast<std::size_t>(_cachedMainVrUsage));
  combine(reinterpret_cast<std::uintptr_t>(_midMainRT));
  combine(reinterpret_cast<std::uintptr_t>(_midScratchRT));

  for (std::size_t bucket = 0; bucket < _midEffects.size(); ++bucket) {
    combine(bucket);
    combine(_midEffects[bucket].size());
    for (auto const& effect : _midEffects[bucket]) {
      auto const& data = effect.data;
      combine(reinterpret_cast<std::uintptr_t>(data.material));
      combine(static_cast<std::size_t>(data.pass));
      combine(static_cast<std::size_t>(data.priority));
      combine(std::hash<float>{}(effect.expireTime));
      combineString(data.source);
      combine(reinterpret_cast<std::uintptr_t>(resolveTexture(data.source)));
      combine(data.targets.size());
      for (auto const& target : data.targets) {
        combineString(target);
        combine(reinterpret_cast<std::uintptr_t>(resolveTexture(target)));
      }
    }
  }
  return signature;
}

void Runtime::AddMidRenderCommandBuffers(UnityEngine::Camera* camera, CameraApplier* owner) {

  if (!IsCameraApplierCurrent(owner)) return;
  if (!IsAlive(camera) || GetDisableAllBlits() ||
      _isResetting || IsRenderSuspended() || _currentBeatmapData == nullptr ||
      !HasMidRenderEffects()) {
    RemoveMidRenderCommandBuffers();
    return;
  }

  if (!EnsureMidRenderTextures()) {
    RemoveMidRenderCommandBuffers();
    return;
  }

  std::size_t const signature = ComputeMidRenderSignature();
  if (_midCommandBufferCamera == camera && _midCommandBufferOwner == owner &&
      !_activeMidCommandBuffers.empty() &&
      _midRenderCommandCache.Matches(_lifecycle.Generation(),
                                     reinterpret_cast<std::uintptr_t>(owner), signature)) {
    _midCommandBufferCacheHits++;
    return;
  }

  RemoveMidRenderCommandBuffers();

  static constexpr std::array<int32_t, kMidRenderOrderCount> kOrderEvents = {
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_BeforeSkybox),
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_AfterSkybox),
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_BeforeForwardOpaque),
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_AfterForwardOpaque),
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_BeforeForwardAlpha),
      static_cast<int32_t>(UnityEngine::Rendering::CameraEvent::__CameraEvent_Unwrapped::__E_AfterForwardAlpha),
  };
  for (int bucket = 0; bucket < kMidRenderOrderCount; bucket++) {
    auto const& effects = _midEffects[bucket];
    if (effects.empty()) continue;
    auto* cb = BuildMidRenderCommandBuffer(effects);
    if (cb == nullptr) continue;
    camera->AddCommandBuffer(UnityEngine::Rendering::CameraEvent(kOrderEvents[bucket]), cb);

    _activeMidCommandBuffers.emplace_back(kOrderEvents[bucket],
                                          SafePtr<UnityEngine::Rendering::CommandBuffer>(cb));
  }
  _midCommandBufferCamera = camera;
  _midCommandBufferOwner = owner;
  if (!_activeMidCommandBuffers.empty()) {
    _midRenderCommandCache.Commit(_lifecycle.Generation(),
                                  reinterpret_cast<std::uintptr_t>(owner), signature);
    _midCommandBufferRebuilds++;
  }
}

void Runtime::RemoveMidRenderCommandBuffers(CameraApplier* owner) {
  if (owner != nullptr && owner != _midCommandBufferOwner) return;
  for (auto& [cameraEvent, cb] : _activeMidCommandBuffers) {
    if (!cb) continue;
    if (IsAlive(_midCommandBufferCamera)) {
      _midCommandBufferCamera->RemoveCommandBuffer(UnityEngine::Rendering::CameraEvent(cameraEvent), cb.ptr());
    }
    cb->Dispose();
  }
  _activeMidCommandBuffers.clear();
  _midCommandBufferCamera = nullptr;
  _midCommandBufferOwner = nullptr;
  _midRenderCommandCache.Invalidate();

  for (auto* temp : _midSelfBlitTemps) {
    if (IsAlive(temp)) UnityEngine::Object::Destroy(temp);
  }
  _midSelfBlitTemps.clear();
}

UnityEngine::RenderTexture* Runtime::EnsureCachedBlitTexture(UnityEngine::RenderTexture*& texture,
                                                             UnityEngine::RenderTexture* src) {
  auto desc = src->get_descriptor();
  desc.set_msaaSamples(1);
  desc.set_depthBufferBits(0);
  desc.set_width(EffectSize(desc.get_width()));
  desc.set_height(EffectSize(desc.get_height()));
  bool const fixedR99=FluxR99Active() && (FluxR99LibraryActive() || FluxBloomCompatibilityActive());
  // Sampled across render passes: never inherit memoryless color from XR.
  desc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
  if(fixedR99) desc.set_useDynamicScale(false);
  if (IsAlive(texture)) {
    auto actual = texture->get_descriptor();
    // R100F.1: bs-cordl 4008 exposes descriptor setters and backing fields,
    // but not the dynamic-scale or memoryless getters. Compare the original
    // flags against a copy with dynamic scaling disabled, without mutating
    // the live texture or hard-coding Unity's internal flag bit.
    auto fixedActual = actual;
    if (fixedR99) fixedActual.set_useDynamicScale(false);
    bool const matches = texture->IsCreated() &&
                         actual.get_width() == desc.get_width() &&
                         actual.get_height() == desc.get_height() &&
                         actual.get_graphicsFormat().value__ == desc.get_graphicsFormat().value__ &&
                         actual.get_dimension().value__ == desc.get_dimension().value__ &&
                         actual.get_volumeDepth() == desc.get_volumeDepth() &&
                         texture->get_vrUsage().value__ == src->get_vrUsage().value__ &&
                         actual._memoryless_k__BackingField.value__ == UnityEngine::RenderTextureMemoryless::None.value__ &&
                         (!fixedR99 || actual._flags.value__ == fixedActual._flags.value__);
    if (matches) {
      return texture;
    }
    ReleaseRenderTexture(texture);
  }
  texture = UnityEngine::RenderTexture::New_ctor(desc);
  if (!IsAlive(texture)) { texture = nullptr; return nullptr; }
  if (!texture->Create()) { ReleaseRenderTexture(texture); return nullptr; }
  ClearRenderTexture(texture);
  return texture;
}

void Runtime::ReleaseRenderTexture(UnityEngine::RenderTexture*& texture) {
  if (IsAlive(texture)) {
    UnityEngine::Object::Destroy(texture);
  }
  texture = nullptr;
}

void Runtime::ReleaseCachedBlitTextures() {
  ReleaseRenderTexture(_mainBlitTexture);
  ReleaseRenderTexture(_scratchBlitTexture);
  ReleaseImageBlitCommandBuffer(true);
}

bool Runtime::CanUseBlitMaterial(UnityEngine::Material* material, int pass) const {
  if (!IsAlive(material)) {
    return false;
  }
  auto cachedShaderValidity = _blitMaterialValidCache.find(material);
  bool const shaderValidityCached =
      cachedShaderValidity != _blitMaterialValidCache.end();
  if (cachedShaderValidity != _blitMaterialValidCache.end() &&
      !cachedShaderValidity->second) {
    return false;
  }
  if (_genericFallbackMaterials.contains(material)) {
    _blitMaterialValidCache[material] = false;
    (void)0;
    return false;
  }
  if (!shaderValidityCached) {
    auto shader = material->get_shader();
    auto* rawShader = shader.unsafePtr();
    auto shaderName = ShaderNameForLog(rawShader);
    if (!IsAlive(rawShader) || !rawShader->get_isSupported() ||
        IsInternalErrorShaderName(shaderName)) {
      (void)0;
      _blitMaterialValidCache[material] = false;
      return false;
    }
    _blitMaterialValidCache[material] = true;
  }
  int const passCount = material->get_passCount();
  if (passCount <= 0 || (pass >= 0 && pass >= passCount)) {

    (void)0;
    return false;
  }
  return true;
}

PostProcessingOrder Runtime::ParsePostProcessingOrder(rapidjson::Value const& json) {
  auto order = ReadStringView(json, "order");
  if (!order.has_value()) return PostProcessingOrder::AfterMainEffect;
  std::string normalized = NormalizeAssetKey(*order);
  if (normalized == "beforemaineffect") return PostProcessingOrder::BeforeMainEffect;
  if (normalized == "beforeskybox") return PostProcessingOrder::BeforeSkybox;
  if (normalized == "afterskybox") return PostProcessingOrder::AfterSkybox;
  if (normalized == "beforeopaque") return PostProcessingOrder::BeforeOpaque;
  if (normalized == "afteropaque") return PostProcessingOrder::AfterOpaque;
  if (normalized == "beforealpha") return PostProcessingOrder::BeforeAlpha;
  if (normalized == "afteralpha") return PostProcessingOrder::AfterAlpha;
  return PostProcessingOrder::AfterMainEffect;
}

void Runtime::AddOrUpdateBlitEffect(std::vector<ActiveBlitEffect>& effects, ActiveBlitEffect effect) {
  // Identical events are distinct authored passes in desktop Vivify. Keeping
  // only one changes compositing strength and breaks maps that intentionally
  // stack the same material/pass more than once.
  // Desktop inserts a new equal-priority pass before older ones, then renders
  // the list in reverse. lower_bound preserves that exact chronological order.
  auto position = std::lower_bound(
      effects.begin(), effects.end(), effect,
      [](ActiveBlitEffect const& active, ActiveBlitEffect const& incoming) {
        return active.data.priority < incoming.data.priority;
      });
  effects.insert(position, std::move(effect));
}

void Runtime::HandleBlit(CustomJSONData::CustomEventData* customEventData, rapidjson::Value const& json) {
  auto asset = ReadStringView(json, "asset");
  std::string normalizedAsset = asset.has_value() ? NormalizeAssetKey(*asset) : std::string();
  if (GetDisableAllBlits()) {
    (void)0;
    return;
  }
  if (asset.has_value() && GetDisableBeat0FilmgrainBlit() && std::fabs(customEventData->time) < 0.01f &&
      normalizedAsset.find("filmgrain") != std::string::npos) {
    (void)0;
    return;
  }

  float const durationBeats = ReadFloat(json, "duration").value_or(0.0f);
  float const duration = DurationBeatsToSeconds(durationBeats);
  UnityEngine::Material* material = nullptr;
  if (asset.has_value()) {
    material = GetAssetAs<UnityEngine::Material>(*asset);
    if (material == nullptr) {
      (void)0;
      return;
    }
    RepairMaterialShader(material, *asset);
    (void)0;
    auto properties = ParseMaterialProperties(json);
    if (!properties.empty()) {
      SaveOriginalMaterialProperties(material, properties);
      Functions easing = ParseEasing(ReadStringView(json, "easing").value_or("easeLinear"));
      float const startTime = customEventData->time;
      RetireCompletedMaterialPropertyAnimations(material, properties, startTime);
      float const currentSongTime = CurrentSongTime();
      bool const completed = duration <= 0.0f || startTime + duration <= currentSongTime;
      float const initialProgress = completed ? 1.0f : 0.0f;
      int const eventFrame = static_cast<int>(UnityEngine::Time::get_frameCount());
      std::uint64_t const eventSequence = ++_materialPropertySequence;
      for (auto const& property : properties) {
        if (completed || !IsAnimated(property)) {
          _materialPropertyFrameOverrides.push_back(
              MaterialPropertyFrameOverride{material, property.id, eventFrame, eventSequence});
        }
        ApplyMaterialProperty(material, property, initialProgress);
      }
      if (!completed) {
        QueueMaterialPropertyAnimation(material, properties, startTime, duration, easing, false, eventSequence);
      }
    }
  }
  int const priority = ReadInt(json, "priority").value_or(0);
  int const pass = ReadInt(json, "pass").value_or(-1);
  std::string sourceStr{ReadStringView(json, "source").value_or(kMainCameraId)};
  std::vector<std::string> targets = ReadStringListOrSingle(json, "destination");
  if (targets.empty()) targets.emplace_back(kMainCameraId);
  PostProcessingOrder order = ParsePostProcessingOrder(json);
  auto& effects = [&]() -> std::vector<ActiveBlitEffect>& {
    switch (order) {
      case PostProcessingOrder::BeforeMainEffect: return _preEffects;
      case PostProcessingOrder::AfterMainEffect: return _postEffects;
      default: return _midEffects[static_cast<int>(order)];
    }
  }();
  BlitMaterialData bd{material, priority, std::move(sourceStr), std::move(targets), pass,
                      std::nullopt, std::move(normalizedAsset), customEventData->time};
  bd.legacyPerEyeBlit =
      NeedsLegacyPerEyeBlitRecipe(material) ||
      (UsingPcConversion() && MaterialUsesDeclaredScreenTexture(material, _declaredTextures));
  (void)0;
  float const songTime = CurrentSongTime();
  if (durationBeats == 0.0f) {
    int const eventFrame = static_cast<int>(UnityEngine::Time::get_frameCount());
    bool const oldFrameCapture = material == nullptr && bd.source == kMainCameraId &&
        std::any_of(bd.targets.begin(), bd.targets.end(), [](std::string const& target) {
          return IsOldFrameDeclaredTexture(target);
        });
    // The Quest callback can arrive after the camera has already rendered this
    // Unity frame. Give material-free _Old* captures one extra render-frame so
    // the authored freeze can never remain the clear/default texture.
    bd.frame = eventFrame + (oldFrameCapture ? 1 : 0);
    AddOrUpdateBlitEffect(effects, ActiveBlitEffect{std::move(bd), 0.0f});
  } else if (durationBeats > 0.0f && songTime <= customEventData->time + duration) {
    AddOrUpdateBlitEffect(effects, ActiveBlitEffect{std::move(bd), customEventData->time + duration});
  }

}

void Runtime::UpdateBlitEffects() {
  bool const hasMid=HasMidRenderEffects();
  if (_preEffects.empty() && _postEffects.empty() && !hasMid) return;
  if(hasMid) SyncSingleViewBlitMaterials(); // cached mid command buffers retain material pointers
  if (GetDisableAllBlits()) {
    (void)0;
    _preEffects.clear();
    _postEffects.clear();
    for (auto& bucket : _midEffects) bucket.clear();
    return;
  }
  float const songTime = CurrentSongTime();
  int const frame = static_cast<int>(UnityEngine::Time::get_frameCount());
  bool const dropBeat0Filmgrain = GetDisableBeat0FilmgrainBlit();
  auto cleanup = [&](std::vector<ActiveBlitEffect>& effects) {
    effects.erase(std::remove_if(effects.begin(), effects.end(), [&](ActiveBlitEffect const& e) {
      if (dropBeat0Filmgrain && std::fabs(e.data.eventBeat) < 0.01f &&
          e.data.asset.find("filmgrain") != std::string::npos) {
        return true;
      }
      if (e.data.frame.has_value()) return e.data.frame.value() < frame;
      return e.expireTime > 0.0f && songTime >= e.expireTime;
    }), effects.end());
  };
  cleanup(_preEffects);
  cleanup(_postEffects);
  for (auto& bucket : _midEffects) cleanup(bucket);
}

void Runtime::HandleCreateScreenTexture(rapidjson::Value const& json) {
  auto id = ReadStringView(json, "id");
  if (!id.has_value()) return;
  std::string name(*id);
  // Desktop stores declarations with Dictionary.Add. A duplicate declaration
  // is rejected and leaves the first texture alive; silently replacing it can
  // invalidate Blits that still reference the original allocation.
  if (_declaredTextures.contains(name)) {
    (void)0;
    return;
  }
  DeclaredTextureData dt;
  dt.name = name;
  dt.propertyId = UnityEngine::Shader::PropertyToID(StringW(name));
  dt.xRatio = ReadFloat(json, "xRatio").value_or(1.0f);
  dt.yRatio = ReadFloat(json, "yRatio").value_or(1.0f);
  if (auto w = ReadInt(json, "width")) dt.width = *w;
  if (auto h = ReadInt(json, "height")) dt.height = *h;
  auto formatName = ReadStringView(json, "format");
  if (!formatName.has_value()) formatName = ReadStringView(json, "colorFormat");
  if (formatName.has_value()) {
    auto fmt = formatName;
    dt.format = [&]() -> std::optional<UnityEngine::RenderTextureFormat> {
      auto s = *fmt;
      if (s == "ARGB32") return UnityEngine::RenderTextureFormat::ARGB32;
      if (s == "Depth") return UnityEngine::RenderTextureFormat::Depth;
      if (s == "ARGBHalf") return UnityEngine::RenderTextureFormat::ARGBHalf;
      if (s == "Shadowmap") return UnityEngine::RenderTextureFormat::Shadowmap;
      if (s == "RGB565") return UnityEngine::RenderTextureFormat::RGB565;
      if (s == "ARGB4444") return UnityEngine::RenderTextureFormat::ARGB4444;
      if (s == "ARGB1555") return UnityEngine::RenderTextureFormat::ARGB1555;
      if (s == "Default") return UnityEngine::RenderTextureFormat::Default;
      if (s == "ARGB2101010") return UnityEngine::RenderTextureFormat::ARGB2101010;
      if (s == "ARGB64") return UnityEngine::RenderTextureFormat::ARGB64;
      if (s == "ARGBFloat") return UnityEngine::RenderTextureFormat::ARGBFloat;
      if (s == "RGFloat") return UnityEngine::RenderTextureFormat::RGFloat;
      if (s == "RGHalf") return UnityEngine::RenderTextureFormat::RGHalf;
      if (s == "RFloat") return UnityEngine::RenderTextureFormat::RFloat;
      if (s == "RHalf") return UnityEngine::RenderTextureFormat::RHalf;
      if (s == "R8") return UnityEngine::RenderTextureFormat::R8;
      if (s == "DefaultHDR") return UnityEngine::RenderTextureFormat::DefaultHDR;
      if (s == "ARGBInt") return UnityEngine::RenderTextureFormat::ARGBInt;
      if (s == "RGInt") return UnityEngine::RenderTextureFormat::RGInt;
      if (s == "RInt") return UnityEngine::RenderTextureFormat::RInt;
      if (s == "BGRA32") return UnityEngine::RenderTextureFormat::BGRA32;
      if (s == "RGB111110Float") return UnityEngine::RenderTextureFormat::RGB111110Float;
      if (s == "RG32") return UnityEngine::RenderTextureFormat::RG32;
      if (s == "RGBAUShort") return UnityEngine::RenderTextureFormat::RGBAUShort;
      if (s == "RG16") return UnityEngine::RenderTextureFormat::RG16;
      if (s == "BGRA10101010_XR") return UnityEngine::RenderTextureFormat::BGRA10101010_XR;
      if (s == "BGR101010_XR") return UnityEngine::RenderTextureFormat::BGR101010_XR;
      if (s == "R16") return UnityEngine::RenderTextureFormat::R16;
      return std::nullopt;
    }();
  }
  auto filterName = ReadStringView(json, "filter");
  if (!filterName.has_value()) filterName = ReadStringView(json, "filterMode");
  if (filterName.has_value()) {
    auto fm = filterName;
    dt.filterMode = [&]() -> std::optional<UnityEngine::FilterMode> {
      auto s = *fm;
      if (s == "Point") return UnityEngine::FilterMode::Point;
      if (s == "Bilinear") return UnityEngine::FilterMode::Bilinear;
      if (s == "Trilinear") return UnityEngine::FilterMode::Trilinear;
      return std::nullopt;
    }();
  }
  if (dt.xRatio <= 0.0f) dt.xRatio = 1.0f;
  if (dt.yRatio <= 0.0f) dt.yRatio = 1.0f;
  _declaredTextures[name] = std::move(dt);
  // Desktop Vivify creates declared textures from the actual render source
  // descriptor. Keeping the declaration alive until that descriptor exists
  // prevents a beat-0 2D allocation from poisoning Quest Multiview maps.
  EnsureDeclaredTextures();
}

void Runtime::ReleaseDeclaredTextureData(DeclaredTextureData& data) {

  if (data.propertyId != 0) {
    UnityEngine::Shader::SetGlobalTexture(data.propertyId, static_cast<UnityEngine::Texture*>(nullptr));
  }
  if (IsAlive(data.texture)) {
    UnityEngine::Object::Destroy(data.texture);
  }
  data.texture = nullptr;
}

bool Runtime::DestroyDeclaredTextureById(std::string const& id) {
  auto it = _declaredTextures.find(id);
  if (it == _declaredTextures.end()) return false;
  ReleaseDeclaredTextureData(it->second);
  _declaredTextures.erase(it);
  return true;
}

void Runtime::HandleCreateCamera(rapidjson::Value const& json) {
  auto id = ReadStringView(json, "id");
  if (!id.has_value()) return;
  std::string name(*id);
  // Match CameraDatas.Add on desktop: a duplicate is invalid until a
  // DestroyObject event removes the first concrete camera.
  if (_secondaryCameras.contains(name)) {
    (void)0;
    return;
  }
  if (GetDisableCreateCameraDepth()) {
    (void)0;
    return;
  }
  SecondaryCameraData cam;
  cam.name = name;
  if (auto tex = ReadStringView(json, "texture")) {
    cam.textureName = std::string(*tex);
    cam.texturePropertyId = UnityEngine::Shader::PropertyToID(StringW(*tex));
  }
  if (auto dtex = ReadStringView(json, "depthTexture")) {
    cam.depthTextureName = std::string(*dtex);
    cam.depthTexturePropertyId = UnityEngine::Shader::PropertyToID(StringW(*dtex));
  }

  // CameraPropertyManager on desktop is independent from the lifetime of a
  // concrete secondary camera. Recreating an id after DestroyObject inherits
  // prior SetCameraProperty state, then overlays CreateCamera properties.
  if (auto stored = _cameraProperties.find(name); stored != _cameraProperties.end()) {
    cam.properties = stored->second;
  }
  auto* propsVal = ReadValuePtr(json, "properties");
  if (propsVal != nullptr && propsVal->IsObject()) {
    ParseCameraPropertyData(*propsVal, cam.properties);
  }
  _cameraProperties[name] = cam.properties;
  auto mainCam = UnityEngine::Camera::get_main();
  auto* mainCamPtr = mainCam.unsafePtr();
  auto* go = UnityEngine::GameObject::New_ctor(StringW("VivifyCamera_" + name));
  if (IsAlive(mainCamPtr)) {
    go->get_transform()->SetParent(mainCam->get_transform(), false);
  }
  cam.camera = go->AddComponent<UnityEngine::Camera*>();
  if (IsAlive(mainCamPtr)) {
    cam.camera->CopyFrom(mainCamPtr);

    // CreateCamera on desktop copies BloomPrePass onto every secondary camera.
    // Camera::CopyFrom only copies Camera state, so the old Quest base silently
    // ignored the authored bloomPrePass property and rendered a different scene.
    auto* sourceBloom = mainCamPtr->get_gameObject()->GetComponent<GlobalNamespace::BloomPrePass*>();
    if (IsAlive(sourceBloom)) {
      // BloomPrePass builds command buffers in Awake. AddComponent on an active
      // object would run Awake before these serialized dependencies are copied,
      // producing the washed-out/white secondary-camera result seen in Flux.
      bool const wasActive = go->get_activeSelf();
      if (wasActive) go->SetActive(false);
      auto* secondaryBloom = go->AddComponent<GlobalNamespace::BloomPrePass*>();
      if (IsAlive(secondaryBloom)) {
        secondaryBloom->____bloomPrepassRenderer = sourceBloom->____bloomPrepassRenderer;
        secondaryBloom->____bloomPrePassEffectContainer = sourceBloom->____bloomPrePassEffectContainer;
        secondaryBloom->____bloomPrePassRenderData = sourceBloom->____bloomPrePassRenderData;
        secondaryBloom->____mode = sourceBloom->____mode;
      }
      if (wasActive) go->SetActive(true);
    }
  }
  cam.baseDepthTextureMode = cam.camera->get_depthTextureMode().value__;
  cam.baseClearFlags = cam.camera->get_clearFlags().value__;
  cam.baseBackgroundColor = cam.camera->get_backgroundColor();
  cam.camera->set_depth(IsAlive(mainCamPtr) ? mainCam->get_depth() - 1 : -2.0f);
  EnsureMultipassKeywordController(go);
  int w = 1024, h = 512;
  if (IsAlive(mainCamPtr)) {
    w = std::max(1, mainCam->get_pixelWidth());
    h = std::max(1, mainCam->get_pixelHeight());
  }
  bool const wantColor = cam.texturePropertyId.has_value();
  bool const wantDepth = cam.depthTexturePropertyId.has_value();
  if (!wantColor && !wantDepth) {
    cam.camera->set_enabled(false);
  } else {
    // Setting targetTexture or SetTargetBuffers disables stereo rendering on a
    // Quest camera. Keep this helper on the headset render path and capture
    // the per-eye source in SecondaryCameraController::OnRenderImage. The main
    // camera, which renders one depth step later, overwrites the helper output.
    cam.camera->set_targetTexture(nullptr);
    cam.camera->set_enabled(true);
    if (wantDepth) {
      // This is a Quest rendering requirement, not an authored override. Keep
      // it in the baseline so a later explicit null still leaves depth output
      // functional, exactly as desktop restores its controller baseline.
      cam.baseDepthTextureMode = cam.baseDepthTextureMode.value_or(0) |
                                 UnityEngine::DepthTextureMode::Depth.value__;
    }
    auto* controller = go->AddComponent<SecondaryCameraController*>();
    if (IsAlive(controller)) controller->cameraName = name;
  }
  (void)0;
  ApplySecondaryCameraProperties(cam);
  ApplyCameraGameObjectProperties(cam.camera, cam.properties);
  cam.enabledBeforePause = false;
  _secondaryCameras[name] = std::move(cam);
}

void Runtime::ReleaseSecondaryCameraData(SecondaryCameraData& data) {
  // Stop callbacks before releasing any captured output.
  if (IsAlive(data.camera)) {
    auto* go = data.camera->get_gameObject().unsafePtr();
    if (IsAlive(go)) {
      auto* culling = go->GetComponent<CullingCameraController*>();
      if (IsAlive(culling)) {
        // A stage transition can destroy a secondary camera between
        // OnPreCull and OnPostRender. Restore every moved renderer layer
        // before destroying it, otherwise real notes can remain hidden while
        // Beat Saber and its audio keep running.
        culling->CullingPostRender();
      }
    }
    data.camera->set_enabled(false);
    data.camera->set_targetTexture(nullptr);
    UnityEngine::Object::Destroy(data.camera->get_gameObject());
    data.camera = nullptr;
  }
  if (data.texturePropertyId.has_value()) {
    UnityEngine::Shader::SetGlobalTexture(data.texturePropertyId.value(), static_cast<UnityEngine::Texture*>(nullptr));
  }
  if (data.depthTexturePropertyId.has_value()) {
    UnityEngine::Shader::SetGlobalTexture(data.depthTexturePropertyId.value(), static_cast<UnityEngine::Texture*>(nullptr));
  }
  for (auto*& rt : data.colorRTs) {
    if (IsAlive(rt)) UnityEngine::Object::Destroy(rt);
    rt = nullptr;
  }
  for (auto*& rt : data.depthRTs) {
    if (IsAlive(rt)) UnityEngine::Object::Destroy(rt);
    rt = nullptr;
  }
  // depthRT is retained only as a compatibility field for reset paths created
  // by older code; the targetless capture path does not allocate one.
  if (IsAlive(data.depthRT)) {
    UnityEngine::Object::Destroy(data.depthRT);
  }
  data.colorRT = nullptr;
  data.depthRT = nullptr;
}

UnityEngine::RenderTexture* Runtime::SecondaryCameraColorRT(SecondaryCameraData const& cam) {
  return IsAlive(cam.colorRT) ? cam.colorRT : nullptr;
}

void Runtime::CaptureSecondaryCameraFrame(std::string const& cameraName, UnityEngine::Camera* camera,
                                          UnityEngine::RenderTexture* src) {
  if (_isResetting || IsRenderSuspended() || _currentBeatmapData == nullptr || !IsAlive(camera) || !IsAlive(src)) return;
  auto found = _secondaryCameras.find(cameraName);
  if (found == _secondaryCameras.end()) return;
  auto& cam = found->second;
  if (cam.camera != camera) return;

  auto sourceColorDescriptor = src->get_descriptor();
  bool const sourceColorIsArray = IsTextureArray(sourceColorDescriptor);
  // The consumer contract is determined by the XR render mode, not by the
  // transient texture Unity happens to pass to a targetless helper camera.
  // On Quest Multiview a secondary OnRenderImage callback can expose a mono
  // source even though authored Vivify shaders sample the published texture as
  // sampler2DArray. Always publish a two-slice array in array-stereo modes;
  // CopyCapturedTexture duplicates a mono source into both slices when needed.
  bool const stereoArrayCapture = UsesTextureArrayStereo();
  int const physicalEye = camera->get_stereoActiveEye().value__;
  // Shared slot 2 owns a complete stereo capture. Slots 0/1 remain true
  // MultiPass-only eye callbacks. A mono source in Multiview is copied into the
  // physical eye slice indicated by stereoActiveEye when Unity exposes it.
  int eye = stereoArrayCapture ? 2 : physicalEye;
  if (eye < 0 || eye > 2) eye = 2;
  cam.activeEye = eye;
  bool colorCaptured = false;
  // The global depth binding belongs to this image callback at entry, not to
  // whatever target a later color copy or fullscreen effect leaves active.
  SafePtr<UnityEngine::Texture> callbackDepth;
  if (cam.depthTexturePropertyId.has_value()) {
    callbackDepth = UnityEngine::Shader::GetGlobalTexture(u"_CameraDepthTexture").unsafePtr();
    auto const z=UnityEngine::Shader::GetGlobalVector(u"_ZBufferParams");
    cam.rawDepthPolarity = z.x < 0.0f ? int(DepthContract::Polarity::Forward) :
                           z.x > 0.0f ? int(DepthContract::Polarity::Reversed) : int(DepthContract::Polarity::Unknown);
  }

  if (cam.texturePropertyId.has_value()) {
    auto srcDesc = sourceColorDescriptor;
    srcDesc.set_msaaSamples(1);
    srcDesc.set_depthBufferBits(0);
    srcDesc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
    ConfigureStereoRenderTextureDescriptor(srcDesc, stereoArrayCapture);
    auto*& output = cam.colorRTs[eye];
    bool recreate = !IsAlive(output);
    if (!recreate) {
      auto outputDesc = output->get_descriptor();
      recreate = outputDesc.get_width() != srcDesc.get_width() ||
                 outputDesc.get_height() != srcDesc.get_height() ||
                 outputDesc.get_graphicsFormat().value__ != srcDesc.get_graphicsFormat().value__ ||
                 outputDesc.get_dimension().value__ != srcDesc.get_dimension().value__ ||
                 outputDesc.get_volumeDepth() != srcDesc.get_volumeDepth();
    }
    if (recreate) {
      if (IsAlive(output)) UnityEngine::Object::Destroy(output);
      output = UnityEngine::RenderTexture::New_ctor(srcDesc);
      if (!IsAlive(output) || !output->Create()) {
        (void)0;
        if (IsAlive(output)) UnityEngine::Object::Destroy(output);
        output = nullptr;
      } else {
        ClearRenderTexture(output);
      }
    }
    if (IsAlive(output)) {
      if (CopyCapturedTexture(src, output, physicalEye)) {
        cam.colorRT = output;
        colorCaptured = true;
        UnityEngine::Shader::SetGlobalTexture(cam.texturePropertyId.value(),
                                              static_cast<UnityEngine::Texture*>(output));
      }
    }
  }

  if (cam.depthTexturePropertyId.has_value()) {
    static int const cameraDepthTextureId = UnityEngine::Shader::PropertyToID(u"_CameraDepthTexture");
    auto* depthPtr = callbackDepth.ptr();
    auto* sourceDepthRT = IsAlive(depthPtr)
                              ? il2cpp_utils::try_cast<UnityEngine::RenderTexture>(depthPtr).value_or(nullptr)
                              : nullptr;
    if (IsAlive(sourceDepthRT)) {
      auto sourceDepthDesc = sourceDepthRT->get_descriptor();
      auto depthDesc = sourceDepthDesc;
      // Depth must use the same published stereo layout as color. Flux and
      // similar maps sample color/depth as a matched pair; publishing mono depth
      // beside a stereo color target returns zero/undefined data for one eye.
      bool const stereoDepthCapture = UsesTextureArrayStereo();
      ConfigureStereoRenderTextureDescriptor(depthDesc, stereoDepthCapture);
      bool const exportFloat = !cam.depthFloatExportFailed && LegacyMaps::Key(_selectedLevelPath) == "bs:43999" &&
          sourceDepthDesc.get_dimension() == depthDesc.get_dimension() &&
          sourceDepthDesc.get_volumeDepth() == depthDesc.get_volumeDepth() &&
          UnityEngine::SystemInfo::SupportsRenderTextureFormat(UnityEngine::RenderTextureFormat::RFloat) && DepthCopy::Prepare();
      if (exportFloat) {
        depthDesc.set_colorFormat(UnityEngine::RenderTextureFormat::RFloat);
        depthDesc.set_depthBufferBits(0);
        depthDesc.set_msaaSamples(1);
        depthDesc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
      }
      int const depthEye = stereoDepthCapture ? 2 : eye;
      auto*& outputDepth = cam.depthRTs[depthEye];
      bool recreate = !IsAlive(outputDepth);
      if (!recreate) {
        auto outputDesc = outputDepth->get_descriptor();
        recreate = outputDesc.get_width() != depthDesc.get_width() ||
                   outputDesc.get_height() != depthDesc.get_height() ||
                   outputDesc.get_msaaSamples() != depthDesc.get_msaaSamples() ||
                   outputDesc.get_graphicsFormat().value__ != depthDesc.get_graphicsFormat().value__ ||
                   outputDesc.get_depthStencilFormat().value__ != depthDesc.get_depthStencilFormat().value__ ||
                   outputDesc.get_dimension().value__ != depthDesc.get_dimension().value__ ||
                   outputDesc.get_volumeDepth() != depthDesc.get_volumeDepth();
      }
      if (recreate) {
        if (IsAlive(outputDepth)) UnityEngine::Object::Destroy(outputDepth);
        outputDepth = UnityEngine::RenderTexture::New_ctor(depthDesc);
        if (!IsAlive(outputDepth) || !outputDepth->Create()) {
          (void)0;
          if (IsAlive(outputDepth)) UnityEngine::Object::Destroy(outputDepth);
          outputDepth = nullptr;
        }
      }
      if (IsAlive(outputDepth)) {
        // Unity reuses its global _CameraDepthTexture for the next camera.
        // Keep an owned copy so the main camera cannot overwrite NotesCam's
        // depth before the authored compositor samples it.
        bool copied = false;
        if (exportFloat) {
          // DepthBlit uses a global sampler and Graphics.Blit can replace the
          // active target. Rebind the callback's source explicitly and keep
          // the enclosing camera intact for the subsequent main effect.
          CameraBindings depthBindings;
          try {
            depthBindings.Capture(camera);
            UnityEngine::Shader::SetGlobalTexture(cameraDepthTextureId, depthPtr);
            copied = DepthCopy::Copy(outputDepth);
          } catch (...) { copied = false; }
          if (!depthBindings.Restore())
            (void)0;
          if (!copied) {
            // Fail closed to the existing capture path. Do not publish an
            // uninitialized float texture or retry allocation every frame.
            cam.depthFloatExportFailed = true;
            (void)0;
            UnityEngine::Object::Destroy(outputDepth);
            outputDepth = nullptr;
            auto fallbackDesc = sourceDepthDesc;
            ConfigureStereoRenderTextureDescriptor(fallbackDesc, stereoDepthCapture);
            outputDepth = UnityEngine::RenderTexture::New_ctor(fallbackDesc);
            if (IsAlive(outputDepth) && outputDepth->Create())
              copied = CopyCapturedTexture(sourceDepthRT, outputDepth, physicalEye);
            if (!copied) {
              if (IsAlive(outputDepth)) UnityEngine::Object::Destroy(outputDepth);
              outputDepth = nullptr;
            }
          }
        } else copied = CopyCapturedTexture(sourceDepthRT, outputDepth, physicalEye);
        if (copied) {
          cam.depthCapturedFrame = UnityEngine::Time::get_frameCount();
          UnityEngine::Shader::SetGlobalTexture(cam.depthTexturePropertyId.value(), outputDepth);
        }
      }
    }
  }

  // Match upstream SecondaryCameraController.OnRenderImage for every camera:
  // apply the requested main effect here, while this camera's render bindings
  // are current. Unset/null defaults to true; authored false always bypasses it.
  // Save raw depth before the effect can change global depth/bloom bindings.
  // Do not schedule another pass from the main camera or rerender the scene.
  if (colorCaptured && cam.properties.mainEffect.value_or(true)) {
    bool processed = false;
    bool attemptedCopy = false;
    bool effectFound=false, effectHasPost=false;
    auto* main = UnityEngine::Camera::get_main().unsafePtr();
    auto* controller = IsManagedAlive(main) ? main->GetComponent<GlobalNamespace::MainEffectController*>() : nullptr;
    if (IsManagedAlive(controller) && controller->_mainEffectContainer.ptr() != nullptr &&
        IsManagedAlive(controller->_mainEffectContainer)) {
      auto effect = controller->_mainEffectContainer->get_mainEffect();
      effectFound=effect.ptr()!=nullptr&&IsManagedAlive(effect);
      effectHasPost=effectFound&&effect->get_hasPostProcessEffect();
      if (effectHasPost && !FluxBloomCompatibilityActive()) {
        CameraBindings bindings;
        UnityEngine::RenderTexture* temp = nullptr;
        bool pre = false;
        try {
          bindings.Capture(camera);
          auto desc = sourceColorDescriptor;
          desc.set_msaaSamples(1);
          desc.set_depthBufferBits(0);
          desc.set_memoryless(UnityEngine::RenderTextureMemoryless::None);
          temp = UnityEngine::RenderTexture::GetTemporary(desc).unsafePtr();
          if (IsManagedAlive(temp)) {
            pre = true; controller->OnPreRender();
            effect->Render(src, temp, controller->____fadeValue);
            controller->OnPostRender(); pre = false;
            attemptedCopy = true;
            processed = CopyCapturedTexture(temp, cam.colorRTs[eye], physicalEye);
          }
        } catch (...) {
          if (pre) { try { controller->OnPostRender(); } catch (...) {} }
        }
        bindings.Restore();
        if (IsManagedAlive(temp)) UnityEngine::RenderTexture::ReleaseTemporary(temp);
      }
    }
    // A stereo copy may fail after writing one slice. Restore the original
    // capture if an effect copy was attempted but could not be completed.
    if (attemptedCopy && !processed) {
      try {
        colorCaptured = CopyCapturedTexture(src, cam.colorRTs[eye], physicalEye);
      } catch (...) { colorCaptured = false; }
    }

  }


}

void Runtime::BindSecondaryCameraTextures() {
  if (_secondaryCameras.empty()) return;
  auto mainCamera = UnityEngine::Camera::get_main();
  auto* mainCameraPtr = mainCamera.unsafePtr();
  int eye = UsesTextureArrayStereo()
                ? 2
                : (IsAlive(mainCameraPtr) ? mainCameraPtr->get_stereoActiveEye().value__ : 2);
  if (eye < 0 || eye > 2) eye = 2;

  auto chooseEyeTexture = [eye](auto const& textures) -> UnityEngine::RenderTexture* {
    std::array<int, 3> order = eye == 2 ? std::array<int, 3>{2, 0, 1}
                                        : (eye == 0 ? std::array<int, 3>{0, 2, 1}
                                                    : std::array<int, 3>{1, 2, 0});
    for (int slot : order) {
      if (IsManagedAlive(textures[slot])) return textures[slot];
    }
    return nullptr;
  };
  for (auto& [n, cam] : _secondaryCameras) {
    if (!IsAlive(cam.camera)) continue;
    auto* color = chooseEyeTexture(cam.colorRTs);
    cam.colorRT = color;
    cam.activeEye = eye;
    if (cam.texturePropertyId.has_value()) {
      UnityEngine::Shader::SetGlobalTexture(cam.texturePropertyId.value(),
                                            static_cast<UnityEngine::Texture*>(color));
    }
    if (cam.depthTexturePropertyId.has_value()) {
      auto* depth = chooseEyeTexture(cam.depthRTs);
      UnityEngine::Shader::SetGlobalTexture(cam.depthTexturePropertyId.value(), depth);
    }
  }
}

void Runtime::RestoreSecondaryCullingLayers() {
  for (auto& [name, cam] : _secondaryCameras) {
    if (!IsAlive(cam.camera)) continue;
    auto* go = cam.camera->get_gameObject().unsafePtr();
    if (!IsAlive(go)) continue;
    auto* culling = go->GetComponent<CullingCameraController*>();
    if (IsAlive(culling)) {
      culling->CullingPostRender();
    }
  }
}

bool Runtime::DestroySecondaryCameraById(std::string const& id) {
  auto it = _secondaryCameras.find(id);
  if (it == _secondaryCameras.end()) return false;
  ReleaseSecondaryCameraData(it->second);
  _secondaryCameras.erase(it);
  // CameraPropertyManager keeps per-id state after the concrete controller is
  // removed, so a later CreateCamera with the same id receives it again.
  return true;
}

std::optional<UnityEngine::DepthTextureMode> Runtime::ParseDepthTextureModeName(std::string_view s) {
  if (s == "None") return UnityEngine::DepthTextureMode::None;
  if (s == "Depth") return UnityEngine::DepthTextureMode::Depth;
  if (s == "DepthNormals") return UnityEngine::DepthTextureMode::DepthNormals;
  if (s == "MotionVectors") return UnityEngine::DepthTextureMode::MotionVectors;
  return std::nullopt;
}

std::optional<UnityEngine::DepthTextureMode> Runtime::ParseDepthTextureModeValue(rapidjson::Value const& value) {
  if (value.IsString()) {
    return ParseDepthTextureModeName(std::string_view(value.GetString(), value.GetStringLength()));
  }
  if (!value.IsArray()) {
    return std::nullopt;
  }
  int flags = 0;
  for (auto const& item : value.GetArray()) {
    if (!item.IsString()) return std::nullopt;
    auto mode = ParseDepthTextureModeName(std::string_view(item.GetString(), item.GetStringLength()));
    if (!mode.has_value()) return std::nullopt;
    flags |= mode->value__;
  }
  // Desktop Aggregate starts at DepthTextureMode.None, so an authored empty
  // array is a valid explicit None rather than an invalid/missing property.
  return UnityEngine::DepthTextureMode(flags);
}

namespace {
rapidjson::Value const* ReadCameraPropertyValue(rapidjson::Value const& object, std::string_view key) {
  if (auto* value = ReadValuePtr(object, key); value != nullptr) return value;
  // Vivify itself uses unprefixed fields, but older generated beatmaps/tools can
  // still surface the v2-style underscore form. Supporting both is harmless
  // and prevents a valid clear/background event from silently becoming black.
  std::string legacyKey = "_" + std::string(key);
  return ReadValuePtr(object, legacyKey);
}

std::optional<UnityEngine::Color> ReadCameraBackgroundColor(rapidjson::Value const& value) {
  if (auto color = ReadColorArray(value); color.has_value()) return color;
  // Current bsmap schema exposes backgroundColor as ColorArray[]. Accept the
  // common one-color nested representation as well as Vivify's documented
  // flat [r,g,b,(a)] representation. Do not guess between multiple colors.
  if (value.IsArray() && value.Size() == 1 && value[0].IsArray()) {
    return ReadColorArray(value[0]);
  }
  return std::nullopt;
}
}

void Runtime::ParseCameraPropertyData(rapidjson::Value const& json, CameraPropertyData& out) {
  if (auto* dtm = ReadCameraPropertyValue(json, "depthTextureMode")) {
    if (dtm->IsNull()) {
      out.depthTextureMode.reset();
    } else if (auto parsed = ParseDepthTextureModeValue(*dtm); parsed.has_value()) {
      out.depthTextureMode = *parsed;
    } else {
      (void)0;
    }
    if (GetDisableCreateCameraDepth()) out.depthTextureMode.reset();
  }
  if (auto* cf = ReadCameraPropertyValue(json, "clearFlags")) {
    if (cf->IsNull()) {
      out.clearFlags.reset();
    } else if (cf->IsString()) {
      std::string_view s(cf->GetString(), cf->GetStringLength());
      if (s == "Skybox") out.clearFlags = UnityEngine::CameraClearFlags::Skybox;
      else if (s == "Color" || s == "SolidColor") out.clearFlags = UnityEngine::CameraClearFlags::Color;
      else if (s == "Depth") out.clearFlags = UnityEngine::CameraClearFlags::Depth;
      else if (s == "Nothing") out.clearFlags = UnityEngine::CameraClearFlags::Nothing;
      else (void)0;
    } else {
      (void)0;
    }
  }
  if (auto* bgVal = ReadCameraPropertyValue(json, "backgroundColor")) {
    if (bgVal->IsNull()) {
      out.backgroundColor.reset();
    } else if (auto color = ReadCameraBackgroundColor(*bgVal); color.has_value()) {
      out.backgroundColor = *color;
    } else {
      (void)0;
    }
  }
  if (auto* cullingVal = ReadCameraPropertyValue(json, "culling")) {
    if (cullingVal->IsNull()) {
      out.culling.reset();
    } else if (cullingVal->IsObject()) {
      CullingMaskData culling;
      bool const v2 = _currentBeatmapData != nullptr && _currentBeatmapData->v2orEarlier;
      culling.tracks = ReadTracks(*cullingVal, v2);
      culling.whitelist = ReadBool(*cullingVal, "whitelist").value_or(false);
      out.culling = std::move(culling);
    } else {
      (void)0;
    }
  }
  if (auto* bp = ReadCameraPropertyValue(json, "bloomPrePass")) {
    if (bp->IsNull()) out.bloomPrePass.reset();
    else if (bp->IsBool()) out.bloomPrePass = bp->GetBool();
    else (void)0;
  }
  if (auto* me = ReadCameraPropertyValue(json, "mainEffect")) {
    if (me->IsNull()) out.mainEffect.reset();
    else if (me->IsBool()) out.mainEffect = me->GetBool();
    else (void)0;
  }
}

void Runtime::ApplyCameraProperties(UnityEngine::Camera* camera, CameraPropertyData const& props) {
  if (!IsAlive(camera)) return;
  bool const isMainCamera = camera->get_gameObject().unsafePtr() == _lastMainCameraGO;
  if (props.depthTextureMode.has_value()) {
    int mode = props.depthTextureMode->value__;

    if (isMainCamera && _mainCamOriginalDepthMode.has_value()) {
      mode |= _mainCamOriginalDepthMode.value();
    }
    if (isMainCamera && GetSceneDepthTexture() && _sceneDepthNeeded.value_or(MapShadersNeedSceneDepth().value_or(true))) {
      mode |= UnityEngine::DepthTextureMode::Depth.value__;
    }
    camera->set_depthTextureMode(UnityEngine::DepthTextureMode(mode));
  } else if (isMainCamera && _mainCamOriginalDepthMode.has_value()) {
    int mode = _mainCamOriginalDepthMode.value();
    if (GetSceneDepthTexture() && _sceneDepthNeeded.value_or(MapShadersNeedSceneDepth().value_or(true))) {
      mode |= UnityEngine::DepthTextureMode::Depth.value__;
    }
    camera->set_depthTextureMode(UnityEngine::DepthTextureMode(mode));
  }
  if (props.clearFlags.has_value()) {
    camera->set_clearFlags(props.clearFlags.value());
  } else if (isMainCamera && _mainCamOriginalClearFlags.has_value()) {
    camera->set_clearFlags(UnityEngine::CameraClearFlags(_mainCamOriginalClearFlags.value()));
  }
  if (props.backgroundColor.has_value()) {
    camera->set_backgroundColor(props.backgroundColor.value());
  } else if (isMainCamera && _mainCamOriginalBackgroundColor.has_value()) {
    camera->set_backgroundColor(_mainCamOriginalBackgroundColor.value());
  }
}

void Runtime::ApplySecondaryCameraProperties(SecondaryCameraData& data) {
  if (!IsAlive(data.camera)) return;

  int depthMode = data.baseDepthTextureMode.value_or(data.camera->get_depthTextureMode().value__);
  if (data.properties.depthTextureMode.has_value()) {
    depthMode |= data.properties.depthTextureMode->value__;
  }
  data.camera->set_depthTextureMode(UnityEngine::DepthTextureMode(depthMode));

  if (data.properties.clearFlags.has_value()) {
    data.camera->set_clearFlags(*data.properties.clearFlags);
  } else if (data.baseClearFlags.has_value()) {
    data.camera->set_clearFlags(UnityEngine::CameraClearFlags(*data.baseClearFlags));
  }

  if (data.properties.backgroundColor.has_value()) {
    data.camera->set_backgroundColor(*data.properties.backgroundColor);
  } else if (data.baseBackgroundColor.has_value()) {
    data.camera->set_backgroundColor(*data.baseBackgroundColor);
  }
}

void Runtime::ApplyCameraGameObjectProperties(UnityEngine::Camera* camera, CameraPropertyData const& props) {
  if (!IsAlive(camera)) return;
  auto* cameraGO = camera->get_gameObject().unsafePtr();
  if (!IsAlive(cameraGO)) return;
  ApplyCullingProperty(cameraGO, props.culling);
  auto* bloomPrePass = cameraGO->GetComponent<GlobalNamespace::BloomPrePass*>();
  if (IsAlive(bloomPrePass)) {
    bloomPrePass->set_enabled(props.bloomPrePass.value_or(true));
  }
}

CullingCameraController* Runtime::EnsureCullingController(UnityEngine::GameObject* gameObject) {
  if (!IsAlive(gameObject)) return nullptr;
  auto* controller = gameObject->GetComponent<CullingCameraController*>();
  if (!IsAlive(controller)) {
    controller = gameObject->AddComponent<CullingCameraController*>();
  }
  return controller;
}

void Runtime::ApplyCullingProperty(UnityEngine::GameObject* cameraGO, std::optional<CullingMaskData> const& culling) {
  if (!IsAlive(cameraGO)) return;
  if (culling.has_value()) {
    auto* controller = EnsureCullingController(cameraGO);
    if (controller != nullptr) {
      controller->SetCullingData(culling->whitelist, culling->tracks);
      controller->set_enabled(true);
    }
  } else {
    auto* controller = cameraGO->GetComponent<CullingCameraController*>();
    if (IsAlive(controller)) {
      controller->ClearCullingData();
      controller->set_enabled(false);
    }
  }
}

void Runtime::HandleSetCameraProperty(rapidjson::Value const& json) {
  std::optional<std::string_view> id;
  if (auto* idValue = ReadCameraPropertyValue(json, "id"); idValue != nullptr && idValue->IsString()) {
    id = std::string_view(idValue->GetString(), idValue->GetStringLength());
  }
  std::string camId = id.has_value() ? std::string(*id) : std::string(kMainCameraId);
  auto* propsVal = ReadCameraPropertyValue(json, "properties");
  if (propsVal == nullptr || !propsVal->IsObject()) return;
  if (GetDisableCreateCameraDepth() && camId != kMainCameraId) {
    (void)0;
    return;
  }

  auto& stored = _cameraProperties[camId];
  ParseCameraPropertyData(*propsVal, stored);
  (void)0;
  if (camId == kMainCameraId) {
    _mainCameraPropsDirty = true;
    auto mainCam = UnityEngine::Camera::get_main();
    auto* mainCamPtr = mainCam.unsafePtr();
    if (IsAlive(mainCamPtr)) {
      CaptureMainCameraOriginals(mainCamPtr, mainCamPtr->get_gameObject().unsafePtr());
      ApplyCameraProperties(mainCamPtr, stored);
      ApplyCameraGameObjectProperties(mainCamPtr, stored);
    }
  } else {
    auto it = _secondaryCameras.find(camId);
    if (it != _secondaryCameras.end()) {
      // CameraPropertyManager owns one state object per id on desktop. Keep the
      // concrete Quest camera as a projection of that state rather than
      // independently reparsing and risking divergence.
      it->second.properties = stored;
      ApplySecondaryCameraProperties(it->second);
      ApplyCameraGameObjectProperties(it->second.camera, it->second.properties);
    }
  }
}

void Runtime::CaptureMainCameraOriginals(UnityEngine::Camera* mainCam, UnityEngine::GameObject* mainCamGO) {
  if (!IsAlive(mainCam) || mainCamGO != _lastMainCameraGO) return;
  if (!_mainCamOriginalDepthMode.has_value()) {
    _mainCamOriginalDepthMode = mainCam->get_depthTextureMode().value__;
  }
  if (!_mainCamOriginalClearFlags.has_value()) {
    _mainCamOriginalClearFlags = mainCam->get_clearFlags().value__;
  }
  if (!_mainCamOriginalBackgroundColor.has_value()) {
    _mainCamOriginalBackgroundColor = mainCam->get_backgroundColor();
  }
}

void Runtime::ClearResolvedGrabBinding(){
  for(auto const& name:NativeGrabFix::BindingNames({"_GrabTexture1"}))try {
    UnityEngine::Shader::SetGlobalTexture(StringW(name),static_cast<UnityEngine::Texture*>(nullptr));
  }catch(...){(void)0;}
}
void Runtime::RestoreResolvedGrabTarget(bool sceneAlive){
  _redProbeGrabScopes.clear();
  if(_resolvedGrabOriginal)ClearResolvedGrabBinding();
  if(sceneAlive&&_resolvedGrabOriginal){
    if(_resolvedGrabCamera&&IsManagedAlive(_resolvedGrabCamera.ptr())&&UnityEngine::Camera::get_main().unsafePtr()==_resolvedGrabCamera.ptr()){
      auto* camera=_resolvedGrabCamera.ptr();
      try{camera->set_allowMSAA(_resolvedGrabOriginal->msaa);}catch(...){}
      try{camera->set_forceIntoRenderTexture(_resolvedGrabOriginal->offscreen);}catch(...){}
    }
  }
  _resolvedGrabOriginal.reset();_resolvedGrabCamera=nullptr;
}
void Runtime::RefreshResolvedGrabTarget(UnityEngine::Camera* camera){
  if(IsRenderSuspended())return;
  bool const candidate=HasNativeResolvedGrabCandidate();
  bool const wanted=NativeGrabFix::Own(candidate,UsingPcConversion() || candidate,
      _currentBeatmapData!=nullptr,GetExperimentalSeparateEye(),GetReplayRenderMode(),_isResetting);
  if(!wanted){if(_resolvedGrabOriginal)RestoreResolvedGrabTarget(true);return;}
  if(!IsManagedAlive(camera))return;
  auto* go=camera->get_gameObject().unsafePtr();if(!IsManagedAlive(go)||go->get_name()=="MenuMainCamera")return;
  bool const visiblePause=IsVisiblePause();
  if(!_resolvedGrabOriginal||!_resolvedGrabCamera||_resolvedGrabCamera.ptr()!=camera){
    if(_resolvedGrabOriginal)RestoreResolvedGrabTarget(true);
    if(visiblePause)return;
    _resolvedGrabCamera=camera;
    _resolvedGrabOriginal=NativeGrabFix::Flags{camera->get_allowMSAA(),camera->get_forceIntoRenderTexture()};
    ClearResolvedGrabBinding();
    (void)0;
  }
  auto target=NativeGrabFix::Target(visiblePause,*_resolvedGrabOriginal);
  try{
    bool msaaChanged=camera->get_allowMSAA()!=target.msaa,offscreenChanged=camera->get_forceIntoRenderTexture()!=target.offscreen;
    if(msaaChanged||offscreenChanged)ClearResolvedGrabBinding();
    if(msaaChanged)camera->set_allowMSAA(target.msaa);
    if(offscreenChanged)camera->set_forceIntoRenderTexture(target.offscreen);
  }catch(...){RestoreResolvedGrabTarget(true);}
}


void Runtime::RestoreMainCameraOriginals() {
  RestoreResolvedGrabTarget(true);
  // Do not dereference _lastMainCameraGO directly.  Unity can destroy the old
  // gameplay camera before the first custom event for the next gameplay scene
  // reaches PrepareBeatmap.  The IL2CPP wrapper can still pass Object's
  // implicit-bool check after its native GameObject has gone away; calling
  // GetComponent on that stale wrapper caused the Quest SIGSEGV recorded in
  // GameObject::QueryComponentByType.  Resolve Camera.main first and only
  // restore when its live GameObject is exactly the object we captured.
  auto mainCamera = UnityEngine::Camera::get_main();
  auto* mainCam = mainCamera.unsafePtr();
  auto* liveMainCameraGO =
      IsAlive(mainCam) ? mainCam->get_gameObject().unsafePtr() : nullptr;
  if (IsAlive(liveMainCameraGO) && liveMainCameraGO == _lastMainCameraGO) {
    if (_mainCamOriginalDepthMode.has_value()) {
      mainCam->set_depthTextureMode(UnityEngine::DepthTextureMode(_mainCamOriginalDepthMode.value()));
    }
    if (_mainCamOriginalClearFlags.has_value()) {
      mainCam->set_clearFlags(UnityEngine::CameraClearFlags(_mainCamOriginalClearFlags.value()));
    }
    if (_mainCamOriginalBackgroundColor.has_value()) {
      mainCam->set_backgroundColor(_mainCamOriginalBackgroundColor.value());
    }
    RestoreFarCulling(mainCam);
    ApplyCullingProperty(liveMainCameraGO, std::nullopt);
    auto* bloomPrePass = liveMainCameraGO->GetComponent<GlobalNamespace::BloomPrePass*>();
    if (IsAlive(bloomPrePass)) {
      bloomPrePass->set_enabled(true);
    }
  }
  // Force the next gameplay camera refresh to capture a fresh native object
  // and fresh originals, even when ResetRuntime was a same-scene rewind.
  RestoreFieldOfView();
  _lastMainCameraGO = nullptr;
  _mainCameraWasUnavailable = false;
  _mainCamOriginalDepthMode.reset();
  _mainCamOriginalClearFlags.reset();
  _mainCamOriginalBackgroundColor.reset();
  _r99DepthNormalsSuppressed=false;
}

namespace {
UnityEngine::Matrix4x4 ScaledXY(UnityEngine::Matrix4x4 m, float sx, float sy) {
  m.m00 *= sx; m.m01 *= sx; m.m02 *= sx; m.m03 *= sx;
  m.m10 *= sy; m.m11 *= sy; m.m12 *= sy; m.m13 *= sy;
  return m;
}
}  // namespace

void Runtime::ApplyFieldOfView(UnityEngine::Camera* mainCam) {
  int const percent = GetFieldOfViewPercent();
  bool const wanted = UsingPcConversion() && percent > 100 && _currentBeatmapData != nullptr && !_isResetting && IsAlive(mainCam);
  if (!wanted) {
    if (_fovCamera != nullptr) RestoreFieldOfView();
    return;
  }
  if (_fovCamera != mainCam || _fovAppliedPercent != percent) {
    if (_fovCamera != nullptr) RestoreFieldOfView();
    _fovCamera = mainCam;
    _fovAppliedPercent = percent;
    (void)0;
  }
  WidenFieldOfView(mainCam);
}

// The headset's runtime puts its own projection back between the frame's
// update and the camera drawing (every 0.15.16-0.15.55 log: "the headset
// replaced the widened projection"), so Field Of View % did nothing. It is now
// widened again just before the main camera culls (CameraApplier::OnPreCull,
// 0.16.0), and checked just before it draws.
void Runtime::FieldOfViewPreCull(UnityEngine::Camera* camera) {
  if (_fovCamera == nullptr || camera != _fovCamera || !IsAlive(camera)) return;
  WidenFieldOfView(camera);
}

void Runtime::WidenFieldOfView(UnityEngine::Camera* mainCam) {
  int const percent = _fovAppliedPercent;
  if (percent <= 100) return;
  // From the headset's own projection each time: the runtime hands the
  // camera a new one each frame (0.15.16; 0.15.13 set it once).
  mainCam->ResetStereoProjectionMatrices();
  float const scale = 100.0f / static_cast<float>(percent);
  UnityEngine::Matrix4x4 widened[2];
  for (int eye = 0; eye < 2; eye++) {
    auto const which = UnityEngine::Camera_StereoscopicEye(eye);
    widened[eye] = ScaledXY(mainCam->GetStereoProjectionMatrix(which), scale, scale);
    mainCam->SetStereoProjectionMatrix(which, widened[eye]);
  }
  _fovLeftProjection = widened[0];
  mainCam->set_cullingMatrix(
      UnityEngine::Matrix4x4::op_Multiply(BothEyesCulling(widened[0], widened[1]), mainCam->get_worldToCameraMatrix()));
}

void Runtime::RestoreFieldOfView() {
  auto* live = UnityEngine::Camera::get_main().unsafePtr();
  if (live == _fovCamera && IsAlive(live)) {
    live->ResetStereoProjectionMatrices();
    live->ResetCullingMatrix();
  }
  _fovCamera = nullptr;
  _fovAppliedPercent = 0;
}

void Runtime::RestoreFarCulling(UnityEngine::Camera* mainCam) {
  if (_appliedFarCulling > 0 && IsAlive(mainCam) && _mainCamOriginalCullDistances.has_value()) {
    auto const& original = _mainCamOriginalCullDistances.value();
    auto distances = ArrayW<float>(static_cast<il2cpp_array_size_t>(original.size()));
    for (size_t i = 0; i < original.size(); i++) distances[i] = original[i];
    mainCam->set_layerCullDistances(distances);
    mainCam->set_layerCullSpherical(_mainCamOriginalCullSpherical);
  }
  _appliedFarCulling = 0;
  _mainCamOriginalCullDistances.reset();
}

// Far Culling Distance: the camera skips any renderer farther than the chosen
// distance, on every layer (a layer the game already culls nearer keeps its
// own distance). Measured as a sphere around the camera, so turning the head
// does not pop things in and out.
void Runtime::ApplyFarCulling(UnityEngine::Camera* mainCam) {
  int const wanted = (_currentBeatmapData != nullptr && !_isResetting) ? GetFarCullingDistance() : 0;
  if (wanted == _appliedFarCulling || !IsAlive(mainCam)) return;
  if (wanted == 0) {
    RestoreFarCulling(mainCam);
    return;
  }
  if (!_mainCamOriginalCullDistances.has_value()) {
    std::vector<float> original(32, 0.0f);
    auto current = mainCam->get_layerCullDistances();
    if (current) {
      for (int i = 0; i < current.size() && i < 32; i++) original[i] = current[i];
    }
    _mainCamOriginalCullDistances = original;
    _mainCamOriginalCullSpherical = mainCam->get_layerCullSpherical();
  }
  auto const& original = _mainCamOriginalCullDistances.value();
  auto distances = ArrayW<float>(static_cast<il2cpp_array_size_t>(32));
  for (int i = 0; i < 32; i++) {
    float const own = original[i];
    distances[i] = (own > 0.0f && own < static_cast<float>(wanted)) ? own : static_cast<float>(wanted);
  }
  mainCam->set_layerCullDistances(distances);
  mainCam->set_layerCullSpherical(true);
  _appliedFarCulling = wanted;
  (void)0;
}


void Runtime::RefreshCameraComponents(bool allowCameraApplier) {

  auto mainCam = UnityEngine::Camera::get_main();
  auto* mainCamPtr = mainCam.unsafePtr();
  auto* mainCamGO = IsAlive(mainCamPtr) ? mainCam->get_gameObject().unsafePtr() : nullptr;
  // Never attach gameplay render components to the menu camera. Runtime::Update
  // performs the pointer-free transition reset; this guard closes the render
  // callback race if Camera.main changes in the middle of a frame.
  if (_currentBeatmapData != nullptr && IsAlive(mainCamGO) && mainCamGO != _lastMainCameraGO &&
      mainCamGO->get_name() == "MenuMainCamera") {
    return;
  }
  bool const hasLiveMainCamera = IsAlive(mainCamPtr) && IsAlive(mainCamGO);
  bool const cameraReappeared =
      hasLiveMainCamera && _mainCameraWasUnavailable &&
      mainCamGO == _lastMainCameraGO;
  // Camera.main returns null while an otherwise-live gameplay camera is
  // disabled. Desktop Vivify's CameraPropertyController treats that as
  // OnDisable/OnEnable on the same controller, not as destruction/recreation.
  // Preserve the original clear/background state through the gap so a fade or
  // camera toggle cannot accidentally become the new "original" state.
  bool const cameraChanged =
      hasLiveMainCamera && mainCamGO != _lastMainCameraGO;
  if (!hasLiveMainCamera) {
    if (_currentBeatmapData != nullptr && _lastMainCameraGO != nullptr) {
      _mainCameraWasUnavailable = true;
    }
  } else {
    _mainCameraWasUnavailable = false;
  }
  if (cameraChanged) {
    _r99DepthNormalsSuppressed=false;
    _lastMainCameraGO = mainCamGO;
    _appliedFarCulling = 0;
    _mainCamOriginalCullDistances.reset();
    _mainCamOriginalDepthMode.reset();
    _mainCamOriginalClearFlags.reset();
    _mainCamOriginalBackgroundColor.reset();

  }


  if (IsAlive(mainCamPtr)) { ApplyFieldOfView(mainCamPtr); ApplyFarCulling(mainCamPtr); }
  RefreshMultipassRendering(mainCamGO);
  static std::string const kMainCameraKey(kMainCameraId);
  bool appliedMainProperties = false;
  if (IsAlive(mainCamPtr)) {
    if (auto props = _cameraProperties.find(kMainCameraKey); props != _cameraProperties.end()) {
      // Desktop CameraPropertyManager applies scalar properties when the
      // authored state changes or when a camera controller is attached. Do the
      // same on Quest. Reasserting clearFlags/backgroundColor every Update can
      // overwrite a map-driven camera fade (Luminescent's blackout symptom).
      if (cameraChanged || cameraReappeared || _mainCameraPropsDirty) {
        CaptureMainCameraOriginals(mainCamPtr, mainCamGO);
        ApplyCameraProperties(mainCamPtr, props->second);
        ApplyCameraGameObjectProperties(mainCamPtr, props->second);
      }
      appliedMainProperties = true;
    }
  }
  if (_currentBeatmapData != nullptr && IsAlive(mainCamPtr) && _sceneDepthDirty) {
    CaptureMainCameraOriginals(mainCamPtr, mainCamGO);
    auto props = _cameraProperties.find(kMainCameraKey);
    CameraPropertyData empty{};
    ApplyCameraProperties(mainCamPtr, props == _cameraProperties.end() ? empty : props->second);
    _sceneDepthDirty = false;
  }
  if (appliedMainProperties || !_cameraProperties.contains(kMainCameraKey)) {
    _mainCameraPropsDirty = false;
  }
  // Apply the authored camera depth flags plus the shader-proven depth bit.
  // Re-evaluate only on a camera/requirement change; unknown scans stay safe.
  if (_currentBeatmapData != nullptr && !_isResetting && !IsRenderSuspended() && IsAlive(mainCamPtr)) {
    bool const needed=GetSceneDepthTexture() && MapShadersNeedSceneDepth().value_or(true);
    if(cameraChanged || cameraReappeared || !_sceneDepthNeeded || *_sceneDepthNeeded!=needed) {
      _sceneDepthNeeded=needed;
      if(!_mainCamOriginalDepthMode)_mainCamOriginalDepthMode=mainCamPtr->get_depthTextureMode().value__;
      int mode=*_mainCamOriginalDepthMode;
      auto props=_cameraProperties.find(kMainCameraKey);
      if(props!=_cameraProperties.end() && props->second.depthTextureMode)mode|=props->second.depthTextureMode->value__;
      if(needed)mode|=UnityEngine::DepthTextureMode::Depth.value__;
      if(mainCamPtr->get_depthTextureMode().value__!=mode)mainCamPtr->set_depthTextureMode(UnityEngine::DepthTextureMode(mode));
    }
  }
  // R98 multiview library outline consumes depth, not the replacement-camera
  // normals. The library prefab and arrow prefabs do not sample depth normals.
  // Skip only this redundant pass, never the main depth buffer or black hole.
  if(IsAlive(mainCamPtr)) {
    bool const suppress=FluxR99LibraryActive() && UsesTextureArrayStereo() && FluxR99Policy::SkipDepthNormals(_r99FluxMode);
    if(suppress) {
      int const mode=mainCamPtr->get_depthTextureMode().value__;
      int const normals=UnityEngine::DepthTextureMode::DepthNormals.value__;
      if(mode&normals) {
        mainCamPtr->set_depthTextureMode(UnityEngine::DepthTextureMode((mode&~normals)|UnityEngine::DepthTextureMode::Depth.value__));
        _r99DepthNormalsSuppressed=true;
      }
    } else if(_r99DepthNormalsSuppressed) {
      _r99DepthNormalsSuppressed=false;
      auto props=_cameraProperties.find(kMainCameraKey);
      CameraPropertyData empty{};
      ApplyCameraProperties(mainCamPtr,props==_cameraProperties.end()?empty:props->second);
      (void)0;
    }
  }
  // R105F: restore authored alpha as soon as the outline expires (including
  // practice catch-up, resolution switches and disabled post-processing).
  // This is a material toggle, not a second render pass. No new retained
  // scene pointers; the material follows the existing prefab-owned lifecycle.
  if(_r105GroundMask && !_isResetting) {
    if(auto it=_livePrefabs.find("library2");it!=_livePrefabs.end() && !it->second.ownedMaterials.empty()) {
      auto& prefab=it->second;
      bool const tag=allowCameraApplier && IsAlive(mainCamPtr) && FluxR99Active() && FluxR99Policy::GroundMask(_r99FluxMode) &&
          FluxR99Policy::OutlineWindow(CurrentSongTime()) && UsesTextureArrayStereo() && !GetDisableAllBlits() &&
          std::any_of(_preEffects.begin(),_preEffects.end(),[this](auto const& effect){
            return NormalizeAssetKey(effect.data.asset)=="assets/shaders/outline.mat" && CanUseBlitMaterial(effect.data.material,effect.data.pass);
          });
      if(tag!=prefab.groundTagged) {
        for(auto& material:prefab.ownedMaterials)if(material && IsAlive(material.ptr())) {
          auto* mat=material.ptr();auto c=mat->GetColor(u"_Color");c.a=tag?2.f:0.f;mat->SetColor(u"_Color",c);
        }
        prefab.groundTagged=tag;
        (void)0;
      }
    }
  }
  RefreshResolvedGrabTarget(mainCamPtr);
  RefreshCameraApplier(mainCamGO, allowCameraApplier);
}

void Runtime::RefreshMultipassRendering(UnityEngine::GameObject* mainCamGO) {

  if (IsAlive(mainCamGO) && _currentBeatmapData != nullptr && !_isResetting) {
    _multipassController = EnsureMultipassKeywordController(mainCamGO);
    return;
  }
  if (_multipassController != nullptr && UnityEngine::Object::op_Implicit_bool(_multipassController)) {
    _multipassController->set_enabled(false);
    UnityEngine::Object::Destroy(_multipassController);
  }
  _multipassController = nullptr;
  SetMultipassShaderState(false);
}

MultipassKeywordController* Runtime::EnsureMultipassKeywordController(UnityEngine::GameObject* gameObject) {
  if (!IsAlive(gameObject)) return nullptr;
  auto* controller = IsAlive(_multipassController) &&
                             _multipassController->get_gameObject().unsafePtr() == gameObject
                         ? _multipassController
                         : gameObject->GetComponent<MultipassKeywordController*>();
  if (!IsAlive(controller)) {
    controller = gameObject->AddComponent<MultipassKeywordController*>();
  }
  if (IsAlive(controller)) {
    // _StereoActiveEye is authored only for true MultiPass. Multiview selects
    // its eye from the texture-array layer and must not use this controller.
    bool const enabled = GetMultipassRenderingEnabled() &&
                         UnityEngine::XR::XRSettings::get_enabled();
    if (controller->get_enabled() != enabled) {
      controller->set_enabled(enabled);
    }
    if (!enabled) {
      SetMultipassShaderState(false);
    }
  }
  return controller;
}

void Runtime::RefreshCameraApplier(UnityEngine::GameObject* mainCamGO, bool allowCameraApplier) {
  if (IsRenderSuspended()) allowCameraApplier = false;
  if (!allowCameraApplier) {
    if (_cameraApplier != nullptr && UnityEngine::Object::op_Implicit_bool(_cameraApplier) &&
        _cameraApplier->get_enabled()) {
      _cameraApplier->set_enabled(false);
    }
    return;
  }
  if (!IsAlive(mainCamGO)) {
    DestroyCameraApplier();
    return;
  }
  bool createdApplier = false;
  if (_cameraApplier == nullptr || !UnityEngine::Object::op_Implicit_bool(_cameraApplier) ||
      _cameraApplierGO != mainCamGO ||
      _cameraApplier->sessionGeneration != _lifecycle.Generation()) {
    DestroyCameraApplier();
    _cameraApplier = mainCamGO->AddComponent<CameraApplier*>();
    _cameraApplier->set_enabled(false);
    _cameraApplierGO = mainCamGO;
    _cameraApplier->sessionGeneration = _lifecycle.Generation();
    createdApplier = true;
  }

  if (createdApplier || !IsAlive(_cameraApplier->imageEffectController)) {
    _cameraApplier->imageEffectController =
        mainCamGO->GetComponent<GlobalNamespace::ImageEffectController*>();
  }
  if (createdApplier || !IsAlive(_cameraApplier->mainEffectController)) {
    _cameraApplier->mainEffectController =
        mainCamGO->GetComponent<GlobalNamespace::MainEffectController*>();
  }
  _cameraApplier->hasMainEffect =
      IsAlive(_cameraApplier->imageEffectController) &&
      _cameraApplier->imageEffectController->get_isActiveAndEnabled() &&
      _cameraApplier->imageEffectController->__cordl_internal_get__renderImageCallback() != nullptr;

  bool const needsSecondaryCameraApplier = !_secondaryCameras.empty();
  // A beat-0 CreateScreenTexture/Blit can arrive before the first camera
  // callback (notably when bloom is disabled). Keep CameraApplier alive long
  // enough to cache the actual Quest XR descriptor and drain that queue.
  bool const needsStartupPostProcessing =
      !_deferredStartupPostProcessingEvents.empty();
  bool const needsBlit = needsSecondaryCameraApplier ||
                         needsStartupPostProcessing ||
                         (!GetDisableAllBlits() &&
                          (!_preEffects.empty() || !_postEffects.empty() ||
                           HasMidRenderEffects()));
  bool const needsRenderer = needsBlit || FluxBloomCompatibilityActive() || SeparateEye::NativeWireframeDonors() || (UsingPcConversion() && (GetExperimentalSeparateEye() || MirrorProbe::Wanted()));
  if (_cameraApplier->get_enabled() != needsRenderer) _cameraApplier->set_enabled(needsRenderer);
}

void Runtime::DestroyCameraApplier() {
  RemoveMidRenderCommandBuffers(_cameraApplier);
  if (_cameraApplier != nullptr && UnityEngine::Object::op_Implicit_bool(_cameraApplier)) {
    _cameraApplier->set_enabled(false);
    _cameraApplier->sessionGeneration = 0;
    _cameraApplier->hasMainEffect = false;
    _cameraApplier->imageEffectController = nullptr;
    _cameraApplier->mainEffectController = nullptr;
    UnityEngine::Object::Destroy(_cameraApplier);
  }
  _cameraApplier = nullptr;
  _cameraApplierGO = nullptr;
}

}
