#pragma once
// beatsaber-hook INSTALL_HOOK requires a logger-shaped object. No state,
// formatting, output or allocation. Not a new logging system.
struct VivifySilentHook {
  template<class... T> constexpr void info(T&&...) const noexcept {}
  template<class... T> constexpr void debug(T&&...) const noexcept {}
  template<class... T> constexpr void warn(T&&...) const noexcept {}
  template<class... T> constexpr void error(T&&...) const noexcept {}
  template<class... T> constexpr void critical(T&&...) const noexcept {}
};
inline constexpr VivifySilentHook kVivifySilentHook{};
