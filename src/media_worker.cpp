#include "media_worker.h"
#include "worker_ipc.h"
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <oleauto.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <string>
#include <vector>

namespace {
constexpr UINT WM_ENGINE_EVENT = WM_APP + 70;
constexpr UINT_PTR TIMER_WATCHDOG = 1;

class WorkerNotify final : public IMFMediaEngineNotify {
public:
    WorkerNotify(HWND target, WPARAM slotTag) : m_target(target), m_tag(slotTag) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify)) {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++m_ref; }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP EventNotify(DWORD ev, DWORD_PTR, DWORD) override {
        if (ev == MF_MEDIA_ENGINE_EVENT_CANPLAY ||
            ev == MF_MEDIA_ENGINE_EVENT_PLAYING ||
            ev == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA) {
            PostMessageW(m_target, WM_ENGINE_EVENT, m_tag, static_cast<LPARAM>(ev));
        }
        return S_OK;
    }
private:
    std::atomic<ULONG> m_ref{ 1 };
    HWND m_target = nullptr;
    WPARAM m_tag = 0;
};

std::wstring PathToFileUrl(const std::wstring& path) {
    wchar_t urlBuf[MAX_PATH * 4]{};
    DWORD len = MAX_PATH * 4;
    if (SUCCEEDED(UrlCreateFromPathW(path.c_str(), urlBuf, &len, 0))) {
        return urlBuf;
    }
    return path;
}

bool CreateSharedVideoDevice(
    Microsoft::WRL::ComPtr<ID3D11Device>& d3d,
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager>& dxgi) {
    UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL fl{};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        nullptr, 0, D3D11_SDK_VERSION, d3d.GetAddressOf(), &fl, nullptr))) {
        return false;
    }
    Microsoft::WRL::ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(d3d.As(&mt))) mt->SetMultithreadProtected(TRUE);

    UINT token = 0;
    if (FAILED(MFCreateDXGIDeviceManager(&token, dxgi.GetAddressOf())) ||
        FAILED(dxgi->ResetDevice(d3d.Get(), token))) {
        return false;
    }
    return true;
}

bool CreateEngineForHwnd(
    HWND playbackHwnd,
    HWND notifyTarget,
    WPARAM slotTag,
    IMFDXGIDeviceManager* dxgi,
    const std::wstring& url,
    Microsoft::WRL::ComPtr<IMFMediaEngine>& outEngine) {
    Microsoft::WRL::ComPtr<IMFMediaEngineClassFactory> fac;
    if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(fac.GetAddressOf())))) return false;

    Microsoft::WRL::ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(attrs.GetAddressOf(), 3))) return false;
    auto* n = new WorkerNotify(notifyTarget, slotTag);
    attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, n);
    n->Release();
    attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, dxgi);
    attrs->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, reinterpret_cast<UINT64>(playbackHwnd));

    if (FAILED(fac->CreateInstance(0, attrs.Get(), outEngine.GetAddressOf()))) return false;
    outEngine->SetMuted(TRUE);
    outEngine->SetLoop(TRUE);
    outEngine->SetAutoPlay(TRUE);

    BSTR b = SysAllocString(url.c_str());
    HRESULT hr = outEngine->SetSource(b);
    SysFreeString(b);
    return SUCCEEDED(hr);
}

void UpdateBounds(IMFMediaEngine* engine, HWND hwnd) {
    if (!engine || !hwnd) return;
    Microsoft::WRL::ComPtr<IMFMediaEngineEx> ex;
    if (SUCCEEDED(engine->QueryInterface(IID_PPV_ARGS(ex.GetAddressOf())))) {
        RECT r{};
        GetClientRect(hwnd, &r);
        MFARGB blk{ 0, 0, 0, 255 };
        ex->UpdateVideoStream(nullptr, &r, &blk);
    }
}

// ============================================================================
// Mode 1: Notch Video Worker
// ============================================================================
struct NotchWorkerState {
    HWND ownerHwnd = nullptr;
    HWND vidHwnd = nullptr;
    int x = 0, y = 0, w = 176, h = 88, radius = 14;
    bool visible = true;
    bool sentReadyEvent = false;
    Microsoft::WRL::ComPtr<ID3D11Device> d3d;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> dxgi;
    Microsoft::WRL::ComPtr<IMFMediaEngine> engine;
};

NotchWorkerState* g_nw = nullptr;

LRESULT CALLBACK NotchWorkerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_nw) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WorkerIpc::WM_WORKER_RECT: {
        int nx = 0, ny = 0, nw = 0, nh = 0;
        WorkerIpc::UnpackPos(wp, nx, ny);
        WorkerIpc::UnpackSize(lp, nw, nh);
        bool resized = (nw != g_nw->w || nh != g_nw->h);
        g_nw->x = nx; g_nw->y = ny; g_nw->w = nw; g_nw->h = nh;
        if (resized && nw > 0 && nh > 0) {
            SetWindowRgn(hwnd, CreateRoundRectRgn(0, 0, nw, nh, g_nw->radius, g_nw->radius), TRUE);
        }
        UINT flags = SWP_NOACTIVATE | (g_nw->visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW);
        SetWindowPos(hwnd, HWND_TOPMOST, nx, ny, nw, nh, flags);
        UpdateBounds(g_nw->engine.Get(), hwnd);
        return 0;
    }
    case WorkerIpc::WM_WORKER_PLAY:
        g_nw->visible = true;
        SetWindowPos(hwnd, HWND_TOPMOST, g_nw->x, g_nw->y, g_nw->w, g_nw->h,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
        UpdateBounds(g_nw->engine.Get(), hwnd);
        if (g_nw->engine) g_nw->engine->Play();
        return 0;
    case WorkerIpc::WM_WORKER_PAUSE:
        g_nw->visible = false;
        ShowWindow(hwnd, SW_HIDE);
        if (g_nw->engine) g_nw->engine->Pause();
        return 0;
    case WorkerIpc::WM_WORKER_EXIT:
        PostQuitMessage(0);
        return 0;
    case WM_ENGINE_EVENT:
        if (lp == MF_MEDIA_ENGINE_EVENT_CANPLAY || lp == MF_MEDIA_ENGINE_EVENT_PLAYING) {
            UpdateBounds(g_nw->engine.Get(), hwnd);
            if (g_nw->visible && g_nw->engine) {
                SetWindowPos(hwnd, HWND_TOPMOST, g_nw->x, g_nw->y, g_nw->w, g_nw->h,
                    SWP_NOACTIVATE | SWP_SHOWWINDOW);
                g_nw->engine->Play();
            }
            if (!g_nw->sentReadyEvent && g_nw->ownerHwnd && IsWindow(g_nw->ownerHwnd)) {
                g_nw->sentReadyEvent = true;
                PostMessageW(g_nw->ownerHwnd, WorkerIpc::WM_WORKER_CANPLAY, 0, 0);
            }
        }
        return 0;
    case WM_TIMER:
        if (wp == TIMER_WATCHDOG && g_nw->ownerHwnd && !IsWindow(g_nw->ownerHwnd)) {
            PostQuitMessage(0);
        }
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

int RunNotchWorker(HINSTANCE inst, HWND ownerHwnd, const std::wstring& mediaPath,
                   int x, int y, int w, int h, int radius) {
    NotchWorkerState st;
    st.ownerHwnd = ownerHwnd;
    st.x = x; st.y = y; st.w = std::max(16, w); st.h = std::max(16, h);
    st.radius = std::max(4, radius);
    g_nw = &st;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = NotchWorkerProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellNotchVid";
    RegisterClassExW(&wc);

    st.vidHwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP,
        st.x, st.y, st.w, st.h, nullptr, nullptr, inst, nullptr);
    if (!st.vidHwnd) { g_nw = nullptr; return 1; }
    SetWindowRgn(st.vidHwnd, CreateRoundRectRgn(0, 0, st.w, st.h, st.radius, st.radius), TRUE);

    if (!CreateSharedVideoDevice(st.d3d, st.dxgi) ||
        !CreateEngineForHwnd(st.vidHwnd, st.vidHwnd, 0, st.dxgi.Get(), PathToFileUrl(mediaPath), st.engine)) {
        DestroyWindow(st.vidHwnd);
        g_nw = nullptr;
        return 1;
    }

    UpdateBounds(st.engine.Get(), st.vidHwnd);
    SetTimer(st.vidHwnd, TIMER_WATCHDOG, 1000, nullptr);
    if (ownerHwnd && IsWindow(ownerHwnd)) {
        PostMessageW(ownerHwnd, WorkerIpc::WM_WORKER_READY, reinterpret_cast<WPARAM>(st.vidHwnd), 0);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(st.vidHwnd, TIMER_WATCHDOG);
    if (st.engine) { st.engine->Shutdown(); st.engine.Reset(); }
    st.dxgi.Reset();
    st.d3d.Reset();
    DestroyWindow(st.vidHwnd);
    g_nw = nullptr;
    return 0;
}

// ============================================================================
// Mode 2: Multi-Monitor 4K Live Wallpaper Worker
// ============================================================================
struct DesktopHost {
    HWND parent = nullptr;
    HWND insertAfter = HWND_TOP;
};

BOOL CALLBACK FindWorkerProc(HWND top, LPARAM lp) {
    HWND defView = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView) {
        auto* host = reinterpret_cast<DesktopHost*>(lp);
        HWND worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
        if (worker) {
            host->parent = worker;
        } else {
            host->parent = top;
            host->insertAfter = defView;
        }
        return FALSE;
    }
    return TRUE;
}

DesktopHost ResolveDesktopHost() {
    DesktopHost host{};
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return host;
    DWORD_PTR res = 0;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &res);
    EnumWindows(FindWorkerProc, reinterpret_cast<LPARAM>(&host));
    if (!host.parent) {
        HWND inner = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
        host.parent = inner ? inner : progman;
    }
    return host;
}

struct MonitorSlot {
    HMONITOR hmon = nullptr;
    RECT rcScreen{};
    HWND hwnd = nullptr;
    bool autoPaused = false;
    Microsoft::WRL::ComPtr<IMFMediaEngine> engine;
};

struct WallpaperWorkerState {
    HINSTANCE inst = nullptr;
    HWND ownerHwnd = nullptr;
    DWORD ownerPid = 0;
    HWND ctrlHwnd = nullptr;
    std::wstring url;
    bool potatoMode = false;
    bool manualPause = false;
    Microsoft::WRL::ComPtr<ID3D11Device> d3d;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> dxgi;
    std::vector<MonitorSlot> slots;
};

WallpaperWorkerState* g_ww = nullptr;

BOOL CALLBACK EnumMonCollectProc(HMONITOR hmon, HDC, LPRECT, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<std::pair<HMONITOR, RECT>>*>(lp);
    MONITORINFO mi{ sizeof(mi) };
    if (GetMonitorInfoW(hmon, &mi)) {
        list->push_back({ hmon, mi.rcMonitor });
    }
    return TRUE;
}

void ClearWallpaperSlots(WallpaperWorkerState& st) {
    for (auto& s : st.slots) {
        if (s.engine) { s.engine->Shutdown(); s.engine.Reset(); }
        if (s.hwnd) { DestroyWindow(s.hwnd); s.hwnd = nullptr; }
    }
    st.slots.clear();
}

bool BuildWallpaperSlots(WallpaperWorkerState& st) {
    ClearWallpaperSlots(st);
    DesktopHost host = ResolveDesktopHost();
    if (!host.parent) return false;

    std::vector<std::pair<HMONITOR, RECT>> mons;
    EnumDisplayMonitors(nullptr, nullptr, EnumMonCollectProc, reinterpret_cast<LPARAM>(&mons));
    if (mons.empty()) {
        RECT r{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
        mons.push_back({ MonitorFromRect(&r, MONITOR_DEFAULTTOPRIMARY), r });
    }

    for (size_t i = 0; i < mons.size(); ++i) {
        MonitorSlot slot;
        slot.hmon = mons[i].first;
        slot.rcScreen = mons[i].second;

        RECT localRc = slot.rcScreen;
        MapWindowPoints(nullptr, host.parent, reinterpret_cast<LPPOINT>(&localRc), 2);
        int w = std::max(1, static_cast<int>(localRc.right - localRc.left));
        int h = std::max(1, static_cast<int>(localRc.bottom - localRc.top));

        slot.hwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            L"LiteShellWallpaper", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            localRc.left, localRc.top, w, h,
            host.parent, nullptr, st.inst, nullptr);
        if (!slot.hwnd) continue;

        SetWindowPos(slot.hwnd, host.insertAfter, localRc.left, localRc.top, w, h,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);

        if (CreateEngineForHwnd(slot.hwnd, st.ctrlHwnd, static_cast<WPARAM>(i),
                                st.dxgi.Get(), st.url, slot.engine)) {
            UpdateBounds(slot.engine.Get(), slot.hwnd);
            st.slots.push_back(std::move(slot));
        } else {
            DestroyWindow(slot.hwnd);
        }
    }
    return !st.slots.empty();
}

void CheckWallpaperAutoPause(WallpaperWorkerState& st) {
    if (st.manualPause) {
        for (auto& s : st.slots) {
            if (s.engine) s.engine->Pause();
        }
        return;
    }

    bool pauseAll = false;
    if (st.potatoMode) {
        SYSTEM_POWER_STATUS sps{};
        if (GetSystemPowerStatus(&sps) && sps.SystemStatusFlag == 1) pauseAll = true;
    }

    HMONITOR obscuredMon = nullptr;
    if (!pauseAll) {
        HWND fg = GetForegroundWindow();
        if (fg && IsWindowVisible(fg)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            if (pid != GetCurrentProcessId() && pid != st.ownerPid) {
                wchar_t cls[64]{};
                GetClassNameW(fg, cls, 64);
                bool isShell = (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
                                wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0);
                if (!isShell) {
                    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{ sizeof(mi) };
                    bool covers = IsZoomed(fg) != FALSE;
                    if (!covers && GetMonitorInfoW(mon, &mi)) {
                        RECT r{};
                        GetWindowRect(fg, &r);
                        int mw = mi.rcMonitor.right - mi.rcMonitor.left;
                        int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
                        covers = (r.right - r.left) >= (mw - 8) && (r.bottom - r.top) >= (mh - 8);
                    }
                    if (covers) obscuredMon = mon;
                }
            }
        }
    }

    for (auto& s : st.slots) {
        if (!s.engine) continue;
        bool needPause = pauseAll || (obscuredMon != nullptr && s.hmon == obscuredMon);
        if (needPause && !s.autoPaused) {
            s.engine->Pause();
            s.autoPaused = true;
        } else if (!needPause && s.autoPaused) {
            s.engine->Play();
            s.autoPaused = false;
        }
    }
}

LRESULT CALLBACK WallpaperWorkerCtrlProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_ww) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WorkerIpc::WM_WORKER_PAUSE:
        g_ww->manualPause = (wp != 0);
        if (g_ww->manualPause) {
            for (auto& s : g_ww->slots) {
                if (s.engine) s.engine->Pause();
            }
        } else {
            for (auto& s : g_ww->slots) {
                if (s.engine && !s.autoPaused) s.engine->Play();
            }
            CheckWallpaperAutoPause(*g_ww);
        }
        return 0;
    case WorkerIpc::WM_WORKER_POTATO:
        g_ww->potatoMode = (wp != 0);
        CheckWallpaperAutoPause(*g_ww);
        return 0;
    case WorkerIpc::WM_WORKER_EXIT:
        PostQuitMessage(0);
        return 0;
    case WM_DISPLAYCHANGE:
        BuildWallpaperSlots(*g_ww);
        CheckWallpaperAutoPause(*g_ww);
        return 0;
    case WM_ENGINE_EVENT:
        if (lp == MF_MEDIA_ENGINE_EVENT_CANPLAY || lp == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA) {
            size_t idx = static_cast<size_t>(wp);
            if (idx < g_ww->slots.size()) {
                auto& s = g_ww->slots[idx];
                UpdateBounds(s.engine.Get(), s.hwnd);
                if (!g_ww->manualPause && !s.autoPaused && s.engine) {
                    s.engine->Play();
                }
            }
        }
        return 0;
    case WM_TIMER:
        if (wp == TIMER_WATCHDOG) {
            if (g_ww->ownerHwnd && !IsWindow(g_ww->ownerHwnd)) {
                PostQuitMessage(0);
                return 0;
            }
            CheckWallpaperAutoPause(*g_ww);
        }
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

int RunWallpaperWorker(HINSTANCE inst, HWND ownerHwnd, const std::wstring& mediaPath, bool potatoMode) {
    WallpaperWorkerState st;
    st.inst = inst;
    st.ownerHwnd = ownerHwnd;
    if (ownerHwnd) GetWindowThreadProcessId(ownerHwnd, &st.ownerPid);
    st.url = PathToFileUrl(mediaPath);
    st.potatoMode = potatoMode;
    g_ww = &st;

    WNDCLASSEXW wcHost{ sizeof(wcHost) };
    wcHost.lpfnWndProc = DefWindowProcW;
    wcHost.hInstance = inst;
    wcHost.lpszClassName = L"LiteShellWallpaper";
    RegisterClassExW(&wcHost);

    WNDCLASSEXW wcCtrl{ sizeof(wcCtrl) };
    wcCtrl.lpfnWndProc = WallpaperWorkerCtrlProc;
    wcCtrl.hInstance = inst;
    wcCtrl.lpszClassName = L"LiteShellWpWorker";
    RegisterClassExW(&wcCtrl);

    // Hidden top-level WS_POPUP so WM_DISPLAYCHANGE broadcasts arrive
    st.ctrlHwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wcCtrl.lpszClassName, L"",
        WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!st.ctrlHwnd) { g_ww = nullptr; return 1; }

    if (!CreateSharedVideoDevice(st.d3d, st.dxgi) || !BuildWallpaperSlots(st)) {
        ClearWallpaperSlots(st);
        DestroyWindow(st.ctrlHwnd);
        g_ww = nullptr;
        return 1;
    }

    SetTimer(st.ctrlHwnd, TIMER_WATCHDOG, 1000, nullptr);
    if (ownerHwnd && IsWindow(ownerHwnd)) {
        PostMessageW(ownerHwnd, WorkerIpc::WM_WORKER_READY, reinterpret_cast<WPARAM>(st.ctrlHwnd), 0);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(st.ctrlHwnd, TIMER_WATCHDOG);
    ClearWallpaperSlots(st);
    st.dxgi.Reset();
    st.d3d.Reset();
    DestroyWindow(st.ctrlHwnd);
    g_ww = nullptr;
    return 0;
}
} // namespace

int RunMediaWorker(HINSTANCE inst) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;

    std::wstring mode, mediaPath;
    HWND ownerHwnd = nullptr;
    int x = 0, y = 0, w = 176, h = 88, radius = 14;
    bool potato = false;

    for (int i = 1; i + 1 < argc; ++i) {
        if (wcscmp(argv[i], L"--mode") == 0) mode = argv[++i];
        else if (wcscmp(argv[i], L"--media") == 0) mediaPath = argv[++i];
        else if (wcscmp(argv[i], L"--owner") == 0) {
            ownerHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(_wcstoui64(argv[++i], nullptr, 16)));
        } else if (wcscmp(argv[i], L"--x") == 0) x = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--y") == 0) y = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--w") == 0) w = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--h") == 0) h = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--radius") == 0) radius = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--potato") == 0) potato = (_wtoi(argv[++i]) != 0);
    }
    LocalFree(argv);

    if (mediaPath.empty()) return 1;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(MFStartup(MF_VERSION))) {
        CoUninitialize();
        return 1;
    }

    int rc = 0;
    if (mode == L"notch") {
        rc = RunNotchWorker(inst, ownerHwnd, mediaPath, x, y, w, h, radius);
    } else if (mode == L"wallpaper") {
        rc = RunWallpaperWorker(inst, ownerHwnd, mediaPath, potato);
    }

    MFShutdown();
    CoUninitialize();
    return rc;
}
