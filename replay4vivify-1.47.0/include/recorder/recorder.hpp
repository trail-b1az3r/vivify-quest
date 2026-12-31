#pragma once

#include <string>

#include "UnityEngine/MonoBehaviour.hpp"
#include "Zenject/ILateTickable.hpp"
#include "custom-types/macros.hpp"

namespace Recorder {
    void Install();
    /// Where the recordings are, with a / at the end
    std::string Folder();
    inline constexpr auto Extension = ".bsrp";
}

DECLARE_CLASS_CODEGEN_INTERFACES(Recorder, RecorderTicker, UnityEngine::MonoBehaviour, Zenject::ILateTickable*) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, LateTick, &Zenject::ILateTickable::LateTick);
    DECLARE_DEFAULT_CTOR();
};
