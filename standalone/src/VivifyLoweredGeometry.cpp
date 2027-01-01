// Meshes for shaders whose geometry stage the converter moved into the vertex
// stage (0.15.55, VivifyGeometryLowering.hpp). Each renderer drawn with such a
// shader gets a copy of its mesh in which every triangle has its own three
// vertices, each carrying all three corners of its triangle (UV channels 5, 6
// and 7) and which corner it is (UV channel 4: x the corner, w = 1).

#include "VivifyLoweredGeometry.hpp"
#include <cmath>
#include "VivifyFluxR100Policy.hpp"
#include "VivifyGrassRoots.hpp"
#include "VivifyRuntime.hpp"
#include <map>
#include "UnityEngine/Object.hpp"
#if __has_include("UnityEngine/Rendering/VertexAttribute.hpp")
#include "UnityEngine/Rendering/VertexAttribute.hpp"
#define VIVIFY_GRASS_VERTEX_ATTRIBUTE 1
#endif

#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "VivifyRuntimeInternal.hpp"
#include "UnityEngine/Bounds.hpp"
#include "UnityEngine/Color32.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/Mesh.hpp"
#include "UnityEngine/MeshFilter.hpp"
#include "UnityEngine/MeshRenderer.hpp"
#include "UnityEngine/MeshTopology.hpp"
#include "UnityEngine/Rendering/IndexFormat.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/SkinnedMeshRenderer.hpp"
#include "UnityEngine/Vector2.hpp"
#include "UnityEngine/Vector3.hpp"
#include "UnityEngine/Vector4.hpp"

namespace Vivify::LoweredGeometry {
namespace {
std::mutex gNamesMutex;
std::set<std::string> gShaderNames;
std::set<std::string> gGrassShaderNames;
std::set<std::string> gNativeShaderNames;
bool gNativeCompactFlux=false;
bool gNativeWireframe=false;
bool gNativeRealCorners=false;

struct Prepared {
  SafePtrUnity<UnityEngine::Mesh> source;
  SafePtrUnity<UnityEngine::Mesh> mesh;  // null: the source could not be prepared
};
std::unordered_map<UnityEngine::Mesh*, Prepared> gPrepared;
std::set<UnityEngine::Mesh*> gOurs;
using GrassKey = std::pair<UnityEngine::Mesh*,std::vector<unsigned>>;
std::map<GrassKey,Prepared> gGrassPrepared;
std::map<UnityEngine::Mesh*,SafePtrUnity<UnityEngine::Mesh>> gGrassOurs;
std::map<std::pair<UnityEngine::Mesh*,bool>,Prepared> gNativePrepared;
std::map<UnityEngine::Mesh*,SafePtrUnity<UnityEngine::Mesh>> gNativeOurs;
size_t gNativePacketVertices=0;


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

// A mixed material tree must keep its untouched trunk submesh. Refuse layouts
// we cannot preserve rather than silently destroying secondary UVs or skinning.
template<class Mesh> bool GrassLayout(Mesh* mesh,bool mixed){
#ifdef VIVIFY_GRASS_VERTEX_ATTRIBUTE
  using A=UnityEngine::Rendering::VertexAttribute;
  if constexpr(requires(Mesh* m){m->HasVertexAttribute(A(0));m->GetVertexAttributeDimension(A(0));m->get_blendShapeCount();}){
    if(mesh->get_blendShapeCount()!=0)return false;
    if(mixed){for(int i=5;i<=13;i++)if(mesh->HasVertexAttribute(A(i)))return false;
      if(mesh->HasVertexAttribute(A(4))&&mesh->GetVertexAttributeDimension(A(4))!=2)return false;}
    return true;
  }
#endif
  return !mixed;
}
template<class Bounds> void ExpandGrassBounds(Bounds& bounds,float amount){
  if constexpr(requires(Bounds& b){b.Expand(amount);})bounds.Expand(amount);
}
template<class Mesh> void UploadGrass(Mesh* mesh){if constexpr(requires(Mesh* m){m->UploadMeshData(true);})mesh->UploadMeshData(true);}
std::string CanonicalGrassName(std::string name){while(name.starts_with("__Vivify")){auto at=name.find('/');if(at==std::string::npos)break;name.erase(0,at+1);}return name;}
// Factor zero means an ordinary submesh. Noninteger factors, unexpected
// material slots and unsupported topology leave the source intact.
std::vector<unsigned> GrassFactors(UnityEngine::Renderer* renderer,UnityEngine::Mesh* mesh,float& padding,bool& requested){
  auto materials=renderer->get_sharedMaterials();int count=mesh->get_subMeshCount();if(!materials||count<1)return {};
  static int const tess=UnityEngine::Shader::PropertyToID(u"_TessellationUniform");
  static int const height=UnityEngine::Shader::PropertyToID(u"_BladeHeight"),hr=UnityEngine::Shader::PropertyToID(u"_BladeHeightRandom"),width=UnityEngine::Shader::PropertyToID(u"_BladeWidth"),wr=UnityEngine::Shader::PropertyToID(u"_BladeWidthRandom");
  std::vector<unsigned> factors(count);bool valid=materials.size()==count;
  std::lock_guard lock(gNamesMutex);
  for(int i=0;i<materials.size();++i){auto* mat=materials[i].unsafePtr();if(!IsManagedAlive(mat))continue;auto shader=mat->get_shader();if(!IsManagedAlive(shader.unsafePtr())||!gGrassShaderNames.contains(CanonicalGrassName(static_cast<std::string>(shader->get_name()))))continue;
    requested=true;
    if(!shader->get_isSupported() || static_cast<std::string>(shader->get_name())!=CanonicalGrassName(static_cast<std::string>(shader->get_name()))){valid=false;(void)0;continue;}
    if(i>=count||!mat->HasProperty(tess)){valid=false;continue;}factors[i]=GrassRoots::Factor(mat->GetFloat(tess));if(!factors[i])valid=false;
    auto size=[&](int id){return mat->HasProperty(id)?std::abs(mat->GetFloat(id)):0.f;};float extent=size(height)+size(hr)+size(width)+size(wr);if(std::isfinite(extent))padding=std::max(padding,extent*2.f);
  }
  if(!requested||!valid)return {};return factors;
}
// A native std::vector<ArrayW<T>> is not an IL2CPP GC root. Keep managed
// allocations explicitly alive across subsequent Unity calls and large bakes.
template<class T> SafePtr<Array<T>> RootGrassArray(ArrayW<T> array){if(!array)return {};return SafePtr<Array<T>>(static_cast<Array<T>*>(array));}
UnityEngine::Mesh* BakeGrass(UnityEngine::Mesh* source,std::vector<unsigned> const& factors,float padding){
  using namespace GrassRoots;
  bool mixed=std::find(factors.begin(),factors.end(),0)!=factors.end();
  if(!source->get_isReadable()||!GrassLayout(source,mixed))throw std::runtime_error("source unreadable or unsupported vertex layout");
  std::string name=static_cast<std::string>(source->get_name());
  (void)0;
  SafePtrUnity<UnityEngine::Mesh> sourceRoot;sourceRoot=source;
  (void)0;
  auto v=source->get_vertices();auto vRoot=RootGrassArray(v);
  (void)0;
  auto n=source->get_normals();auto nRoot=RootGrassArray(n);
  (void)0;
  auto t=source->get_tangents();auto tRoot=RootGrassArray(t);
  (void)0;
  auto uv=mixed?source->get_uv():ArrayW<UnityEngine::Vector2>();auto uvRoot=uv?RootGrassArray(uv):SafePtr<Array<UnityEngine::Vector2>>{};
  auto colors=mixed?source->get_colors32():ArrayW<UnityEngine::Color32>();auto colorsRoot=colors?RootGrassArray(colors):SafePtr<Array<UnityEngine::Color32>>{};
  if(!v||!n||!t||v.size()==0||n.size()!=v.size()||t.size()!=v.size())throw std::runtime_error("missing source basis");
  std::vector<Corner> input(v.size());for(size_t i=0;i<input.size();++i)input[i]={{v[i].x,v[i].y,v[i].z},{n[i].x,n[i].y,n[i].z},{t[i].x,t[i].y,t[i].z,t[i].w}};
  std::vector<std::vector<Corner>> roots(factors.size());std::vector<std::vector<int32_t>> indices(factors.size());
  size_t total=mixed?input.size():0;uint64_t totalRoots=0;
  for(size_t s=0;s<factors.size();++s){if(source->GetTopology(s)!=UnityEngine::MeshTopology::Triangles)throw std::runtime_error("nontriangle source");
    (void)0;
    auto tri=source->GetTriangles(s);auto triRoot=RootGrassArray(tri);if(!tri||tri.size()==0||tri.size()%3)throw std::runtime_error("empty or invalid index data");
    std::vector<int32_t> ix(tri.size());for(size_t i=0;i<ix.size();++i){ix[i]=tri[i];if(ix[i]<0||size_t(ix[i])>=input.size())throw std::runtime_error("invalid source index");}
    if(!factors[s]){indices[s]=std::move(ix);continue;}
    (void)0;
    auto key=Fingerprint(input,ix,factors[s]);auto path=PackedCache::Group("/sdcard/ModData/com.beatgames.beatsaber/Mods/Vivify/ConvertedBundles",SelectedVivifyMapPathRef())/("grass-"+std::to_string(key)+".bin");
    bool hit=ReadCache(path,key,roots[s]);if(!hit){roots[s]=Bake(input,ix,factors[s]);ThinTo80Percent(roots[s]);if(!WriteCache(path,key,roots[s]))(void)0;}
    totalRoots+=roots[s].size();if(totalRoots>kMaxRoots||total+3ull*roots[s].size()>size_t(std::numeric_limits<int32_t>::max()))throw std::runtime_error("mesh allocation unsafe");
    total+=3*roots[s].size();(void)0;
  }
  if(!totalRoots)throw std::runtime_error("no grass roots");
  auto count=static_cast<il2cpp_array_size_t>(total);
  (void)0;
  auto pos=ArrayW<UnityEngine::Vector3>(count);auto posRoot=RootGrassArray(pos);
  auto norm=ArrayW<UnityEngine::Vector3>(count);auto normRoot=RootGrassArray(norm);
  auto tan=ArrayW<UnityEngine::Vector4>(count);auto tanRoot=RootGrassArray(tan);
  auto marker=ArrayW<UnityEngine::Vector2>(count);auto markerRoot=RootGrassArray(marker);
  bool hasUV=mixed&&uv&&uv.size()==v.size(),hasColors=mixed&&colors&&colors.size()==v.size();
  auto outUV=hasUV?ArrayW<UnityEngine::Vector2>(count):ArrayW<UnityEngine::Vector2>();auto outUVRoot=outUV?RootGrassArray(outUV):SafePtr<Array<UnityEngine::Vector2>>{};
  auto outColors=hasColors?ArrayW<UnityEngine::Color32>(count):ArrayW<UnityEngine::Color32>();auto outColorsRoot=outColors?RootGrassArray(outColors):SafePtr<Array<UnityEngine::Color32>>{};
  size_t at=0;if(mixed){for(;at<input.size();++at){pos[at]=v[at];norm[at]=n[at];tan[at]=t[at];marker[at]=UnityEngine::Vector2(0,0);if(hasUV)outUV[at]=uv[at];if(hasColors)outColors[at]=colors[at];}}
  for(size_t s=0;s<roots.size();++s){if(!factors[s])continue;auto const& rs=roots[s];indices[s].resize(3*rs.size());size_t j=0;
    for(auto const& r:rs)for(int c=0;c<3;c++,at++,j++){
      pos[at]=UnityEngine::Vector3(r.position[0],r.position[1],r.position[2]);norm[at]=UnityEngine::Vector3(r.normal[0],r.normal[1],r.normal[2]);tan[at]=UnityEngine::Vector4(r.tangent[0],r.tangent[1],r.tangent[2],r.tangent[3]);marker[at]=UnityEngine::Vector2(float(c),1);indices[s][j]=static_cast<int32_t>(at);
      if(hasUV)outUV[at]=UnityEngine::Vector2(c==1?1.f:c==2?.5f:0.f,c==2?1.f:0.f);
    }
  }
  (void)0;
  auto* mesh=UnityEngine::Mesh::New_ctor();if(!IsManagedAlive(mesh))return nullptr;
  SafePtrUnity<UnityEngine::Mesh> meshRoot;meshRoot=mesh;
  try{mesh->set_name(StringW(name+" (Vivify baked grass: "+std::to_string(totalRoots)+" roots, "+std::to_string(total)+" vertices)"));if(total>65535)mesh->set_indexFormat(UnityEngine::Rendering::IndexFormat::UInt32);
    mesh->SetVertices(pos);mesh->set_normals(norm);mesh->set_tangents(tan);mesh->SetUVs(4,marker);if(hasUV)mesh->set_uv(outUV);if(hasColors)mesh->set_colors32(outColors);
    mesh->set_subMeshCount(static_cast<int>(factors.size()));for(size_t s=0;s<factors.size();++s){
      (void)0;
      auto managed=ArrayW<int32_t>(static_cast<il2cpp_array_size_t>(indices[s].size()));auto indexRoot=RootGrassArray(managed);
      for(size_t i=0;i<indices[s].size();++i)managed[i]=indices[s][i];mesh->SetTriangles(managed,static_cast<int>(s),false);
      std::vector<int32_t>().swap(indices[s]);
    }
    auto bounds=source->get_bounds();ExpandGrassBounds(bounds,padding);mesh->set_bounds(bounds);(void)0;UploadGrass(mesh);
  }catch(...){UnityEngine::Object::Destroy(mesh);throw;}
  (void)0;return mesh;
}
UnityEngine::Mesh* PreparedGrass(UnityEngine::Mesh* source,std::vector<unsigned> const& factors,float padding){
  GrassKey key{source,factors};if(auto it=gGrassPrepared.find(key);it!=gGrassPrepared.end()){
    if(it->second.source&&IsManagedAlive(it->second.source.ptr()))return it->second.mesh&&IsManagedAlive(it->second.mesh.ptr())?it->second.mesh.ptr():nullptr;gGrassPrepared.erase(it);}
  UnityEngine::Mesh* mesh=nullptr;try{mesh=BakeGrass(source,factors,padding);}catch(std::exception const& e){(void)0;}catch(...){(void)0;}
  Prepared entry;entry.source=source;if(mesh){(void)0;entry.mesh=mesh;gGrassOurs[mesh]=mesh;}gGrassPrepared.emplace(std::move(key),std::move(entry));return mesh;
}

UnityEngine::Mesh* Expand(UnityEngine::Mesh* source) {
  std::string const name = static_cast<std::string>(source->get_name());
  if (!source->get_isReadable()) {
    (void)0;
    return nullptr;
  }
  int const subMeshes = source->get_subMeshCount();
  std::vector<ArrayW<int32_t>> triangles;
  size_t total = 0;
  for (int s = 0; s < subMeshes; s++) {
    if (source->GetTopology(s) != UnityEngine::MeshTopology::Triangles) {
      (void)0;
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
  return mesh;
}

// R94F packet ABI. Independent source triangles, 12 output slots. Every
// slot carries all three source corners, allowing the vertex shader to replay
// the exact authored geometry computation and select its own emitted vertex.
UnityEngine::Mesh* ExpandNative(UnityEngine::Mesh* source, bool compact, bool wireframe=false,bool realCorners=false) {
  size_t const slots=FluxR100Policy::Slots(compact); constexpr size_t limit=1000000;
  if(!source->get_isReadable()){
    // These exact native maps reference Unity's external built-in unit cube.
    // Its position-only triangles are sufficient for both wireframe kernels.
    if(!wireframe||static_cast<std::string>(source->get_name())!="Cube"||source->get_vertexCount()!=24||source->get_subMeshCount()!=1)throw std::runtime_error("unreadable native mesh");
    auto bounds=source->get_bounds();auto c=bounds.get_center(),e=bounds.get_extents();
    if(!(std::abs(c.x)<1e-5f&&std::abs(c.y)<1e-5f&&std::abs(c.z)<1e-5f&&std::abs(e.x-.5f)<1e-5f&&std::abs(e.y-.5f)<1e-5f&&std::abs(e.z-.5f)<1e-5f))throw std::runtime_error("unrecognized builtin cube bounds");
    auto* temp=UnityEngine::Mesh::New_ctor();if(!IsManagedAlive(temp))return nullptr;
    SafePtrUnity<UnityEngine::Mesh> tempRoot;tempRoot=temp;
    struct Cleanup{UnityEngine::Mesh* mesh;~Cleanup(){UnityEngine::Object::Destroy(mesh);}} cleanup{temp};
    auto pos=ArrayW<UnityEngine::Vector3>(8);auto pr=RootGrassArray(pos);
    for(int i=0;i<8;i++)pos[i]=UnityEngine::Vector3((i&1)?.5f:-.5f,(i&2)?.5f:-.5f,(i&4)?.5f:-.5f);
    constexpr int32_t triangles[]={0,2,1,1,2,3,4,5,6,5,7,6,0,4,2,2,4,6,1,3,5,3,7,5,0,1,4,1,5,4,2,6,3,3,6,7};
    auto ix=ArrayW<int32_t>(36);auto ir=RootGrassArray(ix);for(int i=0;i<36;i++)ix[i]=triangles[i];
    temp->SetVertices(pos);temp->set_subMeshCount(1);temp->SetTriangles(ix,0,false);temp->set_bounds(bounds);
    (void)0;
    return ExpandNative(temp,compact,false,realCorners);
  }
  SafePtrUnity<UnityEngine::Mesh> sourceRoot;sourceRoot=source;
  auto p=source->get_vertices();auto pr=RootGrassArray(p);
  auto n=source->get_normals();auto nr=RootGrassArray(n);
  auto t=source->get_tangents();auto tr=RootGrassArray(t);
  auto u=source->get_uv();auto ur=RootGrassArray(u);
  if(!p||!p.size())throw std::runtime_error("empty mesh");
  bool hn=n&&n.size()==p.size(),ht=t&&t.size()==p.size(),hu=u&&u.size()==p.size();
  int sub=source->get_subMeshCount();if(sub<1||sub>128)throw std::runtime_error("unsupported submeshes");
  std::vector<std::vector<int32_t>> indices(sub);size_t total=0;
  for(int s=0;s<sub;++s){if(source->GetTopology(s)!=UnityEngine::MeshTopology::Triangles)throw std::runtime_error("nontriangle native mesh");auto a=source->GetTriangles(s);auto ar=RootGrassArray(a);if(!a||a.size()%3||a.size()/3>(limit-total)/slots)throw std::runtime_error("native packet budget");total+=a.size()/3*slots;auto& ix=indices[s];ix.reserve(a.size());for(auto k:a){if(k<0||size_t(k)>=p.size())throw std::runtime_error("invalid native index");ix.push_back(k);}}
  if(!total)return nullptr;
  if(total>limit-gNativePacketVertices)throw std::runtime_error("native bundle packet budget");
  auto count=static_cast<il2cpp_array_size_t>(total);
  auto pos=ArrayW<UnityEngine::Vector3>(count);auto posRoot=RootGrassArray(pos);
  auto norm=ArrayW<UnityEngine::Vector3>(count);auto normRoot=RootGrassArray(norm);
  auto tan=ArrayW<UnityEngine::Vector4>(count);auto tanRoot=RootGrassArray(tan);
  ArrayW<UnityEngine::Vector4> uv[8];
  // SafePtr is move-constructible, not assignable. Keep every UV array rooted
  // until all mesh uploads have completed.
  std::vector<SafePtr<Array<UnityEngine::Vector4>>> uvRoots;
  uvRoots.reserve(8);
  for(int c=0;c<8;++c){uv[c]=ArrayW<UnityEngine::Vector4>(count);uvRoots.emplace_back(RootGrassArray(uv[c]));}
  size_t at=0;
  for(auto const& ix:indices)for(size_t k=0;k<ix.size();k+=3){int a=ix[k],b=ix[k+1],c=ix[k+2];
    auto pa=p[a],pb=p[b],pc=p[c];auto na=hn?n[a]:UnityEngine::Vector3(0,0,0),nb=hn?n[b]:UnityEngine::Vector3(0,0,0),nc=hn?n[c]:UnityEngine::Vector3(0,0,0);
    auto ta=ht?t[a]:UnityEngine::Vector4(0,0,0,1),tb=ht?t[b]:UnityEngine::Vector4(0,0,0,1),tc=ht?t[c]:UnityEngine::Vector4(0,0,0,1);
    auto ua=hu?u[a]:UnityEngine::Vector2(0,0),ub=hu?u[b]:UnityEngine::Vector2(0,0),uc=hu?u[c]:UnityEngine::Vector2(0,0);
    for(size_t slot=0;slot<slots;++slot,++at){
      pos[at]=realCorners?(slot==0?pa:slot==1?pb:pc):pa;
      norm[at]=realCorners?(slot==0?na:slot==1?nb:nc):na;
      tan[at]=realCorners?(slot==0?ta:slot==1?tb:tc):ta;
      uv[0][at]=UnityEngine::Vector4(ua.x,ua.y,ub.x,ub.y);uv[1][at]=UnityEngine::Vector4(uc.x,uc.y,float(slot),93.25f);
      uv[2][at]=UnityEngine::Vector4(pb.x,pb.y,pb.z,float(k/3));uv[3][at]=UnityEngine::Vector4(pc.x,pc.y,pc.z,0);
      uv[4][at]=UnityEngine::Vector4(nb.x,nb.y,nb.z,0);uv[5][at]=UnityEngine::Vector4(nc.x,nc.y,nc.z,0);uv[6][at]=tb;uv[7][at]=tc;
    }
  }
  auto* mesh=UnityEngine::Mesh::New_ctor();if(!IsManagedAlive(mesh))return nullptr;SafePtrUnity<UnityEngine::Mesh> meshRoot;meshRoot=mesh;
  try{mesh->set_name(StringW(static_cast<std::string>(source->get_name())+(compact?" (Vivify native compact triangle replay)":" (Vivify native triangle replay)")));if(total>65535)mesh->set_indexFormat(UnityEngine::Rendering::IndexFormat::UInt32);
    mesh->SetVertices(pos);mesh->set_normals(norm);mesh->set_tangents(tan);for(int i=0;i<8;++i)mesh->SetUVs(i,uv[i]);
    mesh->set_subMeshCount(sub);at=0;for(int s=0;s<sub;++s){auto count=indices[s].size()/3*slots;auto a=ArrayW<int32_t>(static_cast<il2cpp_array_size_t>(count));auto ar=RootGrassArray(a);for(size_t j=0;j<count;++j)a[j]=static_cast<int32_t>(at++);mesh->SetTriangles(a,s,false);}
    auto bounds=source->get_bounds();ExpandGrassBounds(bounds,2.f);mesh->set_bounds(bounds);
  }catch(...){UnityEngine::Object::Destroy(mesh);throw;}
  gNativePacketVertices+=total;
  (void)0;return mesh;
}
UnityEngine::Mesh* NativePreparedFor(UnityEngine::Mesh* source,bool compact){
  if(auto it=gNativeOurs.find(source);it!=gNativeOurs.end()&&it->second&&IsManagedAlive(it->second.ptr()))return source;
  auto key=std::make_pair(source,compact);
  if(auto it=gNativePrepared.find(key);it!=gNativePrepared.end()){if(it->second.source&&IsManagedAlive(it->second.source.ptr()))return it->second.mesh&&IsManagedAlive(it->second.mesh.ptr())?it->second.mesh.ptr():nullptr;gNativePrepared.erase(it);}
  UnityEngine::Mesh* mesh=nullptr;try{mesh=ExpandNative(source,compact,gNativeWireframe,gNativeRealCorners);}catch(std::exception const& ex){if(gNativeWireframe)(void)0;}catch(...){if(gNativeWireframe)(void)0;}
  Prepared entry;entry.source=source;if(mesh){entry.mesh=mesh;gNativeOurs[mesh]=mesh;}gNativePrepared.emplace(key,std::move(entry));return mesh;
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

void ClearShaderNames() { std::lock_guard lock(gNamesMutex); gShaderNames.clear();gGrassShaderNames.clear();gNativeShaderNames.clear();gNativeCompactFlux=false;gNativeWireframe=false;gNativeRealCorners=false; }
void NoteGrassShaders(std::vector<std::string> const& names){std::lock_guard lock(gNamesMutex);for(auto const& name:names)gGrassShaderNames.insert(CanonicalGrassName(name));}
void ReleaseGrassMeshes(){for(auto& [key,mesh]:gNativeOurs)if(mesh&&IsManagedAlive(mesh.ptr()))UnityEngine::Object::Destroy(mesh.ptr());gNativePrepared.clear();gNativeOurs.clear();gNativePacketVertices=0;for(auto& [key,mesh]:gGrassOurs)if(mesh&&IsManagedAlive(mesh.ptr()))UnityEngine::Object::Destroy(mesh.ptr());gGrassPrepared.clear();gGrassOurs.clear();}
void NoteShaders(std::vector<std::string> const& names) {
  if (names.empty()) return;
  std::lock_guard lock(gNamesMutex);
  for (auto const& name : names) gShaderNames.insert(name);
}

void NoteNativeShaders(std::vector<std::string> const& names,bool compactFlux,bool wireframe,bool realCorners){std::lock_guard lock(gNamesMutex);gNativeShaderNames.clear();gNativeShaderNames.insert(names.begin(),names.end());gNativeCompactFlux=compactFlux;gNativeWireframe=wireframe;gNativeRealCorners=realCorners;}
bool PrepareNative(UnityEngine::GameObject* root,int* prepared){
  {std::lock_guard lock(gNamesMutex);if(gNativeShaderNames.empty())return true;}
  if(!IsManagedAlive(root))return true;
  auto renderers=root->GetComponentsInChildren<UnityEngine::Renderer*>(true);auto rr=RootGrassArray(renderers);if(!renderers)return true;
  for(auto* renderer:renderers){if(!IsManagedAlive(renderer))continue;auto materials=renderer->get_sharedMaterials();auto mr=RootGrassArray(materials);if(!materials)continue;
    int matched=0;bool supported=true,compact=false;{std::lock_guard lock(gNamesMutex);for(int j=0;j<materials.size();++j){auto* mat=materials[j].unsafePtr();if(!IsManagedAlive(mat))continue;auto shader=mat->get_shader();if(!IsManagedAlive(shader.unsafePtr())||!gNativeShaderNames.contains(static_cast<std::string>(shader->get_name())))continue;++matched;supported&=shader->get_isSupported();compact=gNativeCompactFlux;}}
    if(!matched)continue;if(!supported||matched!=materials.size()||!il2cpp_utils::try_cast<UnityEngine::MeshRenderer>(renderer).value_or(nullptr)){if(gNativeWireframe)(void)0;return false;}
    auto filter=renderer->get_gameObject()->GetComponent<UnityEngine::MeshFilter*>();if(!IsManagedAlive(filter))return false;auto source=filter->get_sharedMesh();if(!IsManagedAlive(source.unsafePtr())||materials.size()!=source->get_subMeshCount())return false;
    auto* mesh=NativePreparedFor(source.unsafePtr(),compact);if(!mesh)return false;filter->set_sharedMesh(mesh);if(prepared)++*prepared;
  }return true;
}

void Prepare(UnityEngine::GameObject* root) {
  if (!IsManagedAlive(root)) return;
  bool grassActive=false;
  {
    std::lock_guard lock(gNamesMutex);
    if (gShaderNames.empty()&&gGrassShaderNames.empty()) return;
    grassActive=!gGrassShaderNames.empty();
  }
  int prepared = 0;
  auto renderers = root->GetComponentsInChildren<UnityEngine::Renderer*>(true);
  if(!renderers)return;auto rendererRoot=RootGrassArray(renderers);
  for (int i = 0; renderers && i < renderers.size(); i++) {
    auto* renderer = renderers[i];
    if (!IsManagedAlive(renderer)||(!grassActive&&!UsesLoweredShader(renderer))) continue;
    if (auto* skinned = il2cpp_utils::try_cast<UnityEngine::SkinnedMeshRenderer>(renderer).value_or(nullptr)) {

      continue;
    }
    auto filter = renderer->get_gameObject()->GetComponent<UnityEngine::MeshFilter*>();
    if (!IsManagedAlive(filter)) continue;
    auto source = filter->get_sharedMesh();
    if (!IsManagedAlive(source.unsafePtr()) || gOurs.contains(source.unsafePtr())) continue;
    if(auto it=gGrassOurs.find(source.unsafePtr());it!=gGrassOurs.end()&&it->second&&IsManagedAlive(it->second.ptr()))continue;
    bool grass=false;float padding=1.f;auto factors=grassActive?GrassFactors(renderer,source.unsafePtr(),padding,grass):std::vector<unsigned>{};
    if(grass){if(factors.empty())(void)0;else if(auto* mesh=PreparedGrass(source.unsafePtr(),factors,padding)){
      filter->set_sharedMesh(mesh);(void)0;
    }continue;}
    if(!UsesLoweredShader(renderer))continue;
    if (auto* mesh = PreparedFor(source.unsafePtr())) {
      filter->set_sharedMesh(mesh);
      prepared++;
    }
  }
  if (prepared > 0) {
    (void)0;
  }
}

}  // namespace Vivify::LoweredGeometry
