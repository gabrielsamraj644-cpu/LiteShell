#pragma once
#include <windows.h>
#include <mfapi.h>
#include <objbase.h>
#include <mutex>

inline std::mutex& MfLifecycleMutex() {
    static std::mutex mtx;
    return mtx;
}

inline int& MfRefCount() {
    static int count = 0;
    return count;
}

inline bool AcquireMF() {
    std::lock_guard<std::mutex> lk(MfLifecycleMutex());
    int& count = MfRefCount();
    if (count == 0) {
        if (FAILED(MFStartup(MF_VERSION))) return false;
    }
    ++count;
    return true;
}

inline void ReleaseMF() {
    std::lock_guard<std::mutex> lk(MfLifecycleMutex());
    int& count = MfRefCount();
    if (count <= 0) return;
    --count;
    if (count == 0) {
        MFShutdown();
        CoFreeUnusedLibrariesEx(0, 0);
        SetProcessWorkingSetSize(
            GetCurrentProcess(),
            static_cast<SIZE_T>(-1),
            static_cast<SIZE_T>(-1));
    }
}

inline void ForceShutdownMFIfNeeded() {
    std::lock_guard<std::mutex> lk(MfLifecycleMutex());
    int& count = MfRefCount();
    if (count > 0) {
        count = 0;
        MFShutdown();
        CoFreeUnusedLibrariesEx(0, 0);
    }
}
