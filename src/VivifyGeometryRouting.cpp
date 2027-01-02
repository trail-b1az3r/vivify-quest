#include "VivifyGeometryRouting.hpp"

#include <charconv>
#include <set>

namespace Vivify::GeometryRouting {
namespace {

struct Named {
  Route route;
  std::string_view name;
};
constexpr Named kRoutes[] = {
    {Route::Native, "native"},       {Route::CpuV3, "cpu-v3"},
    {Route::CpuV4, "cpu-v4"},        {Route::Kept, "kept"},
    {Route::SingleView, "single-view"}, {Route::PerspectiveEmpty, "perspective-empty"},
    {Route::Flat, "flat"},           {Route::FlatGated, "flat-gated"},
    {Route::Refused, "refused"},
};

std::string OneLine(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) out.push_back(static_cast<unsigned char>(c) < 0x20 ? ' ' : c);
  return out;
}

std::optional<std::string_view> Field(std::string_view line, std::string_view key) {
  // Fields are space separated; reason= is last and runs to the end.
  std::string const needle = " " + std::string(key) + "=";
  size_t at = line.find(needle);
  if (at == std::string_view::npos) return std::nullopt;
  size_t const begin = at + needle.size();
  if (key == "reason") return line.substr(begin);
  size_t end = line.find(' ', begin);
  return line.substr(begin, end == std::string_view::npos ? std::string_view::npos : end - begin);
}

}  // namespace

std::string_view Name(Route route) {
  for (auto const& named : kRoutes)
    if (named.route == route) return named.name;
  return "refused";
}

std::optional<Route> ParseRoute(std::string_view name) {
  for (auto const& named : kRoutes)
    if (named.name == name) return named.route;
  return std::nullopt;
}

std::string_view Name(RuntimeRoute route) {
  switch (route) {
    case RuntimeRoute::Native: return "native geometry";
    case RuntimeRoute::NativeLeftEyeOnly: return "native geometry (left eye only: no multiview geometry on this GPU)";
    case RuntimeRoute::Cpu: return "CPU-lowered";
    case RuntimeRoute::SeparateEye: return "Separate-Eye";
    case RuntimeRoute::Flat: return "flat";
    case RuntimeRoute::Other: return "other";
  }
  return "other";
}

std::string Tag(Decision const& decision) {
  std::string line(kTagPrefix);
  line += "route=" + std::string(Name(decision.route));
  line += " patch=v" + std::to_string(decision.patchVersion);
  line += " variant=" + (decision.variant.empty() ? std::string("-") : OneLine(decision.variant));
  // A variant string never has spaces; keep it that way so Field() works.
  for (size_t i = line.find(" variant=") + 9; i < line.size(); ++i)
    if (line[i] == ' ') line[i] = '_';
  line += " reason=" + (decision.reason.empty() ? std::string("-") : OneLine(decision.reason));
  line += "\n";
  return line;
}

std::vector<Decision> ParseTags(std::string_view source) {
  std::vector<Decision> decisions;
  size_t at = 0;
  while ((at = source.find(kTagPrefix, at)) != std::string_view::npos) {
    size_t end = source.find('\n', at);
    std::string_view line = source.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    at = end == std::string_view::npos ? source.size() : end + 1;
    // Fields begin after the prefix; keep one space before the first so
    // Field() finds it.
    std::string_view const fields = line.substr(kTagPrefix.size() - 1);
    auto route = Field(fields, "route");
    if (!route) continue;
    auto parsed = ParseRoute(*route);
    if (!parsed) continue;
    Decision decision;
    decision.route = *parsed;
    if (auto patch = Field(fields, "patch"); patch && patch->size() > 1 && (*patch)[0] == 'v') {
      int version = 0;
      auto const r = std::from_chars(patch->data() + 1, patch->data() + patch->size(), version);
      if (r.ec == std::errc()) decision.patchVersion = version;
    }
    if (auto variant = Field(fields, "variant"); variant && *variant != "-") decision.variant = std::string(*variant);
    if (auto reason = Field(fields, "reason"); reason && *reason != "-") decision.reason = std::string(*reason);
    decisions.push_back(std::move(decision));
  }
  return decisions;
}

RuntimeRoute Resolve(Route route, bool separateEye, bool nativeMultiviewGeometry) {
  switch (route) {
    case Route::CpuV3:
    case Route::CpuV4:
      return RuntimeRoute::Cpu;
    case Route::Native:
    case Route::Kept:
      if (separateEye) return RuntimeRoute::SeparateEye;
      return nativeMultiviewGeometry ? RuntimeRoute::Native : RuntimeRoute::NativeLeftEyeOnly;
    case Route::Flat:
    case Route::FlatGated:
      return RuntimeRoute::Flat;
    case Route::SingleView:
    case Route::PerspectiveEmpty:
    case Route::Refused:
      return RuntimeRoute::Other;
  }
  return RuntimeRoute::Other;
}

std::string Describe(Table const& table, bool separateEye, bool nativeMultiviewGeometry) {
  std::string out;
  for (auto const& [shader, decisions] : table) {
    // route -> (variants, reasons)
    std::map<Route, std::pair<int, std::set<std::string>>> byRoute;
    std::set<int> versions;
    for (auto const& decision : decisions) {
      auto& entry = byRoute[decision.route];
      entry.first++;
      if (!decision.reason.empty() && entry.second.size() < 3) entry.second.insert(decision.reason);
      versions.insert(decision.patchVersion);
    }
    for (auto const& [route, entry] : byRoute) {
      out += "  '" + shader + "': " + std::string(Name(route));
      if (route == Route::Kept || route == Route::Native || route == Route::CpuV3 || route == Route::CpuV4 ||
          route == Route::Flat || route == Route::FlatGated)
        out += " -> " + std::string(Name(Resolve(route, separateEye, nativeMultiviewGeometry)));
      out += ", " + std::to_string(entry.first) + " variant(s)";
      if (versions.size() == 1) out += ", patch v" + std::to_string(*versions.begin());
      bool first = true;
      for (auto const& reason : entry.second) {
        out += first ? "; " : " | ";
        out += reason;
        first = false;
      }
      out += "\n";
    }
  }
  return out;
}

PatchVersion ResolvePatchVersion(std::optional<int> storedVersion, std::optional<std::string> storedSource,
                                 int buildDefault) {
  int const fallback = buildDefault == kPatchV4 || buildDefault == kPatchV25 ? buildDefault : kPatchV3;
  PatchVersion result;
  bool const known = storedVersion && (*storedVersion == kPatchV3 || *storedVersion == kPatchV4);
  std::string const source = storedSource.value_or(std::string(kVersionSourceDefault));
  if (known && source == kVersionSourceUser) {
    result.version = *storedVersion;
    result.source = std::string(kVersionSourceUser);
  } else if (known && source == kVersionSourceWatchdog) {
    result.version = 3;
    result.source = std::string(kVersionSourceWatchdog);
  } else {
    result.version = fallback;
    result.source = std::string(kVersionSourceDefault);
  }
  result.rewrite = !storedVersion || *storedVersion != result.version || source != result.source;
  return result;
}

}  // namespace Vivify::GeometryRouting
