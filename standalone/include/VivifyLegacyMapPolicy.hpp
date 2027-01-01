#pragma once
#include <string>
#include <string_view>
#include <algorithm>
#include <cctype>
#include <map>
namespace Vivify::LegacyMaps {
inline std::string FolderName(std::string_view path) {
  auto last = path.find_last_not_of("/\\");
  if (last == std::string_view::npos) return {};
  path = path.substr(0,last+1);
  auto slash = path.find_last_of("/\\");
  if (slash != std::string_view::npos) path.remove_prefix(slash+1);
  std::string result(path);
  for (auto& c:result) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return result;
}
inline std::string Key(std::string_view path) {
  auto last=path.find_last_not_of("/\\");
  if(last==std::string_view::npos)return {};
  path=path.substr(0,last+1);
  auto slash=path.find_last_of("/\\");
  if(slash!=std::string_view::npos)path.remove_prefix(slash+1);
  size_t end=0;while(end<path.size()&&std::isxdigit(static_cast<unsigned char>(path[end])))++end;
  bool const isKey=end>=4&&end<=8&&(end==path.size()||(path[end]==' '&&end+1<path.size()&&path[end+1]=='('));
  std::string result=isKey?"bs:":"folder:";
  auto part=isKey?path.substr(0,end):path;
  result.reserve(result.size()+part.size());
  for(char c:part)result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  return result;
}
inline bool Blocked(std::string_view) {
  return false;
}
inline bool GoldenHour(std::string_view path) {
  auto folder=FolderName(path);
  auto name=std::string_view(folder);
  if(Key(path).starts_with("bs:")) {
    auto open=name.find(" (");
    if(open==std::string_view::npos) return false;
    name.remove_prefix(open+2);
    auto close=name.find(')');
    if(close!=std::string_view::npos) name=name.substr(0,close);
  }
  return name=="golden hour" || name.starts_with("golden hour - ") || name.starts_with("golden hour (");
}
inline bool Default(std::string_view key, std::string_view path={}) {
  return key=="bs:50158" || key=="bs:45943" || key=="bs:4cf60" ||
    key=="folder:golden hour" || GoldenHour(path);
}
inline bool Included(std::string_view key, std::map<std::string,bool,std::less<>> const& overrides, std::string_view path={}) {
  if(key.empty() || Blocked(key)) return false;
  auto it=overrides.find(key);return it==overrides.end()?Default(key,path):it->second;
}
inline bool Enabled(bool master,std::string_view path,std::map<std::string,bool,std::less<>> const& overrides) {
  return master && Included(Key(path),overrides,path);
}
}
