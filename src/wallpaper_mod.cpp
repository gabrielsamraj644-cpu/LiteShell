#include "wallpaper_mod.h"
#include "mf_init.h"
#include <d3d10.h>
#include <shlwapi.h>
#include <oleauto.h>
#include <atomic>
#include <cwchar>

namespace {
constexpr UINT WM_APP_CANPLAY = WM_APP + 30;
constexpr UINT_PTR PAUSE_TIMER = 1;
WallpaperMod* g_wp = nullptr;

class MediaNotify final : public IMFMediaEngineNotify {
public:
    explicit MediaNotify(HWND target) : m_target(target) {}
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
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR, DWORD) override {
        if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY || event == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA) {
            PostMessageW(m_target, WM_APP_CANPLAY, 0, 0);
        }
        return S_OK;
    }
private:
    std::atomic<ULONG> m_ref{ 1 };
    HWND m_target = nullptr;
};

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
} // namespace

bool WallpaperMod::Start(HINSTANCE inst, const std::wstring& videoPath, bool potatoMode) {
    g_wp = this;
    m_inst = inst;
    m_potatoMode = potatoMode;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellWallpaper";
    RegisterClassExW(&wc);

    if (!videoPath.empty()) {
        return SetVideo(videoPath);
    }
    return true;
}

bool WallpaperMod::EnsureHostWindow() {
    if (m_hwnd && IsWindow(m_hwnd)) return true;
    DesktopHost host = ResolveDesktopHost();
    if (!host.parent) return false;

    int w = GetSystemMetrics(SM_CXSCREEN);
    int h = GetSystemMetrics(SM_CYSCREEN);
    m_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"LiteShellWallpaper", L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        0, 0, w, h, host.parent, nullptr, m_inst, nullptr);
    if (!m_hwnd) return false;

    SetWindowPos(m_hwnd, host.insertAfter, 0, 0, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(m_hwnd, PAUSE_TIMER, 1000, nullptr);
    return true;
}

void WallpaperMod::ReleaseEngine() {
    if (m_engine) {
        m_engine->Shutdown();
        m_engine.Reset();
    }
    m_dxgiMgr.Reset();
    m_d3dDevice.Reset();
    if (m_mfAcquired) {
        m_mfAcquired = false;
        ReleaseMF();
    }
}

bool WallpaperMod::InitEngine() {
    if (m_engine) return true;
    if (!AcquireMF()) return false;
    m_mfAcquired = true;

    UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL fl{};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        nullptr, 0, D3D11_SDK_VERSION, m_d3dDevice.GetAddressOf(), &fl, nullptr))) {
        ReleaseEngine();
        return false;
    }
    Microsoft::WRL::ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(m_d3dDevice.As(&mt))) mt->SetMultithreadProtected(TRUE);

    UINT resetToken = 0;
    if (FAILED(MFCreateDXGIDeviceManager(&resetToken, m_dxgiMgr.GetAddressOf())) ||
        FAILED(m_dxgiMgr->ResetDevice(m_d3dDevice.Get(), resetToken))) {
        ReleaseEngine();
        return false;
    }

    Microsoft::WRL::ComPtr<IMFMediaEngineClassFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())))) {
        ReleaseEngine();
        return false;
    }

    Microsoft::WRL::ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(attrs.GetAddressOf(), 3))) {
        ReleaseEngine();
        return false;
    }

    auto* notify = new MediaNotify(m_hwnd);
    attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify);
    notify->Release();
    attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, m_dxgiMgr.Get());
    attrs->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, reinterpret_cast<UINT64>(m_hwnd));

    if (FAILED(factory->CreateInstance(0, attrs.Get(), m_engine.GetAddressOf()))) {
        ReleaseEngine();
        return false;
    }
    m_engine->SetMuted(TRUE);
    m_engine->SetLoop(TRUE);
    m_engine->SetAutoPlay(TRUE);
    return true;
}

bool WallpaperMod::SetVideo(const std::wstring& videoPath) {
    if (videoPath.empty() || GetFileAttributesW(videoPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    m_videoPath = videoPath;
    m_manualPause = false;
    m_autoPaused = false;
    if (!EnsureHostWindow() || !InitEngine()) return false;

    wchar_t urlBuf[MAX_PATH * 4]{};
    DWORD len = MAX_PATH * 4;
    if (FAILED(UrlCreateFromPathW(videoPath.c_str(), urlBuf, &len, 0))) {
        wcscpy_s(urlBuf, videoPath.c_str());
    }
    BSTR bstr = SysAllocString(urlBuf);
    HRESULT hr = m_engine->SetSource(bstr);
    SysFreeString(bstr);
    UpdateVideoBounds();
    return SUCCEEDED(hr);
}

void WallpaperMod::Clear() {
    m_videoPath.clear();
    m_manualPause = false;
    m_autoPaused = false;
    if (m_hwnd) {
        KillTimer(m_hwnd, PAUSE_TIMER);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    ReleaseEngine();
}

void WallpaperMod::ToggleManualPause() {
    if (!m_engine) return;
    m_manualPause = !m_manualPause;
    if (m_manualPause) m_engine->Pause();
    else if (!m_autoPaused) m_engine->Play();
}

void WallpaperMod::SetPotatoMode(bool potato) {
    m_potatoMode = potato;
    CheckAutoPause();
}

void WallpaperMod::UpdateVideoBounds() {
    if (!m_engine || !m_hwnd) return;
    Microsoft::WRL::ComPtr<IMFMediaEngineEx> ex;
    if (SUCCEEDED(m_engine.As(&ex))) {
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        MFARGB black{ 0, 0, 0, 255 };
        ex->UpdateVideoStream(nullptr, &rc, &black);
    }
}

bool WallpaperMod::ShouldPauseForFullscreen() const {
    if (m_potatoMode) {
        SYSTEM_POWER_STATUS sps{};
        if (GetSystemPowerStatus(&sps) && sps.SystemStatusFlag == 1) return true;
    }
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg)) return false;

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return false;

    wchar_t cls[64]{};
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        return false;
    }
    if (IsZoomed(fg)) return true;

    RECT r{};
    GetWindowRect(fg, &r);
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    return (r.right - r.left) >= (sw - 8) && (r.bottom - r.top) >= (sh - 8);
}

void WallpaperMod::CheckAutoPause() {
    if (!m_engine || m_manualPause) return;
    bool needPause = ShouldPauseForFullscreen();
    if (needPause && !m_autoPaused) {
        m_engine->Pause();
        m_autoPaused = true;
    } else if (!needPause && m_autoPaused) {
        m_engine->Play();
        m_autoPaused = false;
    }
}

void WallpaperMod::Shutdown() {
    Clear();
    g_wp = nullptr;
}

LRESULT CALLBACK WallpaperMod::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_wp) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_DISPLAYCHANGE:
        if (g_wp->m_hwnd) {
            SetWindowPos(g_wp->m_hwnd, nullptr, 0, 0,
                GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                SWP_NOZORDER | SWP_NOACTIVATE);
            g_wp->UpdateVideoBounds();
        }
        return 0;
    case WM_SIZE:
        g_wp->UpdateVideoBounds();
        return 0;
    case WM_APP_CANPLAY:
        if (g_wp->m_engine && !g_wp->m_manualPause && !g_wp->m_autoPaused) {
            g_wp->UpdateVideoBounds();
            g_wp->m_engine->Play();
        }
        return 0;
    case WM_TIMER:
        if (wp == PAUSE_TIMER) g_wp->CheckAutoPause();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
