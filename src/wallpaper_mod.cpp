#include "wallpaper_mod.h"
#include "worker_ipc.h"
#include <iomanip>
#include <sstream>

namespace {
WallpaperMod* g_wp = nullptr;
} // namespace

bool WallpaperMod::Start(HINSTANCE inst, const std::wstring& videoPath, bool potatoMode) {
    g_wp = this;
    m_inst = inst;
    m_potatoMode = potatoMode;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = CtrlProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellWpCtrl";
    RegisterClassExW(&wc);

    m_ctrlHwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
        HWND_MESSAGE, nullptr, inst, nullptr);
    if (!m_ctrlHwnd) return false;

    if (!videoPath.empty()) {
        return SetVideo(videoPath);
    }
    return true;
}

bool WallpaperMod::SetVideo(const std::wstring& videoPath) {
    if (videoPath.empty() || GetFileAttributesW(videoPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    Clear();
    m_videoPath = videoPath;
    m_manualPause = false;

    std::wostringstream args;
    args << L"--mode wallpaper"
         << L" --owner " << std::hex << reinterpret_cast<uintptr_t>(m_ctrlHwnd) << std::dec
         << L" --potato " << (m_potatoMode ? 1 : 0)
         << L" --media \"" << videoPath << L"\"";

    m_workerProc = WorkerIpc::SpawnMediaWorker(args.str());
    return m_workerProc != nullptr;
}

void WallpaperMod::Clear() {
    m_videoPath.clear();
    m_manualPause = false;
    WorkerIpc::StopMediaWorker(m_workerProc, m_workerHwnd);
}

void WallpaperMod::ToggleManualPause() {
    if (!WorkerIpc::IsWorkerAlive(m_workerProc)) return;
    m_manualPause = !m_manualPause;
    if (m_workerHwnd && IsWindow(m_workerHwnd)) {
        PostMessageW(m_workerHwnd, WorkerIpc::WM_WORKER_PAUSE, m_manualPause ? 1 : 0, 0);
    }
}

void WallpaperMod::SetPotatoMode(bool potato) {
    m_potatoMode = potato;
    if (m_workerHwnd && IsWindow(m_workerHwnd)) {
        PostMessageW(m_workerHwnd, WorkerIpc::WM_WORKER_POTATO, m_potatoMode ? 1 : 0, 0);
    }
}

double WallpaperMod::GetWorkerRamMB() const {
    return WorkerIpc::GetProcessWorkingSetMB(m_workerProc);
}

void WallpaperMod::Shutdown() {
    Clear();
    if (m_ctrlHwnd) {
        DestroyWindow(m_ctrlHwnd);
        m_ctrlHwnd = nullptr;
    }
    g_wp = nullptr;
}

LRESULT CALLBACK WallpaperMod::CtrlProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_wp) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WorkerIpc::WM_WORKER_READY) {
        if (!WorkerIpc::IsWorkerAlive(g_wp->m_workerProc)) return 0;
        g_wp->m_workerHwnd = reinterpret_cast<HWND>(wp);
        if (g_wp->m_workerHwnd && IsWindow(g_wp->m_workerHwnd)) {
            PostMessageW(g_wp->m_workerHwnd, WorkerIpc::WM_WORKER_POTATO, g_wp->m_potatoMode ? 1 : 0, 0);
            if (g_wp->m_manualPause) {
                PostMessageW(g_wp->m_workerHwnd, WorkerIpc::WM_WORKER_PAUSE, 1, 0);
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
