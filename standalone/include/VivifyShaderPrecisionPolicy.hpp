#pragma once

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Detect shader inputs whose precision was reduced in a native Android build
// but retained in the translated Windows donor. This is intentionally based on
// material-facing brightness/emission controls paired with sampled textures;
// ordinary mediump math in a shader is not enough to trigger a bundle fallback.
namespace Vivify::ShaderPrecisionPolicy {

struct Profile {
  std::set<std::string> lowPrecisionScalars;
  std::set<std::string> highPrecisionScalars;
  std::set<std::string> lowPrecisionSamplers;
  std::set<std::string> highPrecisionSamplers;
};

inline bool IsCriticalScalar(std::string_view name) {
  static constexpr std::string_view names[] = {
      "_MainBrightness", "_GlitterBrightness", "_EmissionStrength",
      "_EmissionPower", "_BloomIntensity", "_Exposure"};
  return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

inline bool IsCriticalSampler(std::string_view name) {
  static constexpr std::string_view names[] = {
      "_MainTex", "_BaseMap", "_BaseColorMap", "_EmissionMap", "_BloomPrePassTexture"};
  return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

inline std::string_view Trim(std::string_view value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.remove_prefix(1);
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.remove_suffix(1);
  return value;
}

inline bool StartsWithWord(std::string_view value, std::string_view word) {
  return value.size() >= word.size() && value.substr(0, word.size()) == word &&
      (value.size() == word.size() || std::isspace(static_cast<unsigned char>(value[word.size()])));
}

inline void Merge(Profile& into, Profile const& from) {
  into.lowPrecisionScalars.insert(from.lowPrecisionScalars.begin(), from.lowPrecisionScalars.end());
  into.highPrecisionScalars.insert(from.highPrecisionScalars.begin(), from.highPrecisionScalars.end());
  into.lowPrecisionSamplers.insert(from.lowPrecisionSamplers.begin(), from.lowPrecisionSamplers.end());
  into.highPrecisionSamplers.insert(from.highPrecisionSamplers.begin(), from.highPrecisionSamplers.end());
}

inline Profile AnalyzeGlsl(std::string_view source) {
  Profile result;
  bool defaultHighFloat = source.find("precision highp float") != std::string_view::npos;
  bool defaultHighSampler = source.find("precision highp sampler") != std::string_view::npos;

  size_t lineStart = 0;
  while (lineStart < source.size()) {
    size_t lineEnd = source.find('\n', lineStart);
    if (lineEnd == std::string_view::npos) lineEnd = source.size();
    std::string_view line = source.substr(lineStart, lineEnd - lineStart);
    lineStart = lineEnd + (lineEnd < source.size() ? 1 : 0);

    size_t uniformAt = line.find("uniform");
    if (uniformAt == std::string_view::npos) continue;
    if (uniformAt > 0 && (std::isalnum(static_cast<unsigned char>(line[uniformAt - 1])) || line[uniformAt - 1] == '_')) continue;
    line = Trim(line.substr(uniformAt + 7));
    if (line.empty()) continue;

    // Unity's Android serializer has emitted both `uniform .mediump float`
    // and `uniform .float`; accept the optional leading dot.
    if (line.front() == '.') line.remove_prefix(1);
    line = Trim(line);

    enum class Precision { Unspecified, Low, Medium, High };
    Precision precision = Precision::Unspecified;
    if (StartsWithWord(line, "lowp")) { precision = Precision::Low; line = Trim(line.substr(4)); }
    else if (StartsWithWord(line, "mediump")) { precision = Precision::Medium; line = Trim(line.substr(7)); }
    else if (StartsWithWord(line, "highp")) { precision = Precision::High; line = Trim(line.substr(5)); }

    if (!line.empty() && line.front() == '.') line.remove_prefix(1);
    line = Trim(line);
    size_t typeEnd = line.find_first_of(" \t\r;");
    if (typeEnd == std::string_view::npos) continue;
    std::string_view type = line.substr(0, typeEnd);
    std::string_view declaration = Trim(line.substr(typeEnd));
    if (declaration.empty()) continue;
    size_t nameEnd = declaration.find_first_of("[; \t\r");
    if (nameEnd == std::string_view::npos) nameEnd = declaration.size();
    std::string_view name = declaration.substr(0, nameEnd);
    if (name.empty() || !name.starts_with('_')) continue;

    bool const sampler = type.starts_with("sampler");
    bool const numeric = type == "float" || type == "vec2" || type == "vec3" || type == "vec4" ||
                         type == "mat2" || type == "mat3" || type == "mat4";
    if ((!sampler || !IsCriticalSampler(name)) && (!numeric || !IsCriticalScalar(name))) continue;

    bool low = precision == Precision::Low || precision == Precision::Medium;
    bool high = precision == Precision::High ||
        (precision == Precision::Unspecified && (sampler ? defaultHighSampler : defaultHighFloat));
    if (sampler) {
      if (low) result.lowPrecisionSamplers.emplace(name);
      if (high) result.highPrecisionSamplers.emplace(name);
    } else {
      if (low) result.lowPrecisionScalars.emplace(name);
      if (high) result.highPrecisionScalars.emplace(name);
    }
  }
  return result;
}

inline bool HasPotentialRegression(Profile const& native) {
  return !native.lowPrecisionScalars.empty() && !native.lowPrecisionSamplers.empty();
}

struct Mismatch {
  std::string shaderName;
  std::set<std::string> scalarUniforms;
  std::set<std::string> samplers;
};

inline std::vector<Mismatch> Compare(
    std::map<std::string, Profile> const& native,
    std::map<std::string, Profile> const& translated) {
  std::vector<Mismatch> result;
  for (auto const& [shaderName, nativeProfile] : native) {
    auto donorIt = translated.find(shaderName);
    if (donorIt == translated.end()) continue;
    auto const& donorProfile = donorIt->second;
    Mismatch mismatch;
    mismatch.shaderName = shaderName;
    for (auto const& name : nativeProfile.lowPrecisionScalars)
      if (donorProfile.highPrecisionScalars.contains(name)) mismatch.scalarUniforms.insert(name);
    for (auto const& name : nativeProfile.lowPrecisionSamplers)
      if (donorProfile.highPrecisionSamplers.contains(name)) mismatch.samplers.insert(name);
    if (!mismatch.scalarUniforms.empty() && !mismatch.samplers.empty()) result.push_back(std::move(mismatch));
  }
  return result;
}

} // namespace Vivify::ShaderPrecisionPolicy
