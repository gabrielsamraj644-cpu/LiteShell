#pragma once
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <string>

namespace WorkerIpc {
constexpr UINT WM_WORKER_READY   = WM_APP + 60; // wParam = (WPARAM)workerHwnd
constexpr UINT WM_WORKER_CANPLAY = WM_APP + 61; // playback ready
constexpr UINT WM_WORKER_RECT    = WM_APP + 62; // wParam = PackPos(x,y), lParam = PackSize(w,h)
constexpr UINT WM_WORKER_PLAY    = WM_APP + 63; // notch: show+play
constexpr UINT WM_WORKER_PAUSE   = WM_APP + 64; // notch: hide+pause; wallpaper: wParam=1 pause, 0 resume
constexpr UINT WM_WORKER_POTATO  = WM_APP + 65; // wallpaper: wParam=1 potato on, 0 off
constexpr UINT WM_WORKER_EXIT    = WM_APP + 66; // graceful exit

inline WPARAM PackPos(int x, int y) {
    uint32_t ux = static_cast<uint16_t>(static_cast<int16_t>(x));
    uint32_t uy = static_cast<uint16_t>(static_cast<int16_t>(y));
    return static_cast<WPARAM>(ux | (uy << 16));
}

inline void UnpackPos(WPARAM wp, int& x, int& y) {
    uint32_t v = static_cast<uint32_t>(wp);
    x = static_cast<int16_t>(v & 0xFFFFu);
    y = static_cast<int16_t>((v >> 16) & 0xFFFFu);
}

inline LPARAM PackSize(int w, int h) {
    uint32_t uw = static_cast<uint16_t>(w < 0 ? 0 : w);
    uint32_t uh = static_cast<uint16_t>(h < 0 ? 0 : h);
    return static_cast<LPARAM>(uw | (uh << 16));
}

inline void UnpackSize(LPARAM lp, int& w, int& h) {
    uint32_t v = static_cast<uint32_t>(lp);
    w = static_cast<uint16_t>(v & 0xFFFFu);
    h = static_cast<uint16_t>((v >> 16) & 0xFFFFu);
}

inline HANDLE GetSharedWorkerJob() {
    static HANDLE job = []() -> HANDLE {
        HANDLE h = CreateJobObjectW(nullptr, nullptr);
        if (h) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(h, JobObjectExtendedLimitInformation, &info, sizeof(info));
        }
        return h;
    }();
    return job;
}

inline HANDLE SpawnMediaWorker(const std::wstring& args) {
    wchar_t exe[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0) return nullptr;

    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --media-worker " + args;
    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE,
                        0, nullptr, nullptr, &si, &pi)) {
        return nullptr;
    }
    if (HANDLE job = GetSharedWorkerJob()) {
        AssignProcessToJobObject(job, pi.hProcess);
    }
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

inline bool IsWorkerAlive(HANDLE proc) {
    return proc && WaitForSingleObject(proc, 0) == WAIT_TIMEOUT;
}

inline double GetProcessWorkingSetMB(HANDLE proc) {
    if (!IsWorkerAlive(proc)) return 0.0;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(proc, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
    return 0.0;
}

inline void StopMediaWorker(HANDLE& proc, HWND& workerHwnd, DWORD timeoutMs = 1500) {
    if (workerHwnd && IsWindow(workerHwnd)) {
        PostMessageW(workerHwnd, WM_WORKER_EXIT, 0, 0);
    }
    workerHwnd = nullptr;
    if (proc) {
        if (WaitForSingleObject(proc, timeoutMs) == WAIT_TIMEOUT) {
            TerminateProcess(proc, 0);
            WaitForSingleObject(proc, 500);
        }
        CloseHandle(proc);
        proc = nullptr;
    }
}
} // namespace WorkerIpc
