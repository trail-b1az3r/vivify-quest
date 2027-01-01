#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>
namespace Vivify::PersonalNoteVariants {
// Parent-local visual bounds only: never resize the note controller or collider.
struct HeightFit { float scale; float offset; };
// GameplayType and ScoringType are independent. In particular a head can
// share a normal-note visual controller; do not rely on controller class.
inline constexpr bool IsChainHead(int gameplay,int scoring) {
  return gameplay==2 || (gameplay==0 && (scoring==4 || scoring==7));
}
inline constexpr bool IsChainLink(int gameplay,int scoring) {
  return gameplay==3 || (gameplay==0 && (scoring==5 || scoring==8));
}
inline constexpr bool WantsStockCircle(bool dot,bool link,bool normalDirectionalDonor,bool separateMarker,bool explicitlyArrowless) {
  // An authored AnyDirectionObject already supplies its own dot. For chain
  // links use the stock circle only when the donor marker can be removed or
  // the user has explicitly selected a markerless directional kit.
  return (dot && normalDirectionalDonor) || (link && (separateMarker || (normalDirectionalDonor && explicitlyArrowless)));
}
inline std::optional<HeightFit> FitHeight(float stockMin, float stockMax, float bodyMin, float bodyMax) {
  float stock=stockMax-stockMin, body=bodyMax-bodyMin;
  if (!std::isfinite(stock) || !std::isfinite(body) || stock<=.0001f || body<=.0001f) return std::nullopt;
  float ratio=std::min(1.f,stock/body);
  if (!std::isfinite(ratio) || ratio<.01f) return std::nullopt;
  // Already sized correctly (or smaller): don't move the authored model.
  if (ratio>=.9999f) return HeightFit{1.f,0.f};
  float offset=(stockMin+stockMax)*.5f-(bodyMin+bodyMax)*.5f*ratio;
  if (!std::isfinite(offset)) return std::nullopt;
  return HeightFit{ratio,offset};
}
// Compare physical aspect ratios along the note's own axes. Parent scale
// matters: a chain can already be compressed by its game-owned transform.
// Never enlarge a donor; if its aspect is untrustworthy, keep stock instead.
inline std::optional<HeightFit> FitChainHeight(bool head,float stockMin,float stockMax,float stockWidth,
                                              float bodyMin,float bodyMax,float bodyWidth,
                                              float axisX,float axisY) {
  float stock=stockMax-stockMin, body=bodyMax-bodyMin;
  if(!std::isfinite(stock)||!std::isfinite(body)||!std::isfinite(stockWidth)||!std::isfinite(bodyWidth)||
     !std::isfinite(axisX)||!std::isfinite(axisY)||stockWidth<=.0001f||bodyWidth<=.0001f||body<=.0001f||
     axisX<=.0001f||axisY<=.0001f)return std::nullopt;
  float aspect=stock*axisY/(stockWidth*axisX);
  float low=head?.40f:.14f, high=head?.60f:.38f, fallback=head?.55f:.24f;
  float targetAspect=(aspect>=low&&aspect<=high)?aspect:fallback;
  if(head)targetAspect=std::min(targetAspect,.60f);
  float currentAspect=body*axisY/(bodyWidth*axisX);
  // Already very thin models should not be squashed further or inflated.
  if(!std::isfinite(currentAspect)||currentAspect<low*.65f||currentAspect>3.f)return std::nullopt;
  float ratio=std::min(1.f,targetAspect/currentAspect);
  if(!std::isfinite(ratio)||ratio<.08f)return std::nullopt;
  if(ratio>=.9999f)return HeightFit{1.f,0.f};
  // Compress about the model's own center, never drag it toward a guessed
  // stock mesh center. Stock cues and colliders stay outside this wrapper.
  float offset=(bodyMin+bodyMax)*.5f*(1.f-ratio);
  if(!std::isfinite(offset))return std::nullopt;
  return HeightFit{ratio,offset};
}
struct Query { std::string_view object; bool dot; };
inline constexpr std::array<Query,3> Fallbacks(std::string_view object, bool dot) {
  if (object=="burstSliderElements") return {{{"colorNotes",true},{"colorNotes",false},{"",false}}};
  if (object=="burstSliders") return {{{"colorNotes",false},{"",false},{"",false}}};
  if (object=="colorNotes" && dot) return {{{"colorNotes",false},{"",false},{"",false}}};
  return {{{"",false},{"",false},{"",false}}};
}
}
