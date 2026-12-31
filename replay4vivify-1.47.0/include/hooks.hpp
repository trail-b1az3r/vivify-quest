#pragma once

#include <exception>

#include "beatsaber-hook/hooking.hpp"
#include "main.hpp"

class Hooks {
   private:
    static inline std::vector<void (*)()> installFuncs;

   public:
    static inline void AddInstallFunc(void (*installFunc)()) { installFuncs.push_back(installFunc); }

    static inline void Install() {
        logger.info("Installing hooks...");
        for (auto& func : installFuncs)
            func();
        logger.info("Installed all hooks!");
    }
};

#define AUTO_INSTALL_FUNCTION(name_)                                     \
    namespace {                                                          \
        struct Auto_Install_##name_ {                                    \
            static void Install();                                       \
            Auto_Install_##name_() { ::Hooks::AddInstallFunc(Install); } \
        };                                                               \
    }                                                                    \
    static Auto_Install_##name_ Auto_Install_Instance_##name_;           \
    void Auto_Install_##name_::Install()

// same as MAKE_HOOK_MATCH, but the hook is also installed by Hooks::Install
#define MAKE_AUTO_HOOK_MATCH(name_, mPtr, retval, ...)                                                                         \
    struct BS_HOOK_HIDDEN hook_##name_ {                                                                                       \
        static constexpr auto cast_test = []<typename T>() { return requires { static_cast<T>(mPtr); }; };                     \
        using func_t = retval (*)(__VA_ARGS__);                                                                                \
        using cast_t = ::i2c::detail::method_check<cast_test, func_t>::type;                                                   \
        static_assert(cast_test.operator()<cast_t>(), "Hook method signature does not match!");                                \
        static_assert(::i2c::detail::match_hookable<static_cast<cast_t>(mPtr)>, "Method cannot be hooked!");                   \
        __INTERNAL_HOOK_STRUCT(name_, ::i2c::metadata_getter<static_cast<cast_t>(mPtr)>::method_info(), retval, __VA_ARGS__)   \
    };                                                                                                                         \
    AUTO_INSTALL_FUNCTION(name_) { ::i2c::install_hook<hook_##name_>(logger); }                                                \
    retval hook_##name_::hook_m_##name_(__VA_ARGS__)

// Hooks a method that is found when the hook is installed, or an address
#define MAKE_AUTO_HOOK_FIND(name_, mInfo, retval, ...)                                                                                      \
    struct BS_HOOK_HIDDEN hook_##name_ {                                                                                                    \
        using func_t = retval (*)(__VA_ARGS__);                                                                                             \
        __INTERNAL_HOOK_STRUCT(name_, (MethodInfo const*) (mInfo), retval, __VA_ARGS__)                                                     \
    };                                                                                                                                      \
    AUTO_INSTALL_FUNCTION(name_) { ::i2c::install_hook<hook_##name_>(logger); }                                                             \
    retval hook_##name_::hook_m_##name_(__VA_ARGS__)
