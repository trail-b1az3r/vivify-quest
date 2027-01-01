#pragma once
#include <string_view>
namespace Vivify::GrabLifecycle {
// Use authored captures only for a complete audited capture contract.
// Do not override other shader families requiring a resolved capture.
constexpr bool AuthoredOnly(bool capture, bool converted) { return converted && capture; }
constexpr bool ReferenceProjection(bool verifiedProjection) { return verifiedProjection; }
constexpr bool RestoreSaved(bool present, bool owned, bool renderTexture, bool created, bool array, int slices) {
  return present && !owned && (!renderTexture || (created && array && slices == 2));
}
}
