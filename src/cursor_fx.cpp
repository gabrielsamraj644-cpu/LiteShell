#include "cursor_fx.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace {
constexpr UINT WM_APP_WAKE  = WM_APP + 20;
constexpr UINT WM_APP_CLICK = WM_APP + 21;
constexpr UINT_PTR TIMER_ID = 1;
constexpr int MAX_SURF_DIM  = 640;

CursorFxMod* g_fx = nullptr;
HWND g_fxHwnd = nullptr;
std::atomic<bool> g_fxEnabled{ false };
std::atomic<bool> g_wakeGuard{ false };
} // namespace

bool CursorFxMod::Start(HINSTANCE inst, bool enabled, int blurStrength, int animStyle, bool potatoMode) {
    g_fx = this;
    m_enabled = enabled;
    m_blurStrength = std::clamp(blurStrength, 1, 3);
    m_animStyle = std::clamp(animStyle, 0, 2);
    m_potatoMode = potatoMode;
    g_fxEnabled.store(enabled, std::memory_order_relaxed);

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2dFactory.GetAddressOf()))) {
        return false;
    }
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(m_d2dFactory->CreateDCRenderTarget(&props, m_rt.GetAddressOf()))) {
        return false;
    }
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.42f, 0.78f, 1.0f, 1.0f), m_rippleBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.60f, 0.86f, 1.0f, 0.55f), m_haloBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), m_fallbackBrush.GetAddressOf());

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellCursorFx";
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
    g_fxHwnd = m_hwnd;
    if (!m_hwnd) return false;

    m_memDC = CreateCompatibleDC(nullptr);
    EnsureSurface(256, 256);

    m_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseHookProc, inst, 0);
    return true;
}

void CursorFxMod::SetEnabled(bool enabled) {
    m_enabled = enabled;
    g_fxEnabled.store(enabled, std::memory_order_relaxed);
    if (!enabled) {
        m_trail.clear();
        m_ripples.clear();
        if (m_timerActive) {
            KillTimer(m_hwnd, TIMER_ID);
            m_timerActive = false;
        }
        ShowWindow(m_hwnd, SW_HIDE);
    }
}

void CursorFxMod::SetBlurStrength(int strength) {
    m_blurStrength = std::clamp(strength, 1, 3);
}

void CursorFxMod::SetAnimStyle(int animStyle) {
    m_animStyle = std::clamp(animStyle, 0, 2);
}

void CursorFxMod::SetPotatoMode(bool potato) {
    m_potatoMode = potato;
    if (m_timerActive) {
        KillTimer(m_hwnd, TIMER_ID);
        SetTimer(m_hwnd, TIMER_ID, m_potatoMode ? 33 : 16, nullptr);
    }
}

void CursorFxMod::Shutdown() {
    SetEnabled(false);
    if (m_mouseHook) {
        UnhookWindowsHookEx(m_mouseHook);
        m_mouseHook = nullptr;
    }
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
    if (m_dib) DeleteObject(m_dib);
    if (m_memDC) DeleteDC(m_memDC);
    m_dib = nullptr;
    m_memDC = nullptr;
    m_oldBmp = nullptr;
    m_cursorBmp.Reset();
    m_rippleBrush.Reset();
    m_haloBrush.Reset();
    m_fallbackBrush.Reset();
    m_rt.Reset();
    m_d2dFactory.Reset();
    g_fx = nullptr;
    g_fxHwnd = nullptr;
}

LRESULT CALLBACK CursorFxMod::MouseHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode >= 0 && g_fxEnabled.load(std::memory_order_relaxed) && g_fxHwnd) {
        auto* info = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
        if (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN) {
            PostMessageW(g_fxHwnd, WM_APP_CLICK,
                static_cast<WPARAM>(static_cast<intptr_t>(info->pt.x)),
                static_cast<LPARAM>(static_cast<intptr_t>(info->pt.y)));
        } else if (wParam == WM_MOUSEMOVE) {
            bool expected = false;
            if (g_wakeGuard.compare_exchange_strong(expected, true, std::memory_order_relaxed)) {
                PostMessageW(g_fxHwnd, WM_APP_WAKE, 0, 0);
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

LRESULT CALLBACK CursorFxMod::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_fx) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_APP_WAKE:
        g_wakeGuard.store(false, std::memory_order_relaxed);
        g_fx->WakeTimer();
        return 0;
    case WM_APP_CLICK:
        if (g_fx->m_enabled && g_fx->m_animStyle >= 1) {
            POINT pt{
                static_cast<LONG>(static_cast<intptr_t>(wp)),
                static_cast<LONG>(static_cast<intptr_t>(lp))
            };
            g_fx->m_ripples.push_back({ pt, GetTickCount64() });
            if (g_fx->m_ripples.size() > 6) g_fx->m_ripples.pop_front();
            g_fx->WakeTimer();
        }
        return 0;
    case WM_TIMER:
        if (wp == TIMER_ID) g_fx->OnTick();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void CursorFxMod::WakeTimer() {
    if (!m_enabled || m_timerActive) return;
    m_timerActive = true;
    SetTimer(m_hwnd, TIMER_ID, m_potatoMode ? 33 : 16, nullptr);
    OnTick();
}

void CursorFxMod::EnsureSurface(int w, int h) {
    w = std::clamp(w, 64, MAX_SURF_DIM);
    h = std::clamp(h, 64, MAX_SURF_DIM);
    if (w <= m_surfW && h <= m_surfH && m_dib) return;

    int newW = std::max(w, m_surfW);
    int newH = std::max(h, m_surfH);
    if (m_oldBmp && m_memDC) SelectObject(m_memDC, m_oldBmp);
    if (m_dib) DeleteObject(m_dib);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = newW;
    bmi.bmiHeader.biHeight = -newH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    m_dib = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
    m_oldBmp = static_cast<HBITMAP>(SelectObject(m_memDC, m_dib));
    m_surfW = newW;
    m_surfH = newH;
}

void CursorFxMod::EnsureCursorBitmap(HCURSOR hCur) {
    if (hCur == m_cachedCursor && m_cursorBmp) return;
    m_cachedCursor = hCur;
    m_cursorBmp.Reset();
    if (!hCur) return;

    ICONINFO ii{};
    if (!GetIconInfo(hCur, &ii)) return;
    m_hotX = static_cast<int>(ii.xHotspot);
    m_hotY = static_cast<int>(ii.yHotspot);

    BITMAP bm{};
    if (ii.hbmColor) {
        GetObjectW(ii.hbmColor, sizeof(bm), &bm);
    } else if (ii.hbmMask) {
        GetObjectW(ii.hbmMask, sizeof(bm), &bm);
        bm.bmHeight /= 2;
    }
    int cw = std::clamp(static_cast<int>(bm.bmWidth > 0 ? bm.bmWidth : 32), 16, 64);
    int ch = std::clamp(static_cast<int>(bm.bmHeight > 0 ? bm.bmHeight : 32), 16, 64);
    m_curW = cw;
    m_curH = ch;

    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);

    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = cw;
    bmi.bmiHeader.biHeight = -ch;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* px = nullptr;
    HBITMAP dib = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &px, nullptr, 0);
    if (dib && px) {
        HBITMAP old = static_cast<HBITMAP>(SelectObject(dc, dib));
        DrawIconEx(dc, 0, 0, hCur, cw, ch, 0, nullptr, DI_NORMAL);
        auto* bytes = static_cast<BYTE*>(px);
        bool hasAlpha = false;
        for (int i = 0; i < cw * ch; ++i) {
            if (bytes[i * 4 + 3] != 0) { hasAlpha = true; break; }
        }
        if (hasAlpha) {
            for (int i = 0; i < cw * ch; ++i) {
                BYTE a = bytes[i * 4 + 3];
                bytes[i * 4 + 0] = static_cast<BYTE>((bytes[i * 4 + 0] * a) / 255);
                bytes[i * 4 + 1] = static_cast<BYTE>((bytes[i * 4 + 1] * a) / 255);
                bytes[i * 4 + 2] = static_cast<BYTE>((bytes[i * 4 + 2] * a) / 255);
            }
            D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            m_rt->CreateBitmap(D2D1::SizeU(cw, ch), bytes, cw * 4, &bp, m_cursorBmp.GetAddressOf());
        }
        SelectObject(dc, old);
        DeleteObject(dib);
    }
    DeleteDC(dc);
}

void CursorFxMod::OnTick() {
    ULONGLONG now = GetTickCount64();
    POINT cur{};
    GetCursorPos(&cur);

    CURSORINFO ci{ sizeof(ci) };
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) {
        EnsureCursorBitmap(ci.hCursor);
    }

    if (m_trail.empty() || m_trail.back().pt.x != cur.x || m_trail.back().pt.y != cur.y) {
        if (!m_trail.empty()) {
            POINT prev = m_trail.back().pt;
            double dx = static_cast<double>(cur.x - prev.x);
            double dy = static_cast<double>(cur.y - prev.y);
            double dist = std::hypot(dx, dy);
            if (dist > 12.0 && !m_potatoMode) {
                int steps = std::min(5, static_cast<int>(dist / 12.0));
                for (int i = 1; i < steps; ++i) {
                    float t = static_cast<float>(i) / static_cast<float>(steps);
                    m_trail.push_back({
                        { prev.x + static_cast<LONG>(dx * t), prev.y + static_cast<LONG>(dy * t) },
                        now
                    });
                }
            }
        }
        m_trail.push_back({ cur, now });
    }

    ULONGLONG maxAge = (m_blurStrength == 1) ? 95 : (m_blurStrength == 2 ? 150 : 220);
    while (!m_trail.empty() && (now - m_trail.front().tick) > maxAge) {
        m_trail.pop_front();
    }
    while (!m_ripples.empty() && (now - m_ripples.front().startTick) > 320) {
        m_ripples.pop_front();
    }

    bool activeTrail = m_trail.size() > 1;
    bool activeRipples = !m_ripples.empty();
    if (!activeTrail && !activeRipples) {
        KillTimer(m_hwnd, TIMER_ID);
        m_timerActive = false;
        ShowWindow(m_hwnd, SW_HIDE);
        return;
    }

    RenderFrame(now);
}

void CursorFxMod::RenderFrame(ULONGLONG now) {
    POINT cur{};
    GetCursorPos(&cur);
    int minX = cur.x - 42, minY = cur.y - 42;
    int maxX = cur.x + 64, maxY = cur.y + 64;

    for (const auto& s : m_trail) {
        minX = std::min(minX, static_cast<int>(s.pt.x - m_hotX - 4));
        minY = std::min(minY, static_cast<int>(s.pt.y - m_hotY - 4));
        maxX = std::max(maxX, static_cast<int>(s.pt.x - m_hotX + m_curW + 4));
        maxY = std::max(maxY, static_cast<int>(s.pt.y - m_hotY + m_curH + 4));
    }
    for (const auto& r : m_ripples) {
        minX = std::min(minX, static_cast<int>(r.pt.x - 44));
        minY = std::min(minY, static_cast<int>(r.pt.y - 44));
        maxX = std::max(maxX, static_cast<int>(r.pt.x + 44));
        maxY = std::max(maxY, static_cast<int>(r.pt.y + 44));
    }

    int boxW = std::clamp(maxX - minX, 64, MAX_SURF_DIM);
    int boxH = std::clamp(maxY - minY, 64, MAX_SURF_DIM);
    if (maxX - minX > MAX_SURF_DIM) minX = cur.x - boxW / 2;
    if (maxY - minY > MAX_SURF_DIM) minY = cur.y - boxH / 2;

    EnsureSurface(boxW, boxH);
    RECT bindRect{ 0, 0, boxW, boxH };
    if (FAILED(m_rt->BindDC(m_memDC, &bindRect))) return;

    m_rt->BeginDraw();
    m_rt->Clear(D2D1::ColorF(0, 0, 0, 0));

    ULONGLONG maxAge = (m_blurStrength == 1) ? 95 : (m_blurStrength == 2 ? 150 : 220);
    float peakAlpha = (m_blurStrength == 1) ? 0.24f : (m_blurStrength == 2 ? 0.42f : 0.62f);

    // 1. Clean cursor afterimage motion blur
    for (size_t i = 0; i + 1 < m_trail.size(); ++i) {
        const auto& s = m_trail[i];
        float age = static_cast<float>(now - s.tick) / static_cast<float>(maxAge);
        float alpha = peakAlpha * (1.0f - std::clamp(age, 0.0f, 1.0f));
        if (alpha <= 0.01f) continue;

        float x = static_cast<float>(s.pt.x - minX - m_hotX);
        float y = static_cast<float>(s.pt.y - minY - m_hotY);
        if (m_cursorBmp) {
            D2D1_RECT_F dst = D2D1::RectF(x, y, x + m_curW, y + m_curH);
            m_rt->DrawBitmap(m_cursorBmp.Get(), dst, alpha);
        } else {
            m_fallbackBrush->SetOpacity(alpha);
            m_rt->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(x + m_hotX, y + m_hotY), 5.0f, 5.0f),
                m_fallbackBrush.Get());
        }
    }

    // 2. Subtle animated halo ring while moving (animStyle == 2)
    if (m_animStyle == 2 && m_trail.size() > 1) {
        float pulse = 13.0f + 2.5f * std::sin(static_cast<float>(now % 1000) * 0.006283f);
        m_haloBrush->SetOpacity(0.45f);
        m_rt->DrawEllipse(
            D2D1::Ellipse(
                D2D1::Point2F(static_cast<float>(cur.x - minX), static_cast<float>(cur.y - minY)),
                pulse, pulse),
            m_haloBrush.Get(), 1.5f);
    }

    // 3. Click ripple animations (animStyle >= 1)
    for (const auto& r : m_ripples) {
        float t = std::clamp(static_cast<float>(now - r.startTick) / 320.0f, 0.0f, 1.0f);
        float ease = 1.0f - (1.0f - t) * (1.0f - t);
        float radius = 6.0f + ease * 30.0f;
        m_rippleBrush->SetOpacity((1.0f - t) * 0.85f);
        m_rt->DrawEllipse(
            D2D1::Ellipse(
                D2D1::Point2F(static_cast<float>(r.pt.x - minX), static_cast<float>(r.pt.y - minY)),
                radius, radius),
            m_rippleBrush.Get(), 2.2f);
    }

    if (FAILED(m_rt->EndDraw())) return;

    POINT dstPt{ minX, minY };
    POINT srcPt{ 0, 0 };
    SIZE sz{ boxW, boxH };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    UpdateLayeredWindow(m_hwnd, nullptr, &dstPt, &sz, m_memDC, &srcPt, 0, &bf, ULW_ALPHA);
}
