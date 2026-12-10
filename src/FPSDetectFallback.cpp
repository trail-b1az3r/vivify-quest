// VivifyCompat: this game's beatsaber-hook headers (6 on 1.40.8, 9 on 1.45.3).
#include "VivifyCompat.hpp"
#include "paper2_scotland2/shared/logger.hpp"

#include "GlobalNamespace/MainFlowCoordinator.hpp"
#include "VRUIControls/VRInputModule.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>

// Forward-declare your config reset function if it lives in another file,
// OR include your ModConfig header here (e.g., #include "ModConfig.hpp"):
// extern void DisableHeavyVivifySettings();

namespace {
    constexpr auto WatchdogLogger = Paper::ConstLoggerContext("VivifyFPSWatchdog");

    std::atomic<int64_t> lastFrameTimeMs{0};
    std::atomic<bool> watchdogStarted{false};
    std::atomic<bool> isSafeToMonitor{false};

    int64_t getNowMs() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }

    void startWatchdogThread() {
        if (watchdogStarted.exchange(true)) return;
        lastFrameTimeMs.store(getNowMs(), std::memory_order_relaxed);

        std::thread([]() {
            constexpr int64_t MAX_FRAME_TIME_MS = 67;     // 1000ms / 15 FPS = ~66.7ms
            constexpr int64_t LAG_GRACE_PERIOD_MS = 2000; // Must stay <= 15 FPS for 2.0s straight
            int64_t continuousLagMs = 0;

            while (true) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));

                // Wait until Beat Saber has finished booting into the main menu
                if (!isSafeToMonitor.load(std::memory_order_relaxed)) {
                    lastFrameTimeMs.store(getNowMs(), std::memory_order_relaxed);
                    continuousLagMs = 0;
                    continue;
                }

                // Optional: Only monitor when a heavy setting is enabled:
                // if (!getModConfig().TriangleTessellation.GetValue()) {
                //     continuousLagMs = 0;
                //     continue;
                // }

                int64_t elapsedSinceFrame = getNowMs() - lastFrameTimeMs.load(std::memory_order_relaxed);

                if (elapsedSinceFrame >= MAX_FRAME_TIME_MS) {
                    continuousLagMs += 100;
                } else {
                    continuousLagMs = 0;
                }

                if (continuousLagMs >= LAG_GRACE_PERIOD_MS) {
                    WatchdogLogger.error("FPS dropped to <= 15 FPS for 2s! Disabling heavy settings and force-closing...");

                    // 1. Disable your heavy setting & save config BEFORE exiting:
                    // getModConfig().TriangleTessellation.SetValue(false);
                    // getModConfig().Save();

                    // 2. Force-kill the process cleanly so Quest returns to Home immediately
                    std::_Exit(1);
                }
            }
        }).detach();
    }
}

// Marks the game safe to monitor once the Main Menu finishes loading
MAKE_HOOK_MATCH(
    Watchdog_MainFlowCoordinator_DidActivate,
    &GlobalNamespace::MainFlowCoordinator::DidActivate,
    void,
    GlobalNamespace::MainFlowCoordinator* self,
    bool firstActivation,
    bool addedToHierarchy,
    bool screenSystemEnabling
) {
    Watchdog_MainFlowCoordinator_DidActivate(self, firstActivation, addedToHierarchy, screenSystemEnabling);
    isSafeToMonitor.store(true, std::memory_order_relaxed);
    startWatchdogThread();
}

// Ticks every frame in both menus and gameplay: the EventSystem calls the
// active input module's Process once per frame (VRInputModule has no Update).
MAKE_HOOK_MATCH(
    Watchdog_VRInputModule_Process,
    &VRUIControls::VRInputModule::Process,
    void,
    VRUIControls::VRInputModule* self
) {
    lastFrameTimeMs.store(getNowMs(), std::memory_order_relaxed);
    Watchdog_VRInputModule_Process(self);
}

// Call this from late_load() in main.cpp
void InstallFPSDetectFallbackHooks() {
    INSTALL_HOOK(WatchdogLogger, Watchdog_MainFlowCoordinator_DidActivate);
    INSTALL_HOOK(WatchdogLogger, Watchdog_VRInputModule_Process);
}
