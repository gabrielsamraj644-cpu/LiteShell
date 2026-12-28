#include "cursor_fx.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
constexpr UINT WM_APP_WAKE  = WM_APP + 20;
constexpr UINT WM_APP_CLICK = WM_APP + 21;
constexpr UINT_PTR TIMER_ID = 1;
constexpr int MAX_SURF_DIM  = 768;
constexpr uint32_t RING_SIZE = 64;

struct HookSample {
    LONG x = 0;
    LONG y = 0;
    ULONGLONG tick = 0;
};

CursorFxMod* g_fx = nullptr;
HWND g_fxHwnd = nullptr;
std::atomic<bool> g_fxEnabled{ false };
std::atomic<bool> g_wakeGuard{ false };
HookSample g_ring[RING_SIZE]{};
std::atomic<uint32_t> g_ringHead{ 0 };
std::atomic<uint32_t> g_ringTail{ 0 };
} // namespace

void CursorFxMod::UpdateDpi() {
    UINT dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : GetDpiForSystem();
    if (dpi == 0) dpi = 96;
    m_scale = static_cast<float>(dpi) / 96.0f;
}

bool CursorFxMod::CreateRenderResources() {
    m_cursorBmp.Reset();
    m_cachedCursor = nullptr;
    m_rippleBrush.Reset();
    m_haloBrush.Reset();
    m_trailBrush.Reset();
    m_fallbackBrush.Reset();
    m_rt.Reset();

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(m_d2dFactory->CreateDCRenderTarget(&props, m_rt.GetAddressOf()))) {
        return false;
    }
    m_rt->SetDpi(96.0f, 96.0f);
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.42f, 0.78f, 1.0f, 1.0f), m_rippleBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.88f, 1.0f, 0.70f), m_haloBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(0.75f, 0.90f, 1.0f, 1.0f), m_trailBrush.GetAddressOf());
    m_rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), m_fallbackBrush.GetAddressOf());
    return true;
}

bool CursorFxMod::Start(HINSTANCE inst, bool enabled, int blurStrength, int animStyle, bool potatoMode) {
    g_fx = this;
    m_enabled = enabled;
    m_blurStrength = std::clamp(blurStrength, 1, 3);
    m_animStyle = std::clamp(animStyle, 0, 2);
    m_potatoMode = potatoMode;
    g_fxEnabled.store(enabled, std::memory_order_relaxed);
    g_wakeGuard.store(false, std::memory_order_relaxed);
    g_ringHead.store(0, std::memory_order_relaxed);
    g_ringTail.store(0, std::memory_order_relaxed);

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2dFactory.GetAddressOf()))) {
        return false;
    }
    D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    m_d2dFactory->CreateStrokeStyle(&ssp, nullptr, 0, m_roundStroke.GetAddressOf());

    if (!CreateRenderResources()) return false;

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
    UpdateDpi();

    m_memDC = CreateCompatibleDC(nullptr);
    EnsureSurface(256, 256);

    m_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseHookProc, inst, 0);
    return true;
}

void CursorFxMod::SetEnabled(bool enabled) {
    m_enabled = enabled;
    g_fxEnabled.store(enabled, std::memory_order_relaxed);
    if (!enabled) {
        m_demoActive = false;
        m_hasLastPt = false;
        m_trail.clear();
        m_ripples.clear();
        g_ringTail.store(g_ringHead.load(std::memory_order_acquire), std::memory_order_release);
        if (m_timerActive) {
            KillTimer(m_hwnd, TIMER_ID);
            m_timerActive = false;
        }
        if (m_visible && m_hwnd) {
            ShowWindow(m_hwnd, SW_HIDE);
            m_visible = false;
        }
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

void CursorFxMod::TriggerDemo() {
    if (!m_hwnd) return;
    m_demoActive = true;
    m_demoRippleFired = false;
    m_demoStart = GetTickCount64();
    m_trail.clear();
    m_ripples.clear();
    m_hasLastPt = false;
    if (!m_timerActive) {
        m_timerActive = true;
        SetTimer(m_hwnd, TIMER_ID, m_potatoMode ? 33 : 16, nullptr);
    }
    OnTick();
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
    m_roundStroke.Reset();
    m_trailBrush.Reset();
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
            uint32_t head = g_ringHead.load(std::memory_order_relaxed);
            uint32_t next = (head + 1) & (RING_SIZE - 1);
            if (next != g_ringTail.load(std::memory_order_acquire)) {
                g_ring[head] = { info->pt.x, info->pt.y, GetTickCount64() };
                g_ringHead.store(next, std::memory_order_release);
            }
            bool expected = false;
            if (g_wakeGuard.compare_exchange_strong(expected, true, std::memory_order_relaxed)) {
                if (!PostMessageW(g_fxHwnd, WM_APP_WAKE, 0, 0)) {
                    g_wakeGuard.store(false, std::memory_order_relaxed);
                }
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
    case WM_DPICHANGED:
        g_fx->UpdateDpi();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_ID) g_fx->OnTick();
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void CursorFxMod::WakeTimer() {
    if (!m_enabled) return;
    if (!m_timerActive) {
        m_timerActive = true;
        SetTimer(m_hwnd, TIMER_ID, m_potatoMode ? 33 : 16, nullptr);
    }
    OnTick();
}

void CursorFxMod::PushSample(POINT pt, ULONGLONG tick) {
    if (m_trail.empty() && m_hasLastPt && (tick - m_lastPtTick) < 400 &&
        (pt.x != m_lastPt.x || pt.y != m_lastPt.y)) {
        m_trail.push_back({ m_lastPt, m_lastPtTick });
    }
    if (m_trail.empty() || m_trail.back().pt.x != pt.x || m_trail.back().pt.y != pt.y) {
        if (!m_trail.empty()) {
            POINT prev = m_trail.back().pt;
            double dx = static_cast<double>(pt.x - prev.x);
            double dy = static_cast<double>(pt.y - prev.y);
            double dist = std::hypot(dx, dy);
            if (dist > 12.0 && !m_potatoMode) {
                int steps = std::min(6, static_cast<int>(dist / 12.0));
                for (int i = 1; i < steps; ++i) {
                    float t = static_cast<float>(i) / static_cast<float>(steps);
                    m_trail.push_back({
                        { prev.x + static_cast<LONG>(dx * t), prev.y + static_cast<LONG>(dy * t) },
                        tick
                    });
                }
            }
        }
        m_trail.push_back({ pt, tick });
        while (m_trail.size() > 80) m_trail.pop_front();
    }
    m_lastPt = pt;
    m_lastPtTick = tick;
    m_hasLastPt = true;
}

void CursorFxMod::DrainHookSamples() {
    uint32_t tail = g_ringTail.load(std::memory_order_relaxed);
    uint32_t head = g_ringHead.load(std::memory_order_acquire);
    while (tail != head) {
        const auto& s = g_ring[tail];
        PushSample({ s.x, s.y }, s.tick);
        tail = (tail + 1) & (RING_SIZE - 1);
    }
    g_ringTail.store(tail, std::memory_order_release);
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
    if (!hCur || !m_rt) return;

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

    void* pxB = nullptr;
    void* pxW = nullptr;
    HBITMAP dibB = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &pxB, nullptr, 0);
    HBITMAP dibW = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &pxW, nullptr, 0);
    if (dibB && dibW && pxB && pxW) {
        const size_t bytes = static_cast<size_t>(cw) * ch * 4;
        HBITMAP old = static_cast<HBITMAP>(SelectObject(dc, dibB));
        std::memset(pxB, 0x00, bytes);
        DrawIconEx(dc, 0, 0, hCur, cw, ch, 0, nullptr, DI_NORMAL);

        SelectObject(dc, dibW);
        std::memset(pxW, 0xFF, bytes);
        DrawIconEx(dc, 0, 0, hCur, cw, ch, 0, nullptr, DI_NORMAL);

        auto* b = static_cast<BYTE*>(pxB);
        auto* w = static_cast<BYTE*>(pxW);
        std::vector<BYTE> out(bytes, 0);

        for (int i = 0; i < cw * ch; ++i) {
            int idx = i * 4;
            int dB = static_cast<int>(w[idx + 0]) - static_cast<int>(b[idx + 0]);
            int dG = static_cast<int>(w[idx + 1]) - static_cast<int>(b[idx + 1]);
            int dR = static_cast<int>(w[idx + 2]) - static_cast<int>(b[idx + 2]);
            if (dB < -12 || dG < -12 || dR < -12) {
                out[idx + 0] = 225;
                out[idx + 1] = 235;
                out[idx + 2] = 248;
                out[idx + 3] = 240;
            } else {
                int avgDiff = (std::clamp(dB, 0, 255) + std::clamp(dG, 0, 255) + std::clamp(dR, 0, 255)) / 3;
                int a = std::clamp(255 - avgDiff, 0, 255);
                out[idx + 0] = static_cast<BYTE>(std::min<int>(b[idx + 0], a));
                out[idx + 1] = static_cast<BYTE>(std::min<int>(b[idx + 1], a));
                out[idx + 2] = static_cast<BYTE>(std::min<int>(b[idx + 2], a));
                out[idx + 3] = static_cast<BYTE>(a);
            }
        }
        D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        m_rt->CreateBitmap(D2D1::SizeU(cw, ch), out.data(), cw * 4, &bp, m_cursorBmp.GetAddressOf());
        SelectObject(dc, old);
    }
    if (dibB) DeleteObject(dibB);
    if (dibW) DeleteObject(dibW);
    DeleteDC(dc);
}

void CursorFxMod::OnTick() {
    ULONGLONG now = GetTickCount64();
    if (!m_demoActive) {
        DrainHookSamples();
    }

    POINT cur{};
    if (m_demoActive) {
        double t = static_cast<double>(now - m_demoStart) / 650.0;
        if (t <= 1.0) {
            int sw = GetSystemMetrics(SM_CXSCREEN);
            int sh = GetSystemMetrics(SM_CYSCREEN);
            double x = (sw * 0.5) - 180.0 * m_scale + (360.0 * m_scale) * t;
            double y = (sh * 0.5) - std::sin(t * 3.14159265) * 90.0 * m_scale;
            cur = { static_cast<LONG>(std::lround(x)), static_cast<LONG>(std::lround(y)) };
            PushSample(cur, now);
            if (t >= 0.45 && !m_demoRippleFired) {
                m_demoRippleFired = true;
                m_ripples.push_back({ cur, now });
            }
        } else {
            m_demoActive = false;
            GetCursorPos(&cur);
        }
    } else {
        GetCursorPos(&cur);
    }

    ULONGLONG maxAge = (m_blurStrength == 1) ? 110 : (m_blurStrength == 2 ? 175 : 250);
    while (!m_trail.empty() && (now - m_trail.front().tick) > maxAge) {
        m_trail.pop_front();
    }
    while (!m_ripples.empty() && (now - m_ripples.front().startTick) > 360) {
        m_ripples.pop_front();
    }

    if (!m_demoActive && m_trail.size() <= 1 && m_ripples.empty()) {
        KillTimer(m_hwnd, TIMER_ID);
        m_timerActive = false;
        if (m_visible) {
            ShowWindow(m_hwnd, SW_HIDE);
            m_visible = false;
        }
        return;
    }

    RenderFrame(now, cur);
}

void CursorFxMod::RenderFrame(ULONGLONG now, POINT cur) {
    if (!m_rt) return;

    int pad = static_cast<int>(std::lround(46.0f * m_scale));
    int minX = cur.x - pad, minY = cur.y - pad;
    int maxX = cur.x + pad + m_curW, maxY = cur.y + pad + m_curH;

    for (const auto& s : m_trail) {
        minX = std::min(minX, static_cast<int>(s.pt.x - m_hotX - 6));
        minY = std::min(minY, static_cast<int>(s.pt.y - m_hotY - 6));
        maxX = std::max(maxX, static_cast<int>(s.pt.x - m_hotX + m_curW + 6));
        maxY = std::max(maxY, static_cast<int>(s.pt.y - m_hotY + m_curH + 6));
    }
    for (const auto& r : m_ripples) {
        minX = std::min(minX, static_cast<int>(r.pt.x - pad));
        minY = std::min(minY, static_cast<int>(r.pt.y - pad));
        maxX = std::max(maxX, static_cast<int>(r.pt.x + pad));
        maxY = std::max(maxY, static_cast<int>(r.pt.y + pad));
    }

    int boxW = std::clamp(maxX - minX, 64, MAX_SURF_DIM);
    int boxH = std::clamp(maxY - minY, 64, MAX_SURF_DIM);
    if (maxX - minX > MAX_SURF_DIM) minX = cur.x - boxW / 2;
    if (maxY - minY > MAX_SURF_DIM) minY = cur.y - boxH / 2;

    EnsureSurface(boxW, boxH);
    RECT bindRect{ 0, 0, boxW, boxH };
    if (FAILED(m_rt->BindDC(m_memDC, &bindRect))) return;

    if (m_demoActive) {
        EnsureCursorBitmap(LoadCursorW(nullptr, IDC_ARROW));
    } else {
        CURSORINFO ci{ sizeof(ci) };
        if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) {
            EnsureCursorBitmap(ci.hCursor);
        }
    }

    m_rt->BeginDraw();
    m_rt->Clear(D2D1::ColorF(0, 0, 0, 0));

    ULONGLONG maxAge = (m_blurStrength == 1) ? 110 : (m_blurStrength == 2 ? 175 : 250);
    float peakAlpha = (m_blurStrength == 1) ? 0.30f : (m_blurStrength == 2 ? 0.50f : 0.72f);

    // 1. Clean tapered motion-blur ribbon behind ghosts
    for (size_t i = 0; i + 1 < m_trail.size(); ++i) {
        const auto& a = m_trail[i];
        const auto& b = m_trail[i + 1];
        float age = static_cast<float>(now - b.tick) / static_cast<float>(maxAge);
        float frac = 1.0f - std::clamp(age, 0.0f, 1.0f);
        if (frac <= 0.03f) continue;

        m_trailBrush->SetOpacity(peakAlpha * 0.55f * frac);
        float strokeW = (1.8f + 5.2f * frac) * m_scale;
        m_rt->DrawLine(
            D2D1::Point2F(static_cast<float>(a.pt.x - minX), static_cast<float>(a.pt.y - minY)),
            D2D1::Point2F(static_cast<float>(b.pt.x - minX), static_cast<float>(b.pt.y - minY)),
            m_trailBrush.Get(), strokeW, m_roundStroke.Get());
    }

    // 2. Clean cursor afterimage ghosts
    for (size_t i = 0; i + 1 < m_trail.size(); ++i) {
        const auto& s = m_trail[i];
        float age = static_cast<float>(now - s.tick) / static_cast<float>(maxAge);
        float alpha = peakAlpha * (1.0f - std::clamp(age, 0.0f, 1.0f));
        if (alpha <= 0.02f) continue;

        float x = static_cast<float>(s.pt.x - minX - m_hotX);
        float y = static_cast<float>(s.pt.y - minY - m_hotY);
        if (m_cursorBmp) {
            D2D1_RECT_F dst = D2D1::RectF(x, y, x + m_curW, y + m_curH);
            m_rt->DrawBitmap(m_cursorBmp.Get(), dst, alpha);
        } else {
            m_fallbackBrush->SetOpacity(alpha);
            m_rt->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(x + m_hotX, y + m_hotY), 4.5f * m_scale, 4.5f * m_scale),
                m_fallbackBrush.Get());
        }
    }

    // 3. Subtle animated halo ring while moving (animStyle == 2 or demo)
    if ((m_animStyle == 2 || m_demoActive) && m_trail.size() > 1) {
        float pulse = (13.0f + 2.5f * std::sin(static_cast<float>(now % 1000) * 0.006283f)) * m_scale;
        m_haloBrush->SetOpacity(0.65f);
        m_rt->DrawEllipse(
            D2D1::Ellipse(
                D2D1::Point2F(static_cast<float>(cur.x - minX), static_cast<float>(cur.y - minY)),
                pulse, pulse),
            m_haloBrush.Get(), 1.8f * m_scale);
    }

    // 4. Click ripple animations (animStyle >= 1 or demo)
    for (const auto& r : m_ripples) {
        float t = std::clamp(static_cast<float>(now - r.startTick) / 360.0f, 0.0f, 1.0f);
        float ease = 1.0f - (1.0f - t) * (1.0f - t);
        float radius = (6.0f + ease * 32.0f) * m_scale;
        m_rippleBrush->SetOpacity((1.0f - t) * 0.95f);
        m_rt->DrawEllipse(
            D2D1::Ellipse(
                D2D1::Point2F(static_cast<float>(r.pt.x - minX), static_cast<float>(r.pt.y - minY)),
                radius, radius),
            m_rippleBrush.Get(), 2.6f * m_scale);
    }

    HRESULT hr = m_rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        CreateRenderResources();
        return;
    }
    if (FAILED(hr)) return;

    POINT dstPt{ minX, minY };
    POINT srcPt{ 0, 0 };
    SIZE sz{ boxW, boxH };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_hwnd, nullptr, &dstPt, &sz, m_memDC, &srcPt, 0, &bf, ULW_ALPHA);
    if (!m_visible) {
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        m_visible = true;
    }
}
