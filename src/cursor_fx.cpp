#include "cursor_fx.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
constexpr UINT WM_CURSOR_WAKE = WM_APP + 20;
constexpr UINT_PTR TIMER_ANIM      = 1;
constexpr UINT_PTR TIMER_IDLE_FREE = 2;
constexpr double PI = 3.14159265358979323846;

CursorFxMod* g_fx = nullptr;
int g_virtX = 0, g_virtY = 0, g_virtW = 0, g_virtH = 0;
int g_reqW = 0, g_reqH = 0;
int g_peakSurfPixels = 0;
bool g_windowVisible = false;
bool g_idleFreeArmed = false;

D2D1_COLOR_F ToColorF(COLORREF c, float a) {
    return D2D1::ColorF(
        static_cast<float>(GetRValue(c)) / 255.0f,
        static_cast<float>(GetGValue(c)) / 255.0f,
        static_cast<float>(GetBValue(c)) / 255.0f,
        a);
}
} // namespace

bool CursorFxMod::Start(HINSTANCE inst, bool enabled, int blurStrength, int animStyle,
                        bool potatoMode, COLORREF accentColor) {
    g_fx = this;
    m_inst = inst;
    m_enabled = enabled;
    m_blurStrength = std::clamp(blurStrength, 1, 3);
    m_animStyle = std::clamp(animStyle, 0, 2);
    m_potatoMode = potatoMode;
    m_accentColor = accentColor & 0x00FFFFFFu;

    g_reqW = 0;
    g_reqH = 0;
    g_peakSurfPixels = 0;
    g_windowVisible = false;
    g_idleFreeArmed = false;

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2dFactory.GetAddressOf()))) {
        return false;
    }

    m_memDC = CreateCompatibleDC(nullptr);

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellCursorFx";
    RegisterClassExW(&wc);

    m_screenW = std::max(320, GetSystemMetrics(SM_CXSCREEN));
    m_screenH = std::max(240, GetSystemMetrics(SM_CYSCREEN));
    g_virtX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    g_virtY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    g_virtW = std::max(m_screenW, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    g_virtH = std::max(m_screenH, GetSystemMetrics(SM_CYVIRTUALSCREEN));

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP,
        0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
    if (!m_hwnd) return false;

    EnsureOverlaySurface();
    UpdateHook();
    return true;
}

void CursorFxMod::EnsureOverlaySurface() {
    m_screenW = std::max(320, GetSystemMetrics(SM_CXSCREEN));
    m_screenH = std::max(240, GetSystemMetrics(SM_CYSCREEN));
    g_virtX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    g_virtY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    g_virtW = std::max(m_screenW, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    g_virtH = std::max(m_screenH, GetSystemMetrics(SM_CYVIRTUALSCREEN));

    m_dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : GetDpiForSystem();
    if (m_dpi == 0) m_dpi = 96;
    m_scale = static_cast<float>(m_dpi) / 96.0f;

    if (!m_rt && m_d2dFactory) {
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (SUCCEEDED(m_d2dFactory->CreateDCRenderTarget(&props, m_rt.GetAddressOf()))) {
            m_rt->CreateSolidColorBrush(ToColorF(m_accentColor, 1.0f), m_accentBrush.GetAddressOf());
            m_rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f), m_coreBrush.GetAddressOf());
            m_cursorBmp.Reset();
            m_cachedCursor = nullptr;
        }
    }
    if (m_rt) m_rt->SetDpi(static_cast<float>(m_dpi), static_cast<float>(m_dpi));

    if (g_reqW <= 0 || g_reqH <= 0) return;

    int wantW = std::clamp(((g_reqW + 63) & ~63), 64, g_virtW);
    int wantH = std::clamp(((g_reqH + 63) & ~63), 64, g_virtH);
    if (m_dib && m_surfW >= wantW && m_surfH >= wantH) return;

    int allocW = std::clamp(std::max(wantW, m_surfW), 64, g_virtW);
    int allocH = std::clamp(std::max(wantH, m_surfH), 64, g_virtH);

    if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
    if (m_dib) DeleteObject(m_dib);
    m_dib = nullptr;
    m_oldBmp = nullptr;
    m_bits = nullptr;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = allocW;
    bmi.bmiHeader.biHeight = -allocH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    m_dib = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
    if (m_dib) {
        m_oldBmp = static_cast<HBITMAP>(SelectObject(m_memDC, m_dib));
        m_surfW = allocW;
        m_surfH = allocH;
        g_peakSurfPixels = std::max(g_peakSurfPixels, allocW * allocH);
    } else {
        m_surfW = 0;
        m_surfH = 0;
    }
}

void CursorFxMod::UpdateHook() {
    if (m_enabled && !m_hook) {
        m_hook = SetWindowsHookExW(WH_MOUSE_LL, MouseHookProc, m_inst, 0);
    } else if (!m_enabled && m_hook) {
        UnhookWindowsHookEx(m_hook);
        m_hook = nullptr;
    }
}

void CursorFxMod::SetEnabled(bool enabled) {
    m_enabled = enabled;
    UpdateHook();
    if (!m_hwnd) return;
    if (!enabled) {
        m_demoActive = false;
        if (m_animRunning) {
            KillTimer(m_hwnd, TIMER_ANIM);
            m_animRunning = false;
        }
        if (g_idleFreeArmed) {
            KillTimer(m_hwnd, TIMER_IDLE_FREE);
            g_idleFreeArmed = false;
        }
        ClearOverlay();
        if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
        if (m_dib) DeleteObject(m_dib);
        m_dib = nullptr;
        m_oldBmp = nullptr;
        m_bits = nullptr;
        m_surfW = 0;
        m_surfH = 0;
    }
}

void CursorFxMod::SetBlurStrength(int strength) {
    m_blurStrength = std::clamp(strength, 1, 3);
}

void CursorFxMod::SetAnimStyle(int style) {
    m_animStyle = std::clamp(style, 0, 2);
}

void CursorFxMod::SetPotatoMode(bool potato) {
    m_potatoMode = potato;
    if (m_animRunning && m_hwnd) {
        SetTimer(m_hwnd, TIMER_ANIM, m_potatoMode ? 33 : 16, nullptr);
    }
}

void CursorFxMod::UpdateAccentBrush() {
    if (m_accentBrush) m_accentBrush->SetColor(ToColorF(m_accentColor, 1.0f));
}

void CursorFxMod::SetAccentColor(COLORREF color) {
    m_accentColor = color & 0x00FFFFFFu;
    UpdateAccentBrush();
}

void CursorFxMod::PushSample(int x, int y, ULONGLONG t) {
    uint32_t idx = m_ringWrite.load(std::memory_order_relaxed);
    m_ring[idx & RING_MASK] = { x, y, t };
    m_ringWrite.store(idx + 1, std::memory_order_release);
}

void CursorFxMod::PushClick(int x, int y, ULONGLONG t) {
    uint32_t idx = m_clickWrite.load(std::memory_order_relaxed);
    m_clicks[idx & CLICK_MASK] = { x, y, t };
    m_clickWrite.store(idx + 1, std::memory_order_release);
}

void CursorFxMod::WakeAnimation() {
    if (!m_hwnd || !m_enabled) return;
    if (g_idleFreeArmed) {
        KillTimer(m_hwnd, TIMER_IDLE_FREE);
        g_idleFreeArmed = false;
    }
    if (!m_animRunning) {
        m_animRunning = true;
        SetTimer(m_hwnd, TIMER_ANIM, m_potatoMode ? 33 : 16, nullptr);
    }
}

void CursorFxMod::TriggerDemo() {
    if (!m_enabled || !m_hwnd) {
        m_enabled = true;
        UpdateHook();
    }
    m_demoActive = true;
    m_demoStart = GetTickCount64();
    m_demoLastSample = 0;
    m_demoRippleFired = false;
    WakeAnimation();
}

void CursorFxMod::RefreshCursorBitmap() {
    if (!m_rt) return;
    CURSORINFO ci{ sizeof(ci) };
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return;
    if (ci.hCursor == m_cachedCursor && m_cursorBmp) return;

    ICONINFO ii{};
    if (!GetIconInfo(ci.hCursor, &ii)) return;
    m_hotX = static_cast<float>(ii.xHotspot);
    m_hotY = static_cast<float>(ii.yHotspot);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);

    int cw = std::clamp(GetSystemMetrics(SM_CXCURSOR), 24, 64);
    int ch = std::clamp(GetSystemMetrics(SM_CYCURSOR), 24, 64);

    auto makeDib = [&](void*& outBits, HDC& outDc, HBITMAP& outBmp, HBITMAP& outOld, BYTE fillVal) {
        outDc = CreateCompatibleDC(nullptr);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = cw;
        bmi.bmiHeader.biHeight = -ch;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        outBmp = CreateDIBSection(outDc, &bmi, DIB_RGB_COLORS, &outBits, nullptr, 0);
        outOld = static_cast<HBITMAP>(SelectObject(outDc, outBmp));
        std::memset(outBits, fillVal, static_cast<size_t>(cw) * ch * 4);
    };

    void *wBits = nullptr, *bBits = nullptr;
    HDC wDc = nullptr, bDc = nullptr;
    HBITMAP wBmp = nullptr, bBmp = nullptr, wOld = nullptr, bOld = nullptr;
    makeDib(wBits, wDc, wBmp, wOld, 0xFF);
    makeDib(bBits, bDc, bBmp, bOld, 0x00);

    DrawIconEx(wDc, 0, 0, ci.hCursor, cw, ch, 0, nullptr, DI_NORMAL);
    DrawIconEx(bDc, 0, 0, ci.hCursor, cw, ch, 0, nullptr, DI_NORMAL);

    const size_t pixels = static_cast<size_t>(cw) * ch;
    std::vector<BYTE> out(pixels * 4);
    const auto* wp = static_cast<const BYTE*>(wBits);
    const auto* bp = static_cast<const BYTE*>(bBits);

    for (size_t i = 0; i < pixels; ++i) {
        size_t o = i * 4;
        int dB = static_cast<int>(wp[o + 0]) - static_cast<int>(bp[o + 0]);
        int dG = static_cast<int>(wp[o + 1]) - static_cast<int>(bp[o + 1]);
        int dR = static_cast<int>(wp[o + 2]) - static_cast<int>(bp[o + 2]);
        int avg = (dB + dG + dR) / 3;
        int a = std::clamp(255 - avg, 0, 255);
        out[o + 0] = static_cast<BYTE>(std::min<int>(bp[o + 0], a));
        out[o + 1] = static_cast<BYTE>(std::min<int>(bp[o + 1], a));
        out[o + 2] = static_cast<BYTE>(std::min<int>(bp[o + 2], a));
        out[o + 3] = static_cast<BYTE>(a);
    }

    SelectObject(wDc, wOld); DeleteObject(wBmp); DeleteDC(wDc);
    SelectObject(bDc, bOld); DeleteObject(bBmp); DeleteDC(bDc);

    D2D1_BITMAP_PROPERTIES bpProps = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(m_dpi), static_cast<float>(m_dpi));
    m_cursorBmp.Reset();
    if (SUCCEEDED(m_rt->CreateBitmap(D2D1::SizeU(static_cast<UINT>(cw), static_cast<UINT>(ch)),
            out.data(), static_cast<UINT>(cw * 4), &bpProps, m_cursorBmp.GetAddressOf()))) {
        m_cachedCursor = ci.hCursor;
        m_curBmpW = static_cast<UINT>(cw);
        m_curBmpH = static_cast<UINT>(ch);
    }
}

void CursorFxMod::ClearOverlay() {
    if (!m_hwnd) return;
    if (g_windowVisible) {
        ShowWindow(m_hwnd, SW_HIDE);
        g_windowVisible = false;
    }
    m_dirtyCleared = true;
    if (m_enabled && (m_dib || g_peakSurfPixels > 512 * 512) && !g_idleFreeArmed) {
        SetTimer(m_hwnd, TIMER_IDLE_FREE, 2500, nullptr);
        g_idleFreeArmed = true;
    }
}

void CursorFxMod::RenderFrame() {
    if (!m_hwnd) return;

    const ULONGLONG now = GetTickCount64();

    // Synthesize smooth Test FX arc clearly across upper/right primary screen region
    if (m_demoActive) {
        ULONGLONG dt = now - m_demoStart;
        if (dt <= 720) {
            double p = static_cast<double>(dt) / 720.0;
            double sx = m_screenW * 0.18 + (m_screenW * 0.66) * p;
            double sy = m_screenH * 0.24 - std::sin(p * PI) * (m_screenH * 0.14) + p * (m_screenH * 0.10);
            if (m_demoLastSample == 0 || (now - m_demoLastSample) >= 8) {
                PushSample(static_cast<int>(sx), static_cast<int>(sy), now);
                m_demoLastSample = now;
            }
            if (dt >= 480 && !m_demoRippleFired) {
                PushClick(static_cast<int>(sx), static_cast<int>(sy), now);
                m_demoRippleFired = true;
            }
        } else {
            m_demoActive = false;
        }
    }

    const ULONGLONG trailMs   = (m_blurStrength == 1) ? 120ULL : (m_blurStrength == 2 ? 190ULL : 280ULL);
    const ULONGLONG rippleMs  = 560ULL;
    const float maxRibbonW    = (m_blurStrength == 1) ? 6.0f : (m_blurStrength == 2 ? 10.0f : 15.0f);
    const float maxGhostAlpha = (m_blurStrength == 1) ? 0.28f : (m_blurStrength == 2 ? 0.42f : 0.56f);

    uint32_t wIdx = m_ringWrite.load(std::memory_order_acquire);
    Sample trail[RING_SIZE]{};
    size_t tCount = 0;
    for (size_t i = RING_SIZE; i > 0; --i) {
        uint32_t idx = wIdx - static_cast<uint32_t>(i);
        const Sample& s = m_ring[idx & RING_MASK];
        if (s.t == 0 || now < s.t || (now - s.t) > trailMs) continue;
        trail[tCount++] = s;
    }

    uint32_t cwIdx = m_clickWrite.load(std::memory_order_acquire);
    Sample activeClicks[CLICK_SIZE]{};
    size_t cCount = 0;
    if (m_animStyle >= 1) {
        for (size_t i = 0; i < CLICK_SIZE; ++i) {
            const Sample& c = m_clicks[(cwIdx - 1 - static_cast<uint32_t>(i)) & CLICK_MASK];
            if (c.t != 0 && now >= c.t && (now - c.t) <= rippleMs) {
                activeClicks[cCount++] = c;
            }
        }
    }

    if (tCount == 0 && cCount == 0) {
        if (!m_demoActive) {
            ClearOverlay();
            KillTimer(m_hwnd, TIMER_ANIM);
            m_animRunning = false;
        }
        return;
    }

    // Ensure render target & DPI/metrics are live before computing tight bounds
    g_reqW = 0;
    g_reqH = 0;
    EnsureOverlaySurface();
    if (!m_rt) return;
    RefreshCursorBitmap();

    int minX = g_virtX + g_virtW;
    int minY = g_virtY + g_virtH;
    int maxX = g_virtX;
    int maxY = g_virtY;

    const int haloPad   = static_cast<int>(std::ceil(30.0f * m_scale));
    const int ripplePad = static_cast<int>(std::ceil(66.0f * m_scale));
    const int hotX      = static_cast<int>(std::floor(m_hotX));
    const int hotY      = static_cast<int>(std::floor(m_hotY));
    const int curW      = std::max<int>(32, static_cast<int>(m_curBmpW));
    const int curH      = std::max<int>(32, static_cast<int>(m_curBmpH));

    for (size_t i = 0; i < tCount; ++i) {
        int x = trail[i].x;
        int y = trail[i].y;
        minX = std::min(minX, std::min(x - hotX - 4, x - haloPad));
        minY = std::min(minY, std::min(y - hotY - 4, y - haloPad));
        maxX = std::max(maxX, std::max(x - hotX + curW + 4, x + haloPad));
        maxY = std::max(maxY, std::max(y - hotY + curH + 4, y + haloPad));
    }
    for (size_t i = 0; i < cCount; ++i) {
        int x = activeClicks[i].x;
        int y = activeClicks[i].y;
        minX = std::min(minX, x - ripplePad);
        minY = std::min(minY, y - ripplePad);
        maxX = std::max(maxX, x + ripplePad);
        maxY = std::max(maxY, y + ripplePad);
    }

    minX = std::clamp(minX, g_virtX, g_virtX + g_virtW);
    minY = std::clamp(minY, g_virtY, g_virtY + g_virtH);
    maxX = std::clamp(maxX, g_virtX, g_virtX + g_virtW);
    maxY = std::clamp(maxY, g_virtY, g_virtY + g_virtH);

    int boxW = maxX - minX;
    int boxH = maxY - minY;
    if (boxW <= 0 || boxH <= 0) {
        ClearOverlay();
        return;
    }

    g_reqW = boxW;
    g_reqH = boxH;
    EnsureOverlaySurface();
    if (!m_dib || !m_rt) return;

    RECT bind{ 0, 0, boxW, boxH };
    if (FAILED(m_rt->BindDC(m_memDC, &bind))) return;

    m_rt->BeginDraw();
    m_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    m_rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    m_rt->SetTransform(D2D1::Matrix3x2F::Translation(
        -static_cast<float>(minX) / m_scale,
        -static_cast<float>(minY) / m_scale));

    // 1. Tapered tinted motion-blur ribbon
    if (tCount >= 2) {
        for (size_t i = 1; i < tCount; ++i) {
            float age0 = static_cast<float>(now - trail[i - 1].t) / static_cast<float>(trailMs);
            float age1 = static_cast<float>(now - trail[i].t) / static_cast<float>(trailMs);
            float life = std::clamp(1.0f - (age0 + age1) * 0.5f, 0.0f, 1.0f);
            float x0 = static_cast<float>(trail[i - 1].x) / m_scale;
            float y0 = static_cast<float>(trail[i - 1].y) / m_scale;
            float x1 = static_cast<float>(trail[i].x) / m_scale;
            float y1 = static_cast<float>(trail[i].y) / m_scale;
            float width = std::max(1.2f, maxRibbonW * life * life);
            m_accentBrush->SetOpacity(life * life * (0.28f + 0.08f * m_blurStrength));
            m_rt->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), m_accentBrush.Get(), width);
        }
    }

    // 2. Tapered ghost-cursor afterimages
    if (tCount >= 1) {
        size_t stride = (m_blurStrength == 3) ? 1 : (m_blurStrength == 2 ? 2 : 3);
        float drawW = static_cast<float>(m_curBmpW) / m_scale;
        float drawH = static_cast<float>(m_curBmpH) / m_scale;
        float offX = m_hotX / m_scale;
        float offY = m_hotY / m_scale;
        for (size_t i = 0; i < tCount; i += stride) {
            float age = static_cast<float>(now - trail[i].t) / static_cast<float>(trailMs);
            float life = std::clamp(1.0f - age, 0.0f, 1.0f);
            float px = static_cast<float>(trail[i].x) / m_scale;
            float py = static_cast<float>(trail[i].y) / m_scale;
            float op = life * life * maxGhostAlpha;
            if (m_cursorBmp && op > 0.02f) {
                D2D1_RECT_F dr = D2D1::RectF(px - offX, py - offY, px - offX + drawW, py - offY + drawH);
                m_rt->DrawBitmap(m_cursorBmp.Get(), dr, op, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            } else if (op > 0.02f) {
                m_coreBrush->SetOpacity(op);
                m_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, py), 4.0f * life, 4.0f * life), m_coreBrush.Get());
            }
        }
    }

    // 3. Hover halo at trail head
    if (m_animStyle >= 2 && tCount > 0) {
        const Sample& head = trail[tCount - 1];
        float age = static_cast<float>(now - head.t) / static_cast<float>(trailMs);
        float life = std::clamp(1.0f - age, 0.0f, 1.0f);
        float hx = static_cast<float>(head.x) / m_scale;
        float hy = static_cast<float>(head.y) / m_scale;
        float hr = 14.0f + (1.0f - life) * 10.0f;
        m_accentBrush->SetOpacity(0.55f * life);
        m_rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy), hr, hr), m_accentBrush.Get(), 2.2f);
    }

    // 4. Expanding click ripples
    for (size_t i = 0; i < cCount; ++i) {
        const Sample& c = activeClicks[i];
        ULONGLONG ageMs = now - c.t;
        float p = static_cast<float>(ageMs) / static_cast<float>(rippleMs);
        float ease = 1.0f - (1.0f - p) * (1.0f - p);
        float r = 6.0f + ease * 54.0f;
        float cx = static_cast<float>(c.x) / m_scale;
        float cy = static_cast<float>(c.y) / m_scale;
        m_accentBrush->SetOpacity((1.0f - p) * (1.0f - p) * 0.85f);
        m_rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), m_accentBrush.Get(), 2.6f * (1.0f - 0.5f * p));
    }

    m_accentBrush->SetOpacity(1.0f);
    m_coreBrush->SetOpacity(0.95f);
    m_rt->SetTransform(D2D1::Matrix3x2F::Identity());

    if (FAILED(m_rt->EndDraw())) return;
    POINT dst{ minX, minY }, src{ 0, 0 };
    SIZE sz{ boxW, boxH };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, nullptr, &dst, &sz, m_memDC, &src, 0, &bf, ULW_ALPHA);
    if (!g_windowVisible) {
        SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        g_windowVisible = true;
    }
    m_dirtyCleared = false;
}

void CursorFxMod::Shutdown() {
    if (m_hook) {
        UnhookWindowsHookEx(m_hook);
        m_hook = nullptr;
    }
    if (m_hwnd) {
        KillTimer(m_hwnd, TIMER_ANIM);
        KillTimer(m_hwnd, TIMER_IDLE_FREE);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
    if (m_dib) DeleteObject(m_dib);
    if (m_memDC) DeleteDC(m_memDC);
    m_dib = nullptr;
    m_oldBmp = nullptr;
    m_memDC = nullptr;
    m_bits = nullptr;
    m_surfW = 0;
    m_surfH = 0;
    m_cursorBmp.Reset();
    m_accentBrush.Reset();
    m_coreBrush.Reset();
    m_rt.Reset();
    m_d2dFactory.Reset();
    g_windowVisible = false;
    g_idleFreeArmed = false;
    g_reqW = 0;
    g_reqH = 0;
    g_peakSurfPixels = 0;
    g_fx = nullptr;
}

LRESULT CALLBACK CursorFxMod::MouseHookProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && g_fx && g_fx->m_enabled) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        if (ms) {
            ULONGLONG now = GetTickCount64();
            bool interesting = false;
            if (wp == WM_MOUSEMOVE) {
                g_fx->PushSample(ms->pt.x, ms->pt.y, now);
                interesting = true;
            } else if ((wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN) && g_fx->m_animStyle >= 1) {
                g_fx->PushClick(ms->pt.x, ms->pt.y, now);
                interesting = true;
            }
            if (interesting && !g_fx->m_wakePosted.exchange(true, std::memory_order_relaxed)) {
                PostMessageW(g_fx->m_hwnd, WM_CURSOR_WAKE, 0, 0);
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

LRESULT CALLBACK CursorFxMod::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_fx) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_CURSOR_WAKE:
        g_fx->m_wakePosted.store(false, std::memory_order_relaxed);
        g_fx->WakeAnimation();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_ANIM) {
            g_fx->RenderFrame();
        } else if (wp == TIMER_IDLE_FREE) {
            KillTimer(hwnd, TIMER_IDLE_FREE);
            g_idleFreeArmed = false;
            if (!g_fx->m_animRunning && !g_fx->m_demoActive) {
                if (g_fx->m_oldBmp && g_fx->m_memDC) SelectObject(g_fx->m_memDC, g_fx->m_oldBmp);
                if (g_fx->m_dib) DeleteObject(g_fx->m_dib);
                g_fx->m_dib = nullptr;
                g_fx->m_oldBmp = nullptr;
                g_fx->m_bits = nullptr;
                g_fx->m_surfW = 0;
                g_fx->m_surfH = 0;
                if (g_peakSurfPixels > 512 * 512) {
                    g_fx->m_cursorBmp.Reset();
                    g_fx->m_accentBrush.Reset();
                    g_fx->m_coreBrush.Reset();
                    g_fx->m_rt.Reset();
                    g_fx->m_cachedCursor = nullptr;
                    g_peakSurfPixels = 0;
                    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
                }
            }
        }
        return 0;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        g_fx->m_cachedCursor = nullptr;
        g_reqW = 0;
        g_reqH = 0;
        g_fx->EnsureOverlaySurface();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
