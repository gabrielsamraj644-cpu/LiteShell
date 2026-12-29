#include "taskbar_mod.h"
#include <dwmapi.h>
#include <algorithm>
#include <cwchar>

namespace {
constexpr UINT_PTR TIMER_KEEPALIVE = 1;
constexpr UINT KEEPALIVE_MS = 3000;
constexpr DWORD DWM_ATTR_BORDER_COLOR = 34;
constexpr DWORD DWM_COLOR_NONE_VAL    = 0xFFFFFFFE;
constexpr DWORD DWM_COLOR_DEFAULT_VAL = 0xFFFFFFFF;

enum ACCENT_STATE : int {
    ACCENT_DISABLED = 0,
    ACCENT_ENABLE_GRADIENT = 1,
    ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
    ACCENT_ENABLE_BLURBEHIND = 3,
    ACCENT_ENABLE_ACRYLICBLURBEHIND = 4,
};

struct ACCENT_POLICY {
    ACCENT_STATE AccentState;
    DWORD AccentFlags;
    DWORD GradientColor; // AABBGGRR
    DWORD AnimationId;
};

struct WINDOWCOMPOSITIONATTRIBDATA {
    DWORD Attrib; // 19 = WCA_ACCENT_POLICY
    PVOID pvData;
    SIZE_T cbData;
};

using SetWindowCompAttrFn = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

SetWindowCompAttrFn GetSetCompAttr() {
    static SetWindowCompAttrFn fn = reinterpret_cast<SetWindowCompAttrFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    return fn;
}

TaskbarMod* g_tb = nullptr;
} // namespace

bool TaskbarMod::Start(bool enabled, int style) {
    g_tb = this;
    m_enabled = enabled;
    m_style = std::clamp(style, 0, 2);

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = TimerWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"LiteShellTaskbarTimer";
    RegisterClassExW(&wc);

    m_timerHwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
        HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (m_timerHwnd && m_enabled) {
        SetTimer(m_timerHwnd, TIMER_KEEPALIVE, KEEPALIVE_MS, nullptr);
    }

    ApplyNow();
    return true;
}

void TaskbarMod::SetEnabled(bool enabled) {
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    if (m_timerHwnd) {
        if (m_enabled) SetTimer(m_timerHwnd, TIMER_KEEPALIVE, KEEPALIVE_MS, nullptr);
        else KillTimer(m_timerHwnd, TIMER_KEEPALIVE);
    }
    ApplyNow();
}

void TaskbarMod::SetStyle(int style) {
    int clamped = std::clamp(style, 0, 2);
    if (m_style == clamped) return;
    m_style = clamped;
    if (m_enabled) ApplyNow();
}

void TaskbarMod::ApplyToWindow(HWND hwnd, bool active) const {
    auto fn = GetSetCompAttr();
    if (!fn || !hwnd || !IsWindow(hwnd)) return;

    ACCENT_POLICY policy{};
    if (!active) {
        policy.AccentState = ACCENT_DISABLED;
        DWORD defBorder = DWM_COLOR_DEFAULT_VAL;
        DwmSetWindowAttribute(hwnd, DWM_ATTR_BORDER_COLOR, &defBorder, sizeof(defBorder));
    } else if (m_style == 1) {
        policy.AccentState = ACCENT_ENABLE_BLURBEHIND;
        policy.AccentFlags = 2;
        policy.GradientColor = 0x3314161C;
    } else if (m_style == 2) {
        policy.AccentState = ACCENT_ENABLE_ACRYLICBLURBEHIND;
        policy.AccentFlags = 2;
        policy.GradientColor = 0x6614161C; // non-zero alpha required for acrylic
    } else {
        policy.AccentState = ACCENT_ENABLE_TRANSPARENTGRADIENT;
        policy.AccentFlags = 2;
        policy.GradientColor = 0x00000000;
        DWORD noBorder = DWM_COLOR_NONE_VAL;
        DwmSetWindowAttribute(hwnd, DWM_ATTR_BORDER_COLOR, &noBorder, sizeof(noBorder));
    }

    WINDOWCOMPOSITIONATTRIBDATA data{};
    data.Attrib = 19; // WCA_ACCENT_POLICY
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    fn(hwnd, &data);
}

BOOL CALLBACK TaskbarMod::EnumTaskbarProc(HWND hwnd, LPARAM lp) {
    auto* self = reinterpret_cast<TaskbarMod*>(lp);
    wchar_t cls[64]{};
    if (GetClassNameW(hwnd, cls, 64) > 0) {
        if (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
            self->ApplyToWindow(hwnd, self->m_enabled);
        }
    }
    return TRUE;
}

void TaskbarMod::ApplyNow() {
    if (HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr)) {
        ApplyToWindow(primary, m_enabled);
    }
    HWND sec = nullptr;
    while ((sec = FindWindowExW(nullptr, sec, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
        ApplyToWindow(sec, m_enabled);
    }
}

void TaskbarMod::Shutdown() {
    m_enabled = false;
    ApplyNow();
    if (m_timerHwnd) {
        KillTimer(m_timerHwnd, TIMER_KEEPALIVE);
        DestroyWindow(m_timerHwnd);
        m_timerHwnd = nullptr;
    }
    g_tb = nullptr;
}

LRESULT CALLBACK TaskbarMod::TimerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TIMER && wp == TIMER_KEEPALIVE && g_tb && g_tb->m_enabled) {
        g_tb->ApplyNow();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
