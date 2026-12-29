#include "notch_mod.h"
#include "config.h"
#include "media_lyrics.h"
#include "worker_ipc.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <sstream>

namespace {
constexpr float COLLAPSED_W = 280.0f;
constexpr float COLLAPSED_H = 36.0f;
constexpr float EXPANDED_W  = 440.0f;
constexpr float EXPANDED_H  = 158.0f;
constexpr float VID_DIP_W   = 176.0f;
constexpr float VID_DIP_H   = 88.0f;
constexpr float ART_DIP_SZ  = 54.0f;

constexpr UINT_PTR TIMER_ANIM        = 1;
constexpr UINT_PTR TIMER_POLL        = 2;
constexpr UINT_PTR TIMER_GIF         = 3;
constexpr UINT_PTR TIMER_VID_RELEASE = 4;
constexpr UINT_PTR TIMER_HOVER_CHECK = 5;

NotchMod* g_notch = nullptr;

D2D1_COLOR_F AccentToD2D(COLORREF c) {
    return D2D1::ColorF(
        static_cast<float>(GetRValue(c)) / 255.0f,
        static_cast<float>(GetGValue(c)) / 255.0f,
        static_cast<float>(GetBValue(c)) / 255.0f,
        0.96f);
}

bool EndsWithNoCase(const std::wstring& s, const wchar_t* suf) {
    size_t sl = s.size(), fl = wcslen(suf);
    if (sl < fl) return false;
    return _wcsicmp(s.c_str() + sl - fl, suf) == 0;
}

UINT ReadMetaUInt(IWICMetadataQueryReader* meta, const wchar_t* name, UINT fallback) {
    if (!meta) return fallback;
    PROPVARIANT pv{};
    UINT val = fallback;
    if (SUCCEEDED(meta->GetMetadataByName(name, &pv))) {
        if (pv.vt == VT_UI1) val = pv.bVal;
        else if (pv.vt == VT_UI2) val = pv.uiVal;
        else if (pv.vt == VT_UI4) val = pv.ulVal;
        PropVariantClear(&pv);
    }
    return val;
}

void ClearCanvasRect(std::vector<BYTE>& canvas, UINT cw, UINT ch, UINT rx, UINT ry, UINT rw, UINT rh) {
    UINT x0 = std::min(rx, cw), y0 = std::min(ry, ch);
    UINT x1 = std::min(rx + rw, cw), y1 = std::min(ry + rh, ch);
    for (UINT y = y0; y < y1; ++y) {
        std::memset(canvas.data() + (static_cast<size_t>(y) * cw + x0) * 4, 0, static_cast<size_t>(x1 - x0) * 4);
    }
}
} // namespace

void NotchMod::UpdateDpi() {
    m_dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : GetDpiForSystem();
    if (m_dpi == 0) m_dpi = 96;
    m_scale = static_cast<float>(m_dpi) / 96.0f;
    if (m_rt) m_rt->SetDpi(static_cast<float>(m_dpi), static_cast<float>(m_dpi));
    m_uploadedArtVersion = static_cast<uint64_t>(-1);
    EnsureSurface(
        static_cast<int>(std::ceil(480.0f * m_scale)),
        static_cast<int>(std::ceil(190.0f * m_scale)));
}

void NotchMod::RepositionForMonitor() {
    if (!m_hwnd) return;
    m_monitorRect = ResolveMonitorRect(m_monitorDevice);
    int monW = m_monitorRect.right - m_monitorRect.left;
    int pxW = std::max(128, static_cast<int>(std::lround(m_curW * m_scale)));
    int dstX = m_monitorRect.left + (monW - pxW) / 2;
    int dstY = m_monitorRect.top + static_cast<int>(std::lround(6.0f * m_scale));
    SetWindowPos(m_hwnd, HWND_TOPMOST, dstX, dstY, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    UpdateDpi();
    UpdateVideoWindow();
    Render(true);
}

void NotchMod::EnsureSurface(int pxW, int pxH) {
    pxW = std::max(128, pxW);
    pxH = std::max(64, pxH);
    if (pxW <= m_surfW && pxH <= m_surfH && m_dib) return;

    if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
    if (m_dib) DeleteObject(m_dib);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = pxW;
    bmi.bmiHeader.biHeight = -pxH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    m_dib = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
    m_oldBmp = static_cast<HBITMAP>(SelectObject(m_memDC, m_dib));
    m_surfW = pxW;
    m_surfH = pxH;
}

bool NotchMod::Start(HINSTANCE inst, MediaLyricsService* media, bool enabled,
                     const std::wstring& mediaPath, const std::wstring& monitorDevice,
                     bool potatoMode, COLORREF accentColor) {
    g_notch = this;
    m_inst = inst;
    m_media = media;
    m_enabled = enabled;
    m_monitorDevice = monitorDevice;
    m_potatoMode = potatoMode;
    m_accentColor = accentColor & 0x00FFFFFFu;

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2dFactory.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(m_dwFactory.GetAddressOf())))) return false;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(m_d2dFactory->CreateDCRenderTarget(&props, m_rt.GetAddressOf()))) return false;

    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.05f, 0.06f, 0.09f, 0.93f), m_bgBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.97f), m_fgBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.70f, 0.74f, 0.80f, 0.88f), m_dimBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(AccentToD2D(m_accentColor), m_accBrush.GetAddressOf());

    m_dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.5f, L"en-in", m_fontTitle.GetAddressOf());
    m_dwFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-in", m_fontSmall.GetAddressOf());
    if (m_fontTitle) m_fontTitle->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (m_fontSmall) m_fontSmall->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    m_memDC = CreateCompatibleDC(nullptr);

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellNotch";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    float initScale = static_cast<float>(GetDpiForSystem()) / 96.0f;
    m_monitorRect = ResolveMonitorRect(m_monitorDevice);
    int initW = static_cast<int>(m_curW * initScale);
    int initH = static_cast<int>(m_curH * initScale);
    int initX = m_monitorRect.left + ((m_monitorRect.right - m_monitorRect.left) - initW) / 2;
    int initY = m_monitorRect.top + static_cast<int>(6.0f * initScale);

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP, initX, initY, initW, initH,
        nullptr, nullptr, inst, nullptr);
    if (!m_hwnd) return false;

    UpdateDpi();
    AddClipboardFormatListener(m_hwnd);
    if (!mediaPath.empty()) SetMedia(mediaPath);
    m_pollIntervalMs = 2000;
    if (m_enabled) {
        SetTimer(m_hwnd, TIMER_POLL, m_pollIntervalMs, nullptr);
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        Render(true);
    }
    return true;
}

void NotchMod::SetEnabled(bool enabled) {
    m_enabled = enabled;
    if (!m_hwnd) return;
    if (enabled) {
        SetTimer(m_hwnd, TIMER_POLL, m_pollIntervalMs, nullptr);
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        Render(true);
    } else {
        KillTimer(m_hwnd, TIMER_POLL);
        ShowWindow(m_hwnd, SW_HIDE);
        ReleaseVideoWorker();
    }
}

void NotchMod::SetMonitor(const std::wstring& monitorDevice) {
    if (_wcsicmp(m_monitorDevice.c_str(), monitorDevice.c_str()) == 0) return;
    m_monitorDevice = monitorDevice;
    RepositionForMonitor();
}

void NotchMod::SetPotatoMode(bool potato) {
    m_potatoMode = potato;
}

void NotchMod::SetAccentColor(COLORREF color) {
    m_accentColor = color & 0x00FFFFFFu;
    if (m_accBrush) m_accBrush->SetColor(AccentToD2D(m_accentColor));
    Render(true);
}

double NotchMod::GetWorkerRamMB() const {
    return WorkerIpc::GetProcessWorkingSetMB(m_workerProc);
}

void NotchMod::UpdateAlbumArt(const MediaSnapshot& snap) {
    if (snap.artVersion == m_uploadedArtVersion) return;
    m_uploadedArtVersion = snap.artVersion;
    m_artBmp.Reset();
    m_artBrush.Reset();
    if (snap.artBytes.empty() || !m_rt) return;

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wic.GetAddressOf())))) return;

    Microsoft::WRL::ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.GetAddressOf()))) return;
    if (FAILED(stream->InitializeFromMemory(
        const_cast<BYTE*>(snap.artBytes.data()),
        static_cast<DWORD>(snap.artBytes.size())))) return;

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr,
        WICDecodeMetadataCacheOnLoad, dec.GetAddressOf()))) return;

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, frame.GetAddressOf()))) return;

    UINT fw = 0, fh = 0;
    if (FAILED(frame->GetSize(&fw, &fh)) || fw == 0 || fh == 0) return;

    UINT side = std::min(fw, fh);
    WICRect crop{ static_cast<INT>((fw - side) / 2), static_cast<INT>((fh - side) / 2),
                  static_cast<INT>(side), static_cast<INT>(side) };

    Microsoft::WRL::ComPtr<IWICBitmapClipper> clipper;
    if (FAILED(wic->CreateBitmapClipper(clipper.GetAddressOf()))) return;
    if (FAILED(clipper->Initialize(frame.Get(), &crop))) return;

    UINT targetPx = std::max(32u, static_cast<UINT>(std::lround(ART_DIP_SZ * m_scale)));
    Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(wic->CreateBitmapScaler(scaler.GetAddressOf()))) return;
    if (FAILED(scaler->Initialize(clipper.Get(), targetPx, targetPx, WICBitmapInterpolationModeHighQualityCubic))) return;

    Microsoft::WRL::ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(conv.GetAddressOf()))) return;
    if (FAILED(conv->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return;

    std::vector<BYTE> px(static_cast<size_t>(targetPx) * targetPx * 4);
    if (FAILED(conv->CopyPixels(nullptr, targetPx * 4, static_cast<UINT>(px.size()), px.data()))) return;

    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(m_dpi), static_cast<float>(m_dpi));
    if (SUCCEEDED(m_rt->CreateBitmap(D2D1::SizeU(targetPx, targetPx),
            px.data(), targetPx * 4, &bp, m_artBmp.GetAddressOf()))) {
        D2D1_BITMAP_BRUSH_PROPERTIES bbp = D2D1::BitmapBrushProperties(
            D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        m_rt->CreateBitmapBrush(m_artBmp.Get(), bbp, m_artBrush.GetAddressOf());
    }
}

void NotchMod::ComputeVideoRect(int& vx, int& vy, int& vw, int& vh, int& vr) const {
    const RECT& monRc = m_monitorRect;
    int monW = monRc.right - monRc.left;
    int pxW = static_cast<int>(std::lround(m_curW * m_scale));
    int nx = monRc.left + (monW - pxW) / 2;
    int dstY = monRc.top + static_cast<int>(std::lround(6.0f * m_scale));
    vw = static_cast<int>(std::lround(VID_DIP_W * m_scale));
    vh = static_cast<int>(std::lround(VID_DIP_H * m_scale));
    vr = static_cast<int>(std::lround(14.0f * m_scale));
    vx = nx + (pxW - vw) / 2;
    vy = dstY + static_cast<int>(std::lround(50.0f * m_scale));
}

void NotchMod::ReleaseVideoWorker() {
    if (m_vidReleaseTimer && m_hwnd) {
        KillTimer(m_hwnd, TIMER_VID_RELEASE);
        m_vidReleaseTimer = false;
    }
    m_videoReady = false;
    WorkerIpc::StopMediaWorker(m_workerProc, m_workerHwnd);
}

void NotchMod::ClearMedia() {
    if (m_gifTimer && m_hwnd) { KillTimer(m_hwnd, TIMER_GIF); m_gifTimer = false; }
    m_gifFrames.clear();
    m_gifBmp.Reset();
    m_gifIdx = 0;
    m_uploadedGifIdx = static_cast<size_t>(-1);
    ReleaseVideoWorker();
    m_isVideo = false;
    m_mediaPath.clear();
}

void NotchMod::SetMedia(const std::wstring& path) {
    ClearMedia();
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        Render(true);
        return;
    }
    m_mediaPath = path;
    if (EndsWithNoCase(path, L".gif")) {
        LoadGif(path);
    } else {
        m_isVideo = true;
    }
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
    if (count == 0) return false;

    Microsoft::WRL::ComPtr<IWICMetadataQueryReader> decMeta;
    dec->GetMetadataQueryReader(decMeta.GetAddressOf());
    UINT canvasW = ReadMetaUInt(decMeta.Get(), L"/logscrdesc/Width", 0);
    UINT canvasH = ReadMetaUInt(decMeta.Get(), L"/logscrdesc/Height", 0);
    if (canvasW == 0 || canvasH == 0) {
        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> f0;
        if (SUCCEEDED(dec->GetFrame(0, f0.GetAddressOf()))) f0->GetSize(&canvasW, &canvasH);
    }
    if (canvasW == 0 || canvasH == 0 || canvasW > 2048 || canvasH > 2048) return false;

    const size_t canvasBytes = static_cast<size_t>(canvasW) * canvasH * 4;
    std::vector<BYTE> canvas(canvasBytes, 0);
    std::vector<BYTE> savedCanvas;
    UINT prevDisposal = 0, prevX = 0, prevY = 0, prevW = 0, prevH = 0;

    float maxW = VID_DIP_W * m_scale;
    float maxH = VID_DIP_H * m_scale;
    float scale = std::min(maxW / static_cast<float>(canvasW), maxH / static_cast<float>(canvasH));
    UINT tw = std::max(16u, static_cast<UINT>(canvasW * scale));
    UINT th = std::max(16u, static_cast<UINT>(canvasH * scale));

    for (UINT i = 0; i < count; ++i) {
        if (prevDisposal == 2) {
            ClearCanvasRect(canvas, canvasW, canvasH, prevX, prevY, prevW, prevH);
        } else if (prevDisposal == 3 && !savedCanvas.empty()) {
            canvas = savedCanvas;
        }

        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(dec->GetFrame(i, frame.GetAddressOf()))) continue;

        Microsoft::WRL::ComPtr<IWICMetadataQueryReader> fmeta;
        frame->GetMetadataQueryReader(fmeta.GetAddressOf());
        UINT disposal = ReadMetaUInt(fmeta.Get(), L"/grctlext/Disposal", 0);
        UINT delayCs  = ReadMetaUInt(fmeta.Get(), L"/grctlext/Delay", 8);
        UINT delayMs  = (delayCs <= 1) ? 100u : delayCs * 10u;

        UINT fx = ReadMetaUInt(fmeta.Get(), L"/imgdesc/Left", 0);
        UINT fy = ReadMetaUInt(fmeta.Get(), L"/imgdesc/Top", 0);
        UINT fw = 0, fh = 0;
        frame->GetSize(&fw, &fh);

        if (disposal == 3) savedCanvas = canvas;

        Microsoft::WRL::ComPtr<IWICFormatConverter> conv;
        if (FAILED(wic->CreateFormatConverter(conv.GetAddressOf()))) continue;
        if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) continue;

        std::vector<BYTE> patch(static_cast<size_t>(fw) * fh * 4);
        if (FAILED(conv->CopyPixels(nullptr, fw * 4, static_cast<UINT>(patch.size()), patch.data()))) continue;

        for (UINT y = 0; y < fh && (fy + y) < canvasH; ++y) {
            for (UINT x = 0; x < fw && (fx + x) < canvasW; ++x) {
                const size_t si = (static_cast<size_t>(y) * fw + x) * 4;
                BYTE sB = patch[si + 0], sG = patch[si + 1], sR = patch[si + 2], sA = patch[si + 3];
                if (sA == 0) continue;
                BYTE* dst = &canvas[(static_cast<size_t>(fy + y) * canvasW + (fx + x)) * 4];
                if (sA == 255) {
                    dst[0] = sB; dst[1] = sG; dst[2] = sR; dst[3] = 255;
                } else {
                    UINT invA = 255u - sA;
                    dst[0] = static_cast<BYTE>(std::min<UINT>(255u, sB + (dst[0] * invA + 127u) / 255u));
                    dst[1] = static_cast<BYTE>(std::min<UINT>(255u, sG + (dst[1] * invA + 127u) / 255u));
                    dst[2] = static_cast<BYTE>(std::min<UINT>(255u, sR + (dst[2] * invA + 127u) / 255u));
                    dst[3] = static_cast<BYTE>(std::min<UINT>(255u, sA + (dst[3] * invA + 127u) / 255u));
                }
            }
        }

        Microsoft::WRL::ComPtr<IWICBitmap> compBmp;
        if (SUCCEEDED(wic->CreateBitmapFromMemory(canvasW, canvasH, GUID_WICPixelFormat32bppPBGRA,
            canvasW * 4, static_cast<UINT>(canvas.size()), canvas.data(), compBmp.GetAddressOf()))) {
            Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
            wic->CreateBitmapScaler(scaler.GetAddressOf());
            if (SUCCEEDED(scaler->Initialize(compBmp.Get(), tw, th, WICBitmapInterpolationModeLinear))) {
                GifFrame gf;
                gf.w = tw; gf.h = th; gf.delayMs = delayMs;
                gf.bgra.resize(static_cast<size_t>(tw) * th * 4);
                if (SUCCEEDED(scaler->CopyPixels(nullptr, tw * 4, static_cast<UINT>(gf.bgra.size()), gf.bgra.data()))) {
                    m_gifFrames.push_back(std::move(gf));
                }
            }
        }

        prevDisposal = disposal;
        prevX = fx; prevY = fy; prevW = fw; prevH = fh;
    }
    return !m_gifFrames.empty();
}

bool NotchMod::EnsureVideoWorker() {
    if (WorkerIpc::IsWorkerAlive(m_workerProc)) return true;
    if (m_workerProc) {
        CloseHandle(m_workerProc);
        m_workerProc = nullptr;
        m_workerHwnd = nullptr;
    }
    if (!m_isVideo || m_mediaPath.empty()) return false;

    m_videoReady = false;
    int vx = 0, vy = 0, vw = 0, vh = 0, vr = 0;
    ComputeVideoRect(vx, vy, vw, vh, vr);

    std::wostringstream args;
    args << L"--mode notch"
         << L" --owner " << std::hex << reinterpret_cast<uintptr_t>(m_hwnd) << std::dec
         << L" --x " << vx << L" --y " << vy
         << L" --w " << vw << L" --h " << vh << L" --radius " << vr
         << L" --media \"" << m_mediaPath << L"\"";

    m_workerProc = WorkerIpc::SpawnMediaWorker(args.str());
    return m_workerProc != nullptr;
}

void NotchMod::UpdateVideoWindow() {
    if (!m_isVideo) return;
    bool show = m_enabled && m_hovered && m_tab == 2 && m_curH > 134.0f;
    if (show) {
        if (m_vidReleaseTimer && m_hwnd) {
            KillTimer(m_hwnd, TIMER_VID_RELEASE);
            m_vidReleaseTimer = false;
        }
        if (!EnsureVideoWorker()) return;

        if (m_workerHwnd && IsWindow(m_workerHwnd)) {
            int vx = 0, vy = 0, vw = 0, vh = 0, vr = 0;
            ComputeVideoRect(vx, vy, vw, vh, vr);
            PostMessageW(m_workerHwnd, WorkerIpc::WM_WORKER_RECT,
                WorkerIpc::PackPos(vx, vy), WorkerIpc::PackSize(vw, vh));
            PostMessageW(m_workerHwnd, WorkerIpc::WM_WORKER_PLAY, 0, 0);
        }
    } else if (WorkerIpc::IsWorkerAlive(m_workerProc)) {
        if (m_workerHwnd && IsWindow(m_workerHwnd)) {
            PostMessageW(m_workerHwnd, WorkerIpc::WM_WORKER_PAUSE, 0, 0);
        }
        if (!m_vidReleaseTimer && m_hwnd) {
            m_vidReleaseTimer = true;
            SetTimer(m_hwnd, TIMER_VID_RELEASE, 4000, nullptr);
        }
    }
}

void NotchMod::CollapseNotch() {
    m_hovered = false;
    m_tgtW = COLLAPSED_W;
    m_tgtH = COLLAPSED_H;
    if (m_gifTimer && m_hwnd) {
        KillTimer(m_hwnd, TIMER_GIF);
        m_gifTimer = false;
    }
    UpdateVideoWindow();
    if (!m_animTimer && m_hwnd) {
        m_animTimer = true;
        SetTimer(m_hwnd, TIMER_ANIM, m_potatoMode ? 33 : 16, nullptr);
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

void NotchMod::OnClick(float dipX, float dipY) {
    if (!m_hovered || m_curH < 100.0f) return;
    if (dipY >= 8.0f && dipY <= 36.0f) {
        if (dipX >= 18.0f && dipX <= 122.0f) m_tab = 0;
        else if (dipX >= 130.0f && dipX <= 236.0f) m_tab = 1;
        else if (dipX >= 244.0f && dipX <= 360.0f) m_tab = 2;
        UpdateVideoWindow();
        Render(true);
        return;
    }
    if (m_tab == 0 && m_media && dipY >= 106.0f && dipY <= 148.0f) {
        float cx = m_curW * 0.5f;
        if (dipX >= cx - 76.0f && dipX <= cx - 28.0f) m_media->PrevTrack();
        else if (dipX >= cx - 24.0f && dipX <= cx + 24.0f) m_media->TogglePlayPause();
        else if (dipX >= cx + 28.0f && dipX <= cx + 76.0f) m_media->NextTrack();
        Render(true);
    } else if (m_tab == 1 && dipY >= 44.0f) {
        int row = static_cast<int>((dipY - 44.0f) / 26.0f);
        if (row >= 0 && row < 4) CopyClipToSystem(static_cast<size_t>(row));
    }
}

void NotchMod::DrawTransportIcon(float cx, float cy, int kind) {
    auto drawTri = [&](float x1, float y1, float x2, float y2, float x3, float y3) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
        if (FAILED(m_d2dFactory->CreatePathGeometry(geo.GetAddressOf()))) return;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(geo->Open(sink.GetAddressOf()))) return;
        sink->BeginFigure(D2D1::Point2F(x1, y1), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(x2, y2));
        sink->AddLine(D2D1::Point2F(x3, y3));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) m_rt->FillGeometry(geo.Get(), m_fgBrush.Get());
    };

    if (kind == 0) {
        m_rt->FillRectangle(D2D1::RectF(cx - 7.0f, cy - 6.5f, cx - 4.5f, cy + 6.5f), m_fgBrush.Get());
        drawTri(cx + 6.5f, cy - 6.5f, cx + 6.5f, cy + 6.5f, cx - 3.5f, cy);
    } else if (kind == 1) {
        drawTri(cx - 5.0f, cy - 7.5f, cx - 5.0f, cy + 7.5f, cx + 7.5f, cy);
    } else if (kind == 2) {
        m_rt->FillRectangle(D2D1::RectF(cx - 5.5f, cy - 7.0f, cx - 1.5f, cy + 7.0f), m_fgBrush.Get());
        m_rt->FillRectangle(D2D1::RectF(cx + 1.5f, cy - 7.0f, cx + 5.5f, cy + 7.0f), m_fgBrush.Get());
    } else {
        drawTri(cx - 6.5f, cy - 6.5f, cx - 6.5f, cy + 6.5f, cx + 3.5f, cy);
        m_rt->FillRectangle(D2D1::RectF(cx + 4.5f, cy - 6.5f, cx + 7.0f, cy + 6.5f), m_fgBrush.Get());
    }
}

void NotchMod::Render(bool force) {
    if (!m_enabled || !m_hwnd) return;
    MediaSnapshot snap = m_media ? m_media->GetSnapshot() : MediaSnapshot{};

    UINT wantPoll = (snap.hasSession && snap.isPlaying) ? 350u : 2000u;
    if (wantPoll != m_pollIntervalMs && m_hwnd) {
        m_pollIntervalMs = wantPoll;
        SetTimer(m_hwnd, TIMER_POLL, m_pollIntervalMs, nullptr);
    }

    std::wstring sig = snap.title + L"|" + snap.currentLyric + L"|" + snap.nextLyric;
    int progBucket = static_cast<int>(snap.progress * 100.0);
    if (!force && !m_animTimer && sig == m_lastRenderedText &&
        snap.isPlaying == m_lastPlaying && progBucket == m_lastProgBucket &&
        snap.artVersion == m_lastArtSig) {
        return;
    }
    m_lastRenderedText = sig;
    m_lastPlaying = snap.isPlaying;
    m_lastProgBucket = progBucket;
    m_lastArtSig = snap.artVersion;

    UpdateAlbumArt(snap);

    int pxW = std::clamp(static_cast<int>(std::lround(m_curW * m_scale)), 128, m_surfW);
    int pxH = std::clamp(static_cast<int>(std::lround(m_curH * m_scale)), 28, m_surfH);
    const RECT& monRc = m_monitorRect;
    int monW = monRc.right - monRc.left;
    int dstX = monRc.left + (monW - pxW) / 2;
    int dstY = monRc.top + static_cast<int>(std::lround(6.0f * m_scale));

    RECT bind{ 0, 0, pxW, pxH };
    if (FAILED(m_rt->BindDC(m_memDC, &bind))) return;

    m_rt->BeginDraw();
    m_rt->Clear(D2D1::ColorF(0, 0, 0, 0));

    float rad = m_curH < 52.0f ? m_curH * 0.5f : 20.0f;
    m_rt->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(0, 0, m_curW, m_curH), rad, rad),
        m_bgBrush.Get());

    if (!m_hovered && m_curH < 60.0f) {
        m_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(18.0f, m_curH * 0.5f), 4.5f, 4.5f),
            snap.isPlaying ? m_accBrush.Get() : m_dimBrush.Get());
        std::wstring label = !snap.currentLyric.empty() ? snap.currentLyric :
                             (!snap.title.empty() ? snap.title : L"LiteShell");
        m_rt->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), m_fontSmall.Get(),
            D2D1::RectF(32.0f, (m_curH - 17.0f) * 0.5f, m_curW - 18.0f, m_curH - 4.0f), m_fgBrush.Get(),
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (snap.hasSession) {
            float pw = (m_curW - 36.0f) * static_cast<float>(snap.progress);
            m_rt->FillRectangle(D2D1::RectF(18.0f, m_curH - 4.0f, 18.0f + pw, m_curH - 2.0f), m_accBrush.Get());
        }
    } else {
        const wchar_t* tabs[3] = { L"Music", L"Clipboard", L"GIF / Video" };
        const float tabX[3] = { 18.0f, 130.0f, 244.0f };
        const float tabW[3] = { 104.0f, 106.0f, 114.0f };
        for (int i = 0; i < 3; ++i) {
            D2D1_RECT_F tr = D2D1::RectF(tabX[i], 10.0f, tabX[i] + tabW[i], 33.0f);
            if (m_tab == i) {
                m_rt->FillRoundedRectangle(D2D1::RoundedRect(tr, 9.0f, 9.0f), m_accBrush.Get());
            }
            m_rt->DrawTextW(tabs[i], static_cast<UINT32>(wcslen(tabs[i])), m_fontSmall.Get(),
                D2D1::RectF(tabX[i] + 12.0f, 13.0f, tabX[i] + tabW[i] - 6.0f, 32.0f), m_fgBrush.Get());
        }

        if (m_tab == 0) {
            float textLeft = 18.0f;
            if (m_artBrush) {
                const D2D1_ROUNDED_RECT artRc = D2D1::RoundedRect(
                    D2D1::RectF(18.0f, 46.0f, 18.0f + ART_DIP_SZ, 46.0f + ART_DIP_SZ), 8.0f, 8.0f);
                m_artBrush->SetTransform(D2D1::Matrix3x2F::Translation(18.0f, 46.0f));
                m_rt->FillRoundedRectangle(artRc, m_artBrush.Get());
                m_dimBrush->SetOpacity(0.35f);
                m_rt->DrawRoundedRectangle(artRc, m_dimBrush.Get(), 1.0f);
                m_dimBrush->SetOpacity(0.88f);
                textLeft = 84.0f;
            }

            std::wstring head = snap.title.empty() ? L"Nothing playing" : snap.title;
            m_rt->DrawTextW(head.c_str(), static_cast<UINT32>(head.size()), m_fontTitle.Get(),
                D2D1::RectF(textLeft, 44.0f, m_curW - 18.0f, 65.0f), m_fgBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            if (!snap.artist.empty()) {
                m_rt->DrawTextW(snap.artist.c_str(), static_cast<UINT32>(snap.artist.size()), m_fontSmall.Get(),
                    D2D1::RectF(textLeft, 64.0f, m_curW - 18.0f, 82.0f), m_dimBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            std::wstring lyr = !snap.currentLyric.empty() ? snap.currentLyric : L"Lyrics sync automatically";
            m_rt->DrawTextW(lyr.c_str(), static_cast<UINT32>(lyr.size()), m_fontSmall.Get(),
                D2D1::RectF(textLeft, 85.0f, m_curW - 18.0f, 104.0f), m_accBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

            float cx = m_curW * 0.5f;
            m_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, 128.0f), 17.0f, 17.0f), m_accBrush.Get());
            DrawTransportIcon(cx - 52.0f, 128.0f, 0);
            DrawTransportIcon(cx, 128.0f, snap.isPlaying ? 2 : 1);
            DrawTransportIcon(cx + 52.0f, 128.0f, 3);
        } else if (m_tab == 1) {
            if (m_clips.empty()) {
                const wchar_t* empty = L"Copy any text to store it here";
                m_rt->DrawTextW(empty, static_cast<UINT32>(wcslen(empty)), m_fontSmall.Get(),
                    D2D1::RectF(18.0f, 54.0f, m_curW - 18.0f, 76.0f), m_dimBrush.Get());
            } else {
                for (size_t i = 0; i < std::min<size_t>(4, m_clips.size()); ++i) {
                    float ry = 44.0f + i * 26.0f;
                    m_rt->DrawTextW(m_clips[i].c_str(), static_cast<UINT32>(m_clips[i].size()),
                        m_fontSmall.Get(), D2D1::RectF(18.0f, ry, m_curW - 18.0f, ry + 22.0f),
                        m_fgBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
        } else {
            if (!m_gifFrames.empty()) {
                size_t idx = m_gifIdx % m_gifFrames.size();
                const auto& gf = m_gifFrames[idx];
                if (idx != m_uploadedGifIdx || !m_gifBmp) {
                    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                        static_cast<float>(m_dpi), static_cast<float>(m_dpi));
                    m_gifBmp.Reset();
                    m_rt->CreateBitmap(D2D1::SizeU(gf.w, gf.h), gf.bgra.data(), gf.w * 4, &bp, m_gifBmp.GetAddressOf());
                    m_uploadedGifIdx = idx;
                }
                if (m_gifBmp) {
                    float dw = static_cast<float>(gf.w) / m_scale;
                    float dh = static_cast<float>(gf.h) / m_scale;
                    float ox = (m_curW - dw) * 0.5f;
                    m_rt->DrawBitmap(m_gifBmp.Get(), D2D1::RectF(ox, 50.0f, ox + dw, 50.0f + dh));
                }
            } else if (m_isVideo) {
                float ox = (m_curW - VID_DIP_W) * 0.5f;
                D2D1_RECT_F frameRect = D2D1::RectF(ox, 50.0f, ox + VID_DIP_W, 50.0f + VID_DIP_H);
                m_rt->FillRoundedRectangle(D2D1::RoundedRect(frameRect, 8.0f, 8.0f), m_bgBrush.Get());
                if (!m_videoReady && m_fontSmall) {
                    const wchar_t* msg = L"Loading clip...";
                    m_fontSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    m_rt->DrawTextW(msg, static_cast<UINT32>(wcslen(msg)), m_fontSmall.Get(),
                        D2D1::RectF(ox, 85.0f, ox + VID_DIP_W, 108.0f), m_dimBrush.Get());
                    m_fontSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                }
            } else {
                const wchar_t* hint = L"Open Mod Hub or tray menu -> Set Notch GIF/Video";
                m_rt->DrawTextW(hint, static_cast<UINT32>(wcslen(hint)), m_fontSmall.Get(),
                    D2D1::RectF(18.0f, 74.0f, m_curW - 18.0f, 98.0f), m_dimBrush.Get());
            }
        }
    }

    if (FAILED(m_rt->EndDraw())) return;
    POINT dst{ dstX, dstY }, src{ 0, 0 };
    SIZE sz{ pxW, pxH };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, nullptr, &dst, &sz, m_memDC, &src, 0, &bf, ULW_ALPHA);
}

void NotchMod::Shutdown() {
    ClearMedia();
    if (m_hwnd) {
        RemoveClipboardFormatListener(m_hwnd);
        KillTimer(m_hwnd, TIMER_ANIM);
        KillTimer(m_hwnd, TIMER_POLL);
        KillTimer(m_hwnd, TIMER_HOVER_CHECK);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
    if (m_dib) DeleteObject(m_dib);
    if (m_memDC) DeleteDC(m_memDC);
    m_artBrush.Reset();
    m_artBmp.Reset();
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
        if (g_notch->m_hoverWatchTimer) {
            KillTimer(hwnd, TIMER_HOVER_CHECK);
            g_notch->m_hoverWatchTimer = false;
        }
        if (!g_notch->m_trackingLeave) {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            g_notch->m_trackingLeave = true;
        }
        if (!g_notch->m_hovered) {
            g_notch->m_hovered = true;
            g_notch->m_tgtW = EXPANDED_W;
            g_notch->m_tgtH = EXPANDED_H;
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
    case WM_MOUSELEAVE: {
        g_notch->m_trackingLeave = false;
        POINT pt{};
        RECT rc{};
        if (GetCursorPos(&pt) && GetWindowRect(hwnd, &rc) && PtInRect(&rc, pt)) {
            if (!g_notch->m_hoverWatchTimer) {
                g_notch->m_hoverWatchTimer = true;
                SetTimer(hwnd, TIMER_HOVER_CHECK, 60, nullptr);
            }
            return 0;
        }
        g_notch->CollapseNotch();
        return 0;
    }
    case WM_LBUTTONDOWN:
        g_notch->OnClick(
            static_cast<float>(GET_X_LPARAM(lp)) / g_notch->m_scale,
            static_cast<float>(GET_Y_LPARAM(lp)) / g_notch->m_scale);
        return 0;
    case WM_CLIPBOARDUPDATE:
        g_notch->OnClipboardUpdate();
        if (g_notch->m_hovered && g_notch->m_tab == 1) g_notch->Render(true);
        return 0;
    case WM_DPICHANGED:
        g_notch->UpdateDpi();
        g_notch->Render(true);
        return 0;
    case WM_DISPLAYCHANGE:
        g_notch->RepositionForMonitor();
        return 0;
    case WorkerIpc::WM_WORKER_READY:
        if (!WorkerIpc::IsWorkerAlive(g_notch->m_workerProc)) return 0;
        g_notch->m_workerHwnd = reinterpret_cast<HWND>(wp);
        g_notch->UpdateVideoWindow();
        return 0;
    case WorkerIpc::WM_WORKER_CANPLAY:
        g_notch->m_videoReady = true;
        g_notch->Render(true);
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
        } else if (wp == TIMER_VID_RELEASE) {
            if (!g_notch->m_hovered || g_notch->m_tab != 2 || !g_notch->m_enabled) {
                g_notch->ReleaseVideoWorker();
            }
        } else if (wp == TIMER_HOVER_CHECK) {
            POINT pt{};
            RECT rc{};
            if (!GetCursorPos(&pt) || !GetWindowRect(hwnd, &rc) || !PtInRect(&rc, pt)) {
                KillTimer(hwnd, TIMER_HOVER_CHECK);
                g_notch->m_hoverWatchTimer = false;
                g_notch->CollapseNotch();
            }
        }
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
