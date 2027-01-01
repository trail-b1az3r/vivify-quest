#pragma once
#include <string>
#include <vector>
#include <array>
#include <optional>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <set>
#include <map>
#include <cstdint>
#include <cmath>
#include <cctype>
#include <iterator>
#include <tuple>
#include "VivifyLegacyMapPolicy.hpp"
// QPM installs RapidJSON inside beatsaber-hook, not on the top-level
// include path. Keep the same std::string configuration as rapidjson-utils.hpp
// even when this standalone catalog is included before VivifyCompat.hpp.
#ifndef RAPIDJSON_HAS_STDSTRING
#define RAPIDJSON_HAS_STDSTRING 1
#endif
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/document.h"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/writer.h"
#include "beatsaber-hook/shared/rapidjson/include/rapidjson/stringbuffer.h"
namespace Vivify::Models {
struct Spec {
  std::string object, kind, asset;
  int side=-1;
  std::optional<std::array<float,3>> top,bottom;
  std::optional<float> duration;
  std::optional<int> frequency,granularity;
};
struct Choice {
  std::string folder, key, label;
  std::vector<Spec> specs;
  bool notes=false;
  std::string sourceTracks;
  unsigned sourceColors=0; // 1 = A, 2 = B; descriptive, not a destination restriction.
  bool sharedRsihHidden=false; // Browsing only; original choices remain resolvable.
  bool HasSaberModel(int side) const { return !notes && std::any_of(specs.begin(),specs.end(),[&](auto const& s){return s.side==side&&s.kind=="object";}); }
  int SaberSourceFor(int side) const { return HasSaberModel(side)?side:HasSaberModel(1-side)?1-side:-1; }
  bool ForSide(int side) const { return !notes && std::any_of(specs.begin(),specs.end(),[&](auto const& s){return s.side==side;}); }
};
inline const rapidjson::Value* Get(const rapidjson::Value& v,const char* k) {
  if(!v.IsObject())return nullptr; auto it=v.FindMember(k); return it==v.MemberEnd()?nullptr:&it->value;
}
inline const rapidjson::Value* Either(const rapidjson::Value& v,const char* a,const char* b) { auto p=Get(v,a);return p?p:Get(v,b); }
inline std::string Text(const rapidjson::Value* v){return v&&v->IsString()?std::string(v->GetString(),v->GetStringLength()):std::string();}
inline std::optional<float> Number(const rapidjson::Value& v,const char* k,float low,float high){auto p=Get(v,k);if(!p||!p->IsNumber())return {};auto n=p->GetDouble();if(!std::isfinite(n)||n<low||n>high)return {};return float(n);}
inline std::optional<std::array<float,3>> Vec(const rapidjson::Value& v,const char* k){auto p=Get(v,k);if(!p||!p->IsArray()||p->Size()!=3)return {};std::array<float,3> a{};for(unsigned i=0;i<3;i++){if(!(*p)[i].IsNumber())return {};double n=(*p)[i].GetDouble();if(!std::isfinite(n)||std::abs(n)>100)return {};a[i]=float(n);}return a;}
inline std::optional<int> Integer(const rapidjson::Value& v,const char* k,int low,int high){auto p=Get(v,k);if(!p||!p->IsInt()||p->GetInt()<low||p->GetInt()>high)return {};return p->GetInt();}
inline std::string Signature(const std::vector<Spec>& specs){
  // Stable exact identity; ignore source tracks and beat index so repeated assignments collapse.
  rapidjson::StringBuffer buf; rapidjson::Writer<rapidjson::StringBuffer> w(buf);w.StartArray();
  for(auto const& s:specs){w.StartArray();w.String(s.object.c_str());w.String(s.kind.c_str());w.String(s.asset.c_str());w.Int(s.side);
    for(auto const* p:{&s.top,&s.bottom}){if(*p){w.StartArray();for(float n:**p)w.Double(n);w.EndArray();}else w.Null();}
    if(s.duration)w.Double(*s.duration);else w.Null();if(s.frequency)w.Int(*s.frequency);else w.Null();if(s.granularity)w.Int(*s.granularity);else w.Null();w.EndArray();}
  w.EndArray();return std::string(buf.GetString(),buf.GetSize());
}
inline std::vector<std::string> Tracks(const rapidjson::Value& v){
  std::vector<std::string> out; auto* t=Either(v,"track","_track"); if(!t)return out;
  auto add=[&](auto const& x){auto s=Text(&x);if(!s.empty()&&s.size()<1024)out.push_back(std::move(s));};
  if(t->IsArray())for(auto const& x:t->GetArray())add(x);else add(*t);return out;
}
inline std::map<std::string,unsigned> ChartTracks(const rapidjson::Value& chart){
  std::map<std::string,unsigned> out;
  auto add=[&](const rapidjson::Value* rows){if(!rows||!rows->IsArray())return;for(auto const& row:rows->GetArray()){
    auto cd=Either(row,"customData","_customData");if(!cd)continue;
    auto col=Either(row,"c","_type");unsigned mask=4;if(col&&col->IsInt()&&col->GetInt()>=0&&col->GetInt()<2)mask=1u<<col->GetInt();
    for(auto const& t:Tracks(*cd))out[t]|=mask;
  }};
  for(auto k:{"colorNotes","_notes"})add(Get(chart,k));
  return out;
}
inline bool IsNoteSlot(int slot){return slot==0||slot==3;}
inline int NoteSide(int slot){return slot==3?1:0;}
inline std::optional<rapidjson::Document> ReadJson(std::filesystem::path const& path, std::uintmax_t limit=64*1024*1024){
  std::error_code ec;auto size=std::filesystem::file_size(path,ec);if(ec||size>limit)return {};
  std::ifstream in(path,std::ios::binary);if(!in)return {};std::string data((std::istreambuf_iterator<char>(in)),{});
  rapidjson::Document d;d.Parse(data.data(),data.size());if(d.HasParseError()||!d.IsObject())return {};return std::move(d);
}
inline std::optional<rapidjson::Document> ReadInfo(std::string const& folder){
  for(auto name:{"Info.dat","info.dat","Info.DAT"})if(auto d=ReadJson(std::filesystem::path(folder)/name,4*1024*1024))return d;return {};
}
inline std::string SongName(std::string const& folder){
  if(auto info=ReadInfo(folder)){auto name=Text(Either(*info,"songName","_songName"));if(name.empty())if(auto song=Get(*info,"song"))name=Text(Get(*song,"title"));if(!name.empty())return name;}
  return std::filesystem::path(folder).filename().string();
}
inline std::set<std::string> ChartNames(rapidjson::Value const& info){
  std::set<std::string> names;
  auto read=[&](rapidjson::Value const* diffs){if(!diffs||!diffs->IsArray())return;for(auto const& d:diffs->GetArray()){
    auto n=Text(Either(d,"beatmapDataFilename","_beatmapFilename"));if(n.empty())n=Text(Get(d,"beatmapFilename"));
    if(!n.empty()&&n.size()<1024&&std::filesystem::path(n).filename()==n)names.insert(n);
  }};
  read(Either(info,"difficultyBeatmaps","_difficultyBeatmaps"));
  if(auto sets=Either(info,"difficultyBeatmapSets","_difficultyBeatmapSets");sets&&sets->IsArray())for(auto const& set:sets->GetArray())read(Either(set,"difficultyBeatmaps","_difficultyBeatmaps"));
  return names;
}
inline std::vector<Choice> Scan(std::string const& folder){
  namespace fs=std::filesystem; std::vector<Choice> out;std::set<std::string> seen;std::vector<fs::path> charts;std::error_code ec;
  // Read only playable difficulties referenced by Info.dat, never abandoned
  // chart backups. Fall back to the old scan if the schema has no chart list.
  auto info=ReadInfo(folder);auto names=info?ChartNames(*info):std::set<std::string>{};
  for(auto const& e:fs::directory_iterator(folder,ec)){if(ec)break;if(!e.is_regular_file(ec))continue;auto p=e.path();auto n=p.filename().string();if(!names.empty()&&!names.contains(n))continue;std::transform(n.begin(),n.end(),n.begin(),[](unsigned char c){return char(std::tolower(c));});if(n.ends_with(".dat")&&n!="info.dat"&&e.file_size(ec)<=64*1024*1024&&!ec)charts.push_back(p);ec.clear();}
  std::sort(charts.begin(),charts.end());
  for(auto const& chart:charts){std::ifstream in(chart,std::ios::binary);std::string data((std::istreambuf_iterator<char>(in)),{});if(data.find("AssignObjectPrefab")==std::string::npos)continue;rapidjson::Document d;d.Parse(data.data(),data.size());if(d.HasParseError())continue;auto custom=Either(d,"customData","_customData");if(!custom)continue;auto events=Either(*custom,"customEvents","_customEvents");if(!events||!events->IsArray())continue;auto chartTracks=ChartTracks(d);
    for(auto const& e:events->GetArray()){if(Text(Either(e,"t","_type"))!="AssignObjectPrefab")continue;auto v=Either(e,"d","_data");if(!v||!v->IsObject())continue;
      auto emit=[&](std::vector<Spec> specs,bool notes,std::string tracks={},unsigned colors=0){if(specs.empty()||out.size()>=2048)return;auto key=Signature(specs);if(!seen.insert(key).second){for(auto& c:out)if(c.key==key){c.sourceColors|=colors;break;}return;}auto const& first=specs.front();out.push_back({folder,key,fs::path(first.asset).stem().string(),std::move(specs),notes,std::move(tracks),colors});};
      std::vector<Spec> notes;std::string noteTracks;unsigned noteColors=0;for(auto const* obj:{"colorNotes","bombNotes","burstSliders","burstSliderElements"}){auto q=Get(*v,obj);if(!q||!q->IsObject())continue;auto tracks=Tracks(*q);
      // Same track prerequisite as HandleAssignObjectPrefab. Require at least one actual
      // chart object on the track, not a stray event or a bundle alone. Chain links may
      // inherit their head's tracks at runtime, so retain authored link companions.
      unsigned colors=0;for(auto const& t:tracks)if(auto it=chartTracks.find(t);it!=chartTracks.end())colors|=it->second;
      // Keep original kit companions and signatures for old equipped choices.
      if(std::string_view(obj)=="colorNotes"){noteColors|=(colors&3u);for(auto const& t:tracks){if(!noteTracks.empty())noteTracks+=", ";noteTracks+=t;}}
      for(auto const& k:std::array<std::pair<const char*,const char*>,3>{{{"asset","object"},{"anyDirectionAsset","dot"},{"debrisAsset","debris"}}}){auto a=Text(Get(*q,k.first));if(!a.empty()&&a.size()<1024)notes.push_back({obj,k.second,a});}}
      // A kit must have an actual note mesh, not just a debris assignment.
      if(noteColors&&std::any_of(notes.begin(),notes.end(),[](auto const& s){return s.object=="colorNotes"&&(s.kind=="object"||s.kind=="dot");}))emit(std::move(notes),true,noteTracks,noteColors);
      if(auto q=Get(*v,"saber");q&&q->IsObject()){auto type=Text(Get(*q,"type"));std::transform(type.begin(),type.end(),type.begin(),[](unsigned char c){return char(std::tolower(c));});std::vector<Spec> sabers;for(int side=0;side<2;++side){if(!(type.empty()||type=="both"||(side==0&&(type=="left"||type=="sabera"))||(side==1&&(type=="right"||type=="saberb"))))continue;auto a=Text(Get(*q,"asset"));if(!a.empty()&&a.size()<1024)sabers.push_back({"saber","object",a,side});auto t=Text(Get(*q,"trailAsset"));if(!t.empty()&&t.size()<1024){Spec s{"saber","trail",t,side};s.top=Vec(*q,"trailTopPos");s.bottom=Vec(*q,"trailBottomPos");s.duration=Number(*q,"trailDuration",0.01f,10.f);s.frequency=Integer(*q,"trailSamplingFrequency",1,240);s.granularity=Integer(*q,"trailGranularity",1,512);sabers.push_back(std::move(s));}}if(std::any_of(sabers.begin(),sabers.end(),[](auto const& s){return s.kind=="object";}))emit(std::move(sabers),false);}
    }
  }return out;
}
inline Spec const* PreviewSpec(Choice const& c,int slot){
  if(c.notes){for(auto kind:{"object","dot"})for(auto const& s:c.specs)if(s.object=="colorNotes"&&s.kind==kind)return &s;}
  else{auto side=c.SaberSourceFor(slot-1);for(auto const& s:c.specs)if(s.side==side&&s.kind=="object")return &s;}
  return nullptr;
}
inline std::string Encode(Choice const& c){return c.folder+"\n"+c.key;}
// A plan is deliberately side-specific and conservative. A choice is a complete
// portable kit (including dots/debris or trail), not an individual event.
// Keep the original encoded choice keys so existing selections stay valid.
enum class AutoIssue { None, TooMany, Ambiguous };
struct AutoCategory {
  std::array<std::optional<std::string>,2> slots{};
  AutoIssue issue=AutoIssue::None;
  size_t distinctModels=0;
};
struct AutoPlan { AutoCategory notes,sabers; };
inline unsigned SourceSides(Choice const& c){
  return c.notes?(c.sourceColors&3u):((c.HasSaberModel(0)?1u:0u)|(c.HasSaberModel(1)?2u:0u));
}
inline std::string SideLabel(Choice const& c){
  switch(SourceSides(c)){case 1:return "L";case 2:return "R";case 3:return "L+R";default:return "?";}
}
inline std::string CanonicalAsset(std::string a){
  for(auto& c:a){if(c=='\\')c='/';else c=char(std::tolower(static_cast<unsigned char>(c)));}return a;
}
// Verified RSIH pack identities, not arbitrary prefabs with RSIH in their name.
inline int RsihDonorRank(std::string_view folder){
  auto key=LegacyMaps::Key(folder);
  constexpr std::array<std::string_view,7> keys={"bs:512a9","bs:512c7","bs:5129a","bs:512ae","bs:51304","bs:512a6","bs:512ea"};
  auto it=std::find(keys.begin(),keys.end(),key);return it==keys.end()?-1:int(it-keys.begin());
}
inline bool RsihTransmissionTarget(std::string_view folder){
  auto key=LegacyMaps::Key(folder);return key=="bs:4662f"||key=="bs:49f94";
}
inline bool CompleteRsihKit(Choice const& c){
  if(c.notes||RsihDonorRank(c.folder)<0||c.specs.size()!=4)return false;
  for(int side=0;side<2;side++){
    bool model=false,trail=false;
    for(auto const& s:c.specs){
      if(s.side!=side||s.object!="saber")continue;
      auto a=CanonicalAsset(s.asset);
      if(s.kind=="object"&&(a=="assets/rsih saber.prefab"||a=="assets/prefabs/rsih saber.prefab"||a=="assets/rsih saber/rsih saber.prefab"))model=true;
      if(s.kind=="trail"&&a=="assets/rsih saber/mats/rsih_saber_trail.mat"&&s.duration==.2f&&s.frequency==100&&!s.granularity&&s.top==std::array<float,3>{0,0,1.1f}&&s.bottom==std::array<float,3>{0,0,.1f})trail=true;
    }
    if(!model||!trail)return false;
  }return true;
}
inline void CollapseSharedRsihChoices(std::vector<Choice*> const& choices){
  Choice* shared=nullptr;
  for(auto* c:choices)if(c&&CompleteRsihKit(*c)){
    c->label="RSIH Saber";c->sharedRsihHidden=true;
    if(!shared||RsihDonorRank(c->folder)<RsihDonorRank(shared->folder))shared=c;
  }
  if(shared)shared->sharedRsihHidden=false;
}
inline bool BrowseChoice(Choice const& c,bool notes){return c.notes==notes&&!c.sharedRsihHidden;}
inline constexpr std::string_view kRsihRequestPrefix="__vivify_rsih_target:";
inline bool IsRsihRequest(std::array<std::string,4> const& slots){return slots[1].starts_with(kRsihRequestPrefix)&&slots[1]==slots[2]&&slots[0].empty()&&slots[3].empty();}
inline std::array<std::string,4> RsihRequest(std::string const& folder){std::string key=std::string(kRsihRequestPrefix)+folder;return {"",key,key,""};}
inline AutoPlan PlanAutoConfigure(std::vector<Choice> const& choices){
  AutoPlan plan;
  for(bool notes:{true,false}){
    auto& result=notes?plan.notes:plan.sabers;
    std::set<std::string> visualModels;
    // Key by normalized side-local kit. Both vs Left/Right events containing
    // the same prefab/trail are duplicates, not additional models.
    std::array<std::map<std::string,std::string>,2> candidates;
    for(auto const& c:choices){
      if(c.notes!=notes)continue;
      auto sides=SourceSides(c);
      for(int side=0;side<2;side++){
        if(!(sides&(1u<<side)))continue;
        std::vector<Spec> kit;
        for(auto spec:c.specs){
          if(!notes&&spec.side!=side)continue;
          spec.side=-1;spec.asset=CanonicalAsset(std::move(spec.asset));kit.push_back(std::move(spec));
        }
        // Count one model per primary prefab. An authored arrow and dot form
        // a single kit; conflicting companion assets still require manual choice.
        std::string primary;
        for(auto const& spec:kit)if(spec.object==(notes?"colorNotes":"saber")&&spec.kind=="object"){primary=spec.asset;break;}
        if(primary.empty()&&notes)for(auto const& spec:kit)if(spec.object=="colorNotes"&&spec.kind=="dot"){primary=spec.asset;break;}
        if(primary.empty())continue;
        visualModels.insert(primary);
        std::sort(kit.begin(),kit.end(),[](auto const& a,auto const& b){return std::tie(a.object,a.kind,a.asset)<std::tie(b.object,b.kind,b.asset);});
        candidates[side].try_emplace(Signature(kit),Encode(c));
      }
    }
    result.distinctModels=visualModels.size();
    if(visualModels.size()>2){result.issue=AutoIssue::TooMany;continue;}
    if(candidates[0].size()>1||candidates[1].size()>1){result.issue=AutoIssue::Ambiguous;continue;}
    for(int side=0;side<2;side++)if(candidates[side].size()==1)result.slots[side]=candidates[side].begin()->second;
  }
  return plan;
}

inline std::optional<Choice> Resolve(std::string const& key,int slot){auto p=key.find('\n');if(p==std::string::npos)return {};for(auto& c:Scan(key.substr(0,p)))if(c.key==key.substr(p+1)&&((IsNoteSlot(slot)&&c.notes)||(!IsNoteSlot(slot)&&c.SaberSourceFor(slot-1)>=0)))return c;return {};}
}
