#pragma once
#include <windows.h>
#include <mfapi.h>
#include <atomic>

inline std::atomic<bool>& MfStartedFlag() {
    static std::atomic<bool> started{ false };
    return started;
}

inline bool EnsureMFStarted() {
    auto& flag = MfStartedFlag();
    if (flag.load(std::memory_order_acquire)) return true;
    if (SUCCEEDED(MFStartup(MF_VERSION))) {
        flag.store(true, std::memory_order_release);
        return true;
    }
    return false;
}

inline void ShutdownMFIfStarted() {
    auto& flag = MfStartedFlag();
    if (flag.exchange(false, std::memory_order_acq_rel)) {
        MFShutdown();
    }
}
