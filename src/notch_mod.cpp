#include "notch_mod.h"
#include "media_lyrics.h"
#include <windowsx.h>
#include <d3d10.h>
#include <shlwapi.h>
#include <oleauto.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cwchar>

namespace {
constexpr int SURF_W = 480;
constexpr int SURF_H = 190;
constexpr UINT_PTR TIMER_ANIM = 1;
constexpr UINT_PTR TIMER_POLL = 2;
constexpr UINT_PTR TIMER_GIF  = 3;
constexpr UINT WM_APP_NOTCH_PLAY = WM_APP + 40;

NotchMod* g_notch = nullptr;

class NotchMediaNotify final : public IMFMediaEngineNotify {
public:
    explicit NotchMediaNotify(HWND target) : m_target(target) {}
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
        if (ev == MF_MEDIA_ENGINE_EVENT_CANPLAY) PostMessageW(m_target, WM_APP_NOTCH_PLAY, 0, 0);
        return S_OK;
    }
private:
    std::atomic<ULONG> m_ref{ 1 };
    HWND m_target = nullptr;
};

bool EndsWithNoCase(const std::wstring& s, const wchar_t* suf) {
    size_t sl = s.size(), fl = wcslen(suf);
    if (sl < fl) return false;
    return _wcsicmp(s.c_str() + sl - fl, suf) == 0;
}
} // namespace

bool NotchMod::Start(HINSTANCE inst, MediaLyricsService* media, bool enabled,
                     const std::wstring& mediaPath, bool potatoMode) {
    g_notch = this;
    m_inst = inst;
    m_media = media;
    m_enabled = enabled;
    m_potatoMode = potatoMode;

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2dFactory.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(m_dwFactory.GetAddressOf())))) return false;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(m_d2dFactory->CreateDCRenderTarget(&props, m_rt.GetAddressOf()))) return false;

    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.05f, 0.05f, 0.08f, 0.92f), m_bgBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f), m_fgBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.68f, 0.72f, 0.78f, 0.85f), m_dimBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.30f, 0.72f, 1.0f, 0.95f), m_accBrush.GetAddressOf());

    m_dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-in", m_fontTitle.GetAddressOf());
    m_dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"en-in", m_fontSmall.GetAddressOf());
    if (m_fontTitle) m_fontTitle->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (m_fontSmall) m_fontSmall->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    m_memDC = CreateCompatibleDC(nullptr);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = SURF_W;
    bmi.bmiHeader.biHeight = -SURF_H;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    m_dib = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
    m_oldBmp = static_cast<HBITMAP>(SelectObject(m_memDC, m_dib));

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellNotch";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP, 0, 6, static_cast<int>(m_curW), static_cast<int>(m_curH),
        nullptr, nullptr, inst, nullptr);
    if (!m_hwnd) return false;

    AddClipboardFormatListener(m_hwnd);
    if (!mediaPath.empty()) SetMedia(mediaPath);
    SetTimer(m_hwnd, TIMER_POLL, 350, nullptr);
    if (m_enabled) {
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        Render(true);
    }
    return true;
}

void NotchMod::SetEnabled(bool enabled) {
    m_enabled = enabled;
    if (!m_hwnd) return;
    if (enabled) {
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        Render(true);
    } else {
        ShowWindow(m_hwnd, SW_HIDE);
        if (m_videoHwnd) ShowWindow(m_videoHwnd, SW_HIDE);
        if (m_engine) m_engine->Pause();
    }
}

void NotchMod::SetPotatoMode(bool potato) {
    m_potatoMode = potato;
}

void NotchMod::ClearMedia() {
    if (m_gifTimer && m_hwnd) { KillTimer(m_hwnd, TIMER_GIF); m_gifTimer = false; }
    m_gifFrames.clear();
    m_gifBmp.Reset();
    m_gifIdx = 0;
    m_uploadedGifIdx = static_cast<size_t>(-1);
    m_isVideo = false;
    if (m_engine) { m_engine->Shutdown(); m_engine.Reset(); }
    m_dxgi.Reset();
    m_d3d.Reset();
    if (m_videoHwnd) { DestroyWindow(m_videoHwnd); m_videoHwnd = nullptr; }
    m_mediaPath.clear();
}

void NotchMod::SetMedia(const std::wstring& path) {
    ClearMedia();
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        Render(true);
        return;
    }
    m_mediaPath = path;
    if (EndsWithNoCase(path, L".gif")) LoadGif(path);
    else LoadVideoOverlay(path);
    Render(true);
}

bool NotchMod::LoadGif(const std::wstring& path) {
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wic.GetAddressOf())))) return false;

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnDemand, dec.GetAddressOf()))) return false;

    UINT count = 0;
    dec->GetFrameCount(&count);
    count = std::min<UINT>(count, 48);

    for (UINT i = 0; i < count; ++i) {
        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(dec->GetFrame(i, frame.GetAddressOf()))) continue;

        UINT fw = 0, fh = 0;
        frame->GetSize(&fw, &fh);
        float scale = std::min(168.0f / std::max(1u, fw), 84.0f / std::max(1u, fh));
        UINT tw = std::max(16u, static_cast<UINT>(fw * scale));
        UINT th = std::max(16u, static_cast<UINT>(fh * scale));

        Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
        wic->CreateBitmapScaler(scaler.GetAddressOf());
        scaler->Initialize(frame.Get(), tw, th, WICBitmapInterpolationModeLinear);

        Microsoft::WRL::ComPtr<IWICFormatConverter> conv;
        wic->CreateFormatConverter(conv.GetAddressOf());
        conv->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);

        GifFrame gf;
        gf.w = tw; gf.h = th;
        gf.bgra.resize(static_cast<size_t>(tw) * th * 4);
        conv->CopyPixels(nullptr, tw * 4, static_cast<UINT>(gf.bgra.size()), gf.bgra.data());

        Microsoft::WRL::ComPtr<IWICMetadataQueryReader> meta;
        if (SUCCEEDED(frame->GetMetadataQueryReader(meta.GetAddressOf()))) {
            PROPVARIANT pv{};
            if (SUCCEEDED(meta->GetMetadataByName(L"/grctlext/Delay", &pv))) {
                if (pv.vt == VT_UI2 && pv.uiVal > 0) gf.delayMs = pv.uiVal * 10;
                PropVariantClear(&pv);
            }
        }
        m_gifFrames.push_back(std::move(gf));
    }
    return !m_gifFrames.empty();
}

bool NotchMod::LoadVideoOverlay(const std::wstring& path) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = m_inst;
    wc.lpszClassName = L"LiteShellNotchVid";
    RegisterClassExW(&wc);

    // WS_EX_TRANSPARENT lets hover stay on m_hwnd underneath so the notch never collapses
    m_videoHwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        wc.lpszClassName, L"", WS_POPUP, 0, 0, 168, 84, m_hwnd, nullptr, m_inst, nullptr);
    if (!m_videoHwnd) return false;
    SetWindowRgn(m_videoHwnd, CreateRoundRectRgn(0, 0, 168, 84, 14, 14), TRUE);

    UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL fl{};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        nullptr, 0, D3D11_SDK_VERSION, m_d3d.GetAddressOf(), &fl, nullptr))) return false;
    Microsoft::WRL::ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(m_d3d.As(&mt))) mt->SetMultithreadProtected(TRUE);

    UINT token = 0;
    if (FAILED(MFCreateDXGIDeviceManager(&token, m_dxgi.GetAddressOf()))) return false;
    if (FAILED(m_dxgi->ResetDevice(m_d3d.Get(), token))) return false;

    Microsoft::WRL::ComPtr<IMFMediaEngineClassFactory> fac;
    if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(fac.GetAddressOf())))) return false;

    Microsoft::WRL::ComPtr<IMFAttributes> attrs;
    MFCreateAttributes(attrs.GetAddressOf(), 3);
    auto* n = new NotchMediaNotify(m_hwnd);
    attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, n);
    n->Release();
    attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, m_dxgi.Get());
    attrs->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, reinterpret_cast<UINT64>(m_videoHwnd));

    if (FAILED(fac->CreateInstance(0, attrs.Get(), m_engine.GetAddressOf()))) return false;
    m_engine->SetMuted(TRUE);
    m_engine->SetLoop(TRUE);
    m_engine->SetAutoPlay(TRUE);

    wchar_t urlBuf[MAX_PATH * 4]{};
    DWORD len = MAX_PATH * 4;
    if (FAILED(UrlCreateFromPathW(path.c_str(), urlBuf, &len, 0))) wcscpy_s(urlBuf, path.c_str());
    BSTR b = SysAllocString(urlBuf);
    m_engine->SetSource(b);
    SysFreeString(b);
    m_isVideo = true;
    return true;
}

void NotchMod::UpdateVideoWindow() {
    if (!m_isVideo || !m_videoHwnd || !m_engine) return;
    bool show = m_enabled && m_hovered && m_tab == 2 && m_curH > 132.0f;
    if (show) {
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int nx = (sw - static_cast<int>(m_curW)) / 2;
        int vx = nx + (static_cast<int>(m_curW) - 168) / 2;
        int vy = 6 + 50;
        SetWindowPos(m_videoHwnd, HWND_TOPMOST, vx, vy, 168, 84, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        Microsoft::WRL::ComPtr<IMFMediaEngineEx> ex;
        if (SUCCEEDED(m_engine.As(&ex))) {
            RECT r{ 0, 0, 168, 84 };
            MFARGB blk{ 0, 0, 0, 255 };
            ex->UpdateVideoStream(nullptr, &r, &blk);
        }
        m_engine->Play();
    } else {
        ShowWindow(m_videoHwnd, SW_HIDE);
        m_engine->Pause();
    }
}

void NotchMod::OnClipboardUpdate() {
    if (m_ignoreNextClip) { m_ignoreNextClip = false; return; }
    if (!OpenClipboard(m_hwnd)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        auto* txt = static_cast<const wchar_t*>(GlobalLock(h));
        if (txt && txt[0] != L'\0') {
            std::wstring s(txt, wcsnlen(txt, 1024));
            std::replace(s.begin(), s.end(), L'\r', L' ');
            std::replace(s.begin(), s.end(), L'\n', L' ');
            auto it = std::find(m_clips.begin(), m_clips.end(), s);
            if (it != m_clips.end()) m_clips.erase(it);
            m_clips.push_front(s);
            if (m_clips.size() > 20) m_clips.pop_back();
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
}

void NotchMod::CopyClipToSystem(size_t idx) {
    if (idx >= m_clips.size()) return;
    const auto& s = m_clips[idx];
    if (!OpenClipboard(m_hwnd)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            std::memcpy(p, s.c_str(), bytes);
            GlobalUnlock(mem);
            m_ignoreNextClip = true;
            SetClipboardData(CF_UNICODETEXT, mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

void NotchMod::OnClick(int x, int y) {
    if (!m_hovered || m_curH < 100.0f) return;
    if (y >= 8 && y <= 34) {
        if (x >= 18 && x <= 118) m_tab = 0;
        else if (x >= 126 && x <= 226) m_tab = 1;
        else if (x >= 234 && x <= 340) m_tab = 2;
        UpdateVideoWindow();
        Render(true);
        return;
    }
    if (m_tab == 0 && m_media && y >= 106 && y <= 146) {
        float cx = m_curW * 0.5f;
        if (x >= cx - 72 && x <= cx - 28) m_media->PrevTrack();
        else if (x >= cx - 22 && x <= cx + 22) m_media->TogglePlayPause();
        else if (x >= cx + 28 && x <= cx + 72) m_media->NextTrack();
        Render(true);
    } else if (m_tab == 1 && y >= 42) {
        int row = (y - 42) / 26;
        if (row >= 0 && row < 4) CopyClipToSystem(static_cast<size_t>(row));
    }
}

void NotchMod::Render(bool force) {
    if (!m_enabled || !m_hwnd) return;
    MediaSnapshot snap = m_media ? m_media->GetSnapshot() : MediaSnapshot{};

    std::wstring sig = snap.title + L"|" + snap.currentLyric + L"|" + snap.nextLyric;
    int progBucket = static_cast<int>(snap.progress * 100.0);
    if (!force && !m_animTimer && sig == m_lastRenderedText &&
        snap.isPlaying == m_lastPlaying && progBucket == m_lastProgBucket) {
        return; // Zero wasted repaints when idle
    }
    m_lastRenderedText = sig;
    m_lastPlaying = snap.isPlaying;
    m_lastProgBucket = progBucket;

    int w = std::clamp(static_cast<int>(m_curW), 120, SURF_W);
    int h = std::clamp(static_cast<int>(m_curH), 28, SURF_H);
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int dstX = (sw - w) / 2;

    RECT bind{ 0, 0, w, h };
    if (FAILED(m_rt->BindDC(m_memDC, &bind))) return;

    m_rt->BeginDraw();
    m_rt->Clear(D2D1::ColorF(0, 0, 0, 0));

    float rad = h < 50 ? h * 0.5f : 20.0f;
    m_rt->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)), rad, rad),
        m_bgBrush.Get());

    if (!m_hovered && h < 60) {
        m_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(18.0f, h * 0.5f), 4.5f, 4.5f),
            snap.isPlaying ? m_accBrush.Get() : m_dimBrush.Get());
        std::wstring label = !snap.currentLyric.empty() ? snap.currentLyric :
                             (!snap.title.empty() ? snap.title : L"LiteShell");
        m_rt->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), m_fontSmall.Get(),
            D2D1::RectF(30.0f, (h - 16.0f) * 0.5f, w - 16.0f, h - 4.0f), m_fgBrush.Get(),
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (snap.hasSession) {
            float pw = (w - 36.0f) * static_cast<float>(snap.progress);
            m_rt->FillRectangle(D2D1::RectF(18.0f, h - 4.0f, 18.0f + pw, h - 2.0f), m_accBrush.Get());
        }
    } else {
        const wchar_t* tabs[3] = { L"Music", L"Clipboard", L"GIF / Video" };
        for (int i = 0; i < 3; ++i) {
            float tx = 18.0f + i * 108.0f;
            D2D1_RECT_F tr = D2D1::RectF(tx, 10.0f, tx + 98.0f, 32.0f);
            if (m_tab == i) {
                m_rt->FillRoundedRectangle(D2D1::RoundedRect(tr, 9.0f, 9.0f), m_accBrush.Get());
            }
            m_rt->DrawTextW(tabs[i], static_cast<UINT32>(wcslen(tabs[i])), m_fontSmall.Get(),
                D2D1::RectF(tx + 12.0f, 13.0f, tx + 94.0f, 30.0f), m_fgBrush.Get());
        }

        if (m_tab == 0) {
            std::wstring head = snap.title.empty() ? L"Nothing playing" : snap.title;
            m_rt->DrawTextW(head.c_str(), static_cast<UINT32>(head.size()), m_fontTitle.Get(),
                D2D1::RectF(18.0f, 44.0f, w - 18.0f, 64.0f), m_fgBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            if (!snap.artist.empty()) {
                m_rt->DrawTextW(snap.artist.c_str(), static_cast<UINT32>(snap.artist.size()), m_fontSmall.Get(),
                    D2D1::RectF(18.0f, 63.0f, w - 18.0f, 80.0f), m_dimBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            std::wstring lyr = !snap.currentLyric.empty() ? snap.currentLyric : L"Lyrics sync automatically";
            m_rt->DrawTextW(lyr.c_str(), static_cast<UINT32>(lyr.size()), m_fontSmall.Get(),
                D2D1::RectF(18.0f, 84.0f, w - 18.0f, 102.0f), m_accBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

            float cx = w * 0.5f;
            auto drawBtn = [&](float bx, const wchar_t* glyph) {
                m_rt->DrawTextW(glyph, static_cast<UINT32>(wcslen(glyph)), m_fontTitle.Get(),
                    D2D1::RectF(bx - 16.0f, 114.0f, bx + 20.0f, 138.0f), m_fgBrush.Get());
            };
            drawBtn(cx - 50.0f, L"<<");
            drawBtn(cx, snap.isPlaying ? L"||" : L">");
            drawBtn(cx + 50.0f, L">>");
        } else if (m_tab == 1) {
            if (m_clips.empty()) {
                const wchar_t* empty = L"Copy any text to store it here";
                m_rt->DrawTextW(empty, static_cast<UINT32>(wcslen(empty)), m_fontSmall.Get(),
                    D2D1::RectF(18.0f, 52.0f, w - 18.0f, 74.0f), m_dimBrush.Get());
            } else {
                for (size_t i = 0; i < std::min<size_t>(4, m_clips.size()); ++i) {
                    float ry = 44.0f + i * 26.0f;
                    m_rt->DrawTextW(m_clips[i].c_str(), static_cast<UINT32>(m_clips[i].size()),
                        m_fontSmall.Get(), D2D1::RectF(18.0f, ry, w - 18.0f, ry + 22.0f),
                        m_fgBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
        } else {
            if (!m_gifFrames.empty()) {
                size_t idx = m_gifIdx % m_gifFrames.size();
                const auto& gf = m_gifFrames[idx];
                if (idx != m_uploadedGifIdx || !m_gifBmp) {
                    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                    m_gifBmp.Reset();
                    m_rt->CreateBitmap(D2D1::SizeU(gf.w, gf.h), gf.bgra.data(), gf.w * 4, &bp, m_gifBmp.GetAddressOf());
                    m_uploadedGifIdx = idx;
                }
                if (m_gifBmp) {
                    float ox = (w - gf.w) * 0.5f;
                    m_rt->DrawBitmap(m_gifBmp.Get(), D2D1::RectF(ox, 50.0f, ox + gf.w, 50.0f + gf.h));
                }
            } else if (!m_isVideo) {
                const wchar_t* hint = L"Open Mod Hub or tray menu -> Set Notch GIF/Video";
                m_rt->DrawTextW(hint, static_cast<UINT32>(wcslen(hint)), m_fontSmall.Get(),
                    D2D1::RectF(18.0f, 72.0f, w - 18.0f, 96.0f), m_dimBrush.Get());
            }
        }
    }

    if (FAILED(m_rt->EndDraw())) return;
    POINT dst{ dstX, 6 }, src{ 0, 0 };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, nullptr, &dst, &sz, m_memDC, &src, 0, &bf, ULW_ALPHA);
}

void NotchMod::Shutdown() {
    ClearMedia();
    if (m_hwnd) {
        RemoveClipboardFormatListener(m_hwnd);
        KillTimer(m_hwnd, TIMER_ANIM);
        KillTimer(m_hwnd, TIMER_POLL);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
    if (m_dib) DeleteObject(m_dib);
    if (m_memDC) DeleteDC(m_memDC);
    m_bgBrush.Reset();
    m_fgBrush.Reset();
    m_dimBrush.Reset();
    m_accBrush.Reset();
    m_fontTitle.Reset();
    m_fontSmall.Reset();
    m_dwFactory.Reset();
    m_rt.Reset();
    m_d2dFactory.Reset();
    g_notch = nullptr;
}

LRESULT CALLBACK NotchMod::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_notch) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_MOUSEMOVE:
        if (!g_notch->m_hovered) {
            g_notch->m_hovered = true;
            g_notch->m_tgtW = 430.0f;
            g_notch->m_tgtH = 154.0f;
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            if (!g_notch->m_animTimer) {
                g_notch->m_animTimer = true;
                SetTimer(hwnd, TIMER_ANIM, g_notch->m_potatoMode ? 33 : 16, nullptr);
            }
            if (!g_notch->m_gifFrames.empty() && !g_notch->m_gifTimer) {
                g_notch->m_gifTimer = true;
                SetTimer(hwnd, TIMER_GIF, std::max(30u, g_notch->m_gifFrames[0].delayMs), nullptr);
            }
        }
        return 0;
    case WM_MOUSELEAVE:
        g_notch->m_hovered = false;
        g_notch->m_tgtW = 260.0f;
        g_notch->m_tgtH = 34.0f;
        if (g_notch->m_gifTimer) {
            KillTimer(hwnd, TIMER_GIF);
            g_notch->m_gifTimer = false;
        }
        g_notch->UpdateVideoWindow();
        if (!g_notch->m_animTimer) {
            g_notch->m_animTimer = true;
            SetTimer(hwnd, TIMER_ANIM, g_notch->m_potatoMode ? 33 : 16, nullptr);
        }
        return 0;
    case WM_LBUTTONDOWN:
        g_notch->OnClick(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;
    case WM_CLIPBOARDUPDATE:
        g_notch->OnClipboardUpdate();
        if (g_notch->m_hovered && g_notch->m_tab == 1) g_notch->Render(true);
        return 0;
    case WM_APP_NOTCH_PLAY:
        g_notch->UpdateVideoWindow();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_ANIM) {
            g_notch->m_curW += (g_notch->m_tgtW - g_notch->m_curW) * 0.28f;
            g_notch->m_curH += (g_notch->m_tgtH - g_notch->m_curH) * 0.28f;
            if (std::fabs(g_notch->m_tgtW - g_notch->m_curW) < 1.0f &&
                std::fabs(g_notch->m_tgtH - g_notch->m_curH) < 1.0f) {
                g_notch->m_curW = g_notch->m_tgtW;
                g_notch->m_curH = g_notch->m_tgtH;
                KillTimer(hwnd, TIMER_ANIM);
                g_notch->m_animTimer = false;
            }
            g_notch->UpdateVideoWindow();
            g_notch->Render(true);
        } else if (wp == TIMER_POLL) {
            if (g_notch->m_enabled) g_notch->Render(false);
        } else if (wp == TIMER_GIF) {
            if (!g_notch->m_gifFrames.empty() && g_notch->m_hovered && g_notch->m_tab == 2) {
                g_notch->m_gifIdx = (g_notch->m_gifIdx + 1) % g_notch->m_gifFrames.size();
                SetTimer(hwnd, TIMER_GIF, std::max(30u, g_notch->m_gifFrames[g_notch->m_gifIdx].delayMs), nullptr);
                g_notch->Render(true);
            }
        }
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
