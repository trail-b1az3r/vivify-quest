#pragma once
// One append-only physical cache per map. Logical paths have a .vvcdir parent;
// payloads are byte ranges so Unity can load them directly by file offset.
// A complete footer commits a record; incomplete tail records are ignored.
// Never compact while Unity may hold an offset into the file.
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
namespace Vivify::PackedCache {
namespace fs=std::filesystem;
struct View { std::string path; uint64_t offset=0,size=0; };
struct Key { fs::path file; std::string name; };
inline std::optional<Key> Logical(fs::path const& p){
  auto dir=p.parent_path(); if(dir.extension()!=".vvcdir" || p.filename().empty())return {};
  auto archive=dir;archive.replace_extension(".vvc");auto name=p.filename().string();
  if(dir.parent_path().filename()=="NativeRepairs") {archive=dir.parent_path().parent_path()/"ConvertedBundles"/archive.filename();name="native:"+name;}
  return Key{archive,name};
}
inline fs::path Group(fs::path const& root,fs::path level){
  while(level.filename().empty() && level.has_relative_path())level=level.parent_path();
  auto folder=level.filename().string();if(folder.empty())folder="unknown";
  uint64_t hash=1469598103934665603ull;std::string prefix;
  for(unsigned char c:folder){hash^=c;hash*=1099511628211ull;if(prefix.size()<48)prefix.push_back((c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='-'||c=='_'?char(c):'_');}
  return root/(prefix+"_"+std::to_string(hash)+".vvcdir");
}
// Serialize writers per stripe; readers only inspect committed prefixes.
inline std::array<std::mutex,64> writerLocks;
inline constexpr uint64_t magic=0x3152444343564956ULL, done=0x31444e4543564956ULL;
inline constexpr uint64_t deleted=std::numeric_limits<uint64_t>::max();
inline bool Read64(std::istream& s,uint64_t& v){std::array<unsigned char,8>b{};if(!s.read(reinterpret_cast<char*>(b.data()),8))return false;v=0;for(int i=0;i<8;i++)v|=uint64_t(b[i])<<(8*i);return true;}
inline void Write64(std::ostream& s,uint64_t v){for(int i=0;i<8;i++)s.put(char(v>>(8*i)));}
inline uint64_t Align(uint64_t n){return (n+15)&~uint64_t(15);}
struct Index {uint64_t end=0;std::map<std::string,View> entries;bool readable=true;};
inline Index ReadIndex(fs::path const& file){
  Index idx;std::error_code ec;auto size=fs::file_size(file,ec);if(ec){std::error_code e;idx.readable=!fs::exists(file,e)&&!e;return idx;}
  std::ifstream in(file,std::ios::binary);if(!in){idx.readable=false;return idx;}
  while(idx.end<=size && size-idx.end>=24){
    in.seekg(static_cast<std::streamoff>(idx.end));uint64_t m=0,n=0,len=0;
    if(!Read64(in,m)||m!=magic||!Read64(in,n)||!Read64(in,len)||!n||n>4096||n>size-idx.end-24)break;
    std::string name(n,'\0');if(!in.read(name.data(),static_cast<std::streamsize>(n)))break;
    auto offset=Align(idx.end+24+n);auto bytes=len==deleted?0:len;
    if(offset>size||bytes>size-offset||size-offset-bytes<8)break;
    in.seekg(static_cast<std::streamoff>(offset+bytes));uint64_t footer=0;if(!Read64(in,footer)||footer!=done)break;
    idx.end=offset+bytes+8;
    if(len==deleted)idx.entries.erase(name);else idx.entries[name]={file.string(),offset,len};
  }
  return idx;
}
// A pack is immutable between writes. Cache only a fully observed index and
// check size and mtime before/after parsing. Shared ownership keeps a reader's
// index alive even if another thread replaces the cached snapshot.
struct IndexedFile { uintmax_t bytes; fs::file_time_type stamp; std::shared_ptr<Index const> index; };
inline std::mutex indexMutex;
inline std::map<std::string,IndexedFile> indexes;
inline std::shared_ptr<Index const> CachedIndex(fs::path const& file){
  std::error_code ec;auto bytes=fs::file_size(file,ec);if(ec)return std::make_shared<Index>(ReadIndex(file));
  auto stamp=fs::last_write_time(file,ec);if(ec)return std::make_shared<Index>(ReadIndex(file));
  auto key=file.string();
  {std::lock_guard lock(indexMutex);auto it=indexes.find(key);if(it!=indexes.end()&&it->second.bytes==bytes&&it->second.stamp==stamp)return it->second.index;}
  auto idx=std::make_shared<Index>(ReadIndex(file));
  auto after=fs::file_size(file,ec);if(ec||after!=bytes)return idx;
  auto afterStamp=fs::last_write_time(file,ec);if(ec||afterStamp!=stamp||!idx->readable||idx->end!=bytes)return idx;
  {std::lock_guard lock(indexMutex);if(indexes.size()>=32&&!indexes.contains(key))indexes.erase(indexes.begin());indexes.insert_or_assign(key,IndexedFile{bytes,stamp,idx});}
  return idx;
}
inline std::optional<View> Get(fs::path const& p){
  if(auto key=Logical(p)){auto idx=CachedIndex(key->file);auto it=idx->entries.find(key->name);if(it!=idx->entries.end())return it->second;return {};}
  std::error_code ec;auto n=fs::file_size(p,ec);if(ec)return {};return View{p.string(),0,n};
}
inline bool Exists(fs::path const& p){if(Logical(p))return Get(p).has_value();std::error_code ec;return fs::exists(p,ec);}
inline bool Exists(fs::path const& p,std::error_code& ec){if(Logical(p)){ec.clear();return Exists(p);}return fs::exists(p,ec);}
inline uintmax_t Size(fs::path const& p,std::error_code& ec){if(!Logical(p))return fs::file_size(p,ec);if(auto v=Get(p)){ec.clear();return v->size;}ec=std::make_error_code(std::errc::no_such_file_or_directory);return uintmax_t(-1);}
// All appends serialized. Failed writes leave the previous committed entry intact.
// The next writer trims only the uncommitted tail, never existing offsets.
template<class Writer> bool Append(Key const& key,uint64_t len,Writer writer){
  std::lock_guard lock(writerLocks[std::hash<std::string>{}(key.file.string())%writerLocks.size()]);std::error_code ec;fs::create_directories(key.file.parent_path(),ec);if(ec)return false;
  auto idx=ReadIndex(key.file);if(!idx.readable)return false;
  if(fs::exists(key.file,ec)){if(ec)return false;auto actual=fs::file_size(key.file,ec);if(ec)return false;if(actual!=idx.end){fs::resize_file(key.file,idx.end,ec);if(ec)return false;}}
  std::ofstream out(key.file,std::ios::binary|std::ios::app);if(!out)return false;
  Write64(out,magic);Write64(out,key.name.size());Write64(out,len);out.write(key.name.data(),key.name.size());
  auto offset=Align(idx.end+24+key.name.size());for(auto i=idx.end+24+key.name.size();i<offset;++i)out.put('\0');
  if(len!=deleted&&!writer(out))return false;
  if(!out||static_cast<uint64_t>(out.tellp())!=offset+(len==deleted?0:len))return false;
  Write64(out,done);out.flush();bool const ok=out.good();
  {std::lock_guard indexLock(indexMutex);indexes.erase(key.file.string());}
  return ok;
}
inline uint64_t Fingerprint(View const& v){
  std::ifstream in(v.path,std::ios::binary);if(!in)return 0;in.seekg(static_cast<std::streamoff>(v.offset));
  std::array<char,65536> bytes{};uint64_t left=v.size,h=14695981039346656037ull;
  while(left){auto n=static_cast<std::streamsize>(std::min<uint64_t>(left,bytes.size()));if(!in.read(bytes.data(),n))return 0;for(std::streamsize i=0;i<n;++i){h^=static_cast<unsigned char>(bytes[i]);h*=1099511628211ull;}left-=n;}return h;
}
inline bool Copy(View const& v,std::ostream& out){
  std::ifstream in(v.path,std::ios::binary);if(!in)return false;in.seekg(static_cast<std::streamoff>(v.offset));
  std::array<char,65536> buf{};auto left=v.size;while(left){auto n=static_cast<std::streamsize>(std::min<uint64_t>(left,buf.size()));if(!in.read(buf.data(),n)||!out.write(buf.data(),n))return false;left-=n;}return true;
}
inline bool WriteText(fs::path const& p,std::string_view value){
  if(auto key=Logical(p))return Append(*key,value.size(),[&](auto& o){return bool(o.write(value.data(),value.size()));});
  std::ofstream out(p,std::ios::binary|std::ios::trunc);out.write(value.data(),value.size());out.close();return out.good();
}
inline std::istringstream ReadText(fs::path const& p){
  auto v=Get(p);if(!v||v->size>4*1024*1024){std::istringstream s;s.setstate(std::ios::failbit);return s;}
  std::ostringstream data;if(!Copy(*v,data)){std::istringstream s;s.setstate(std::ios::failbit);return s;}return std::istringstream(data.str());
}
inline bool Remove(fs::path const& p,std::error_code& ec){
  if(auto key=Logical(p)){ec.clear();if(!Exists(p))return false;if(Append(*key,deleted,[](auto&){return true;}))return true;ec=std::make_error_code(std::errc::io_error);return false;}return fs::remove(p,ec);
}
inline void Rename(fs::path const& from,fs::path const& to,std::error_code& ec){
  auto dest=Logical(to);if(!dest&&!Logical(from)){fs::rename(from,to,ec);return;}
  auto v=Get(from);if(!v){ec=std::make_error_code(std::errc::no_such_file_or_directory);return;}
  bool ok=false;if(dest)ok=Append(*dest,v->size,[&](auto& out){return Copy(*v,out);});
  else{std::ofstream out(to,std::ios::binary|std::ios::trunc);ok=Copy(*v,out);out.close();ok=ok&&out.good();}
  if(!ok){ec=std::make_error_code(std::errc::io_error);return;}Remove(from,ec);
}
}
