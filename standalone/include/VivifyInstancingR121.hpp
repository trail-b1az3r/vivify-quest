#pragma once
namespace Vivify::InstancingR121 {
// Ordinary and procedural instancing use audited converter eligibility.
// Always on; no gameplay marker or filesystem query.
inline constexpr bool Enabled() noexcept { return true; }
}
