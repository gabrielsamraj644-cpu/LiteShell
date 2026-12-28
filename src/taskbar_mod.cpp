#include "taskbar_mod.h"
#include <cwchar>

namespace {
enum ACCENT_STATE {
    ACCENT_DISABLED = 0,
    ACCENT_ENABLE_TRANSPARENTGRADIENT = 2
};

struct ACCENT_POLICY {
    ACCENT_STATE AccentState;
    DWORD AccentFlags;
    DWORD GradientColor; // 0xAABBGGRR
    DWORD AnimationId;
};

struct WINDOWCOMPOSITIONATTRIBDATA {
    DWORD Attrib; // 19 = WCA_ACCENT_POLICY
    PVOID pvData;
    SIZE_T cbData;
};

using FnSetWCA = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);
FnSetWCA g_setWCA = nullptr;
TaskbarMod* g_self = nullptr;

void ApplyToHwnd(HWND hwnd, bool clear) {
    if (!hwnd || !g_setWCA) return;
    ACCENT_POLICY policy{};
    if (clear) {
        policy.AccentState = ACCENT_ENABLE_TRANSPARENTGRADIENT;
        policy.AccentFlags = 2;
        policy.GradientColor = 0x01000000; // 0x01 alpha prevents Win11 from rejecting 0x00
    } else {
        policy.AccentState = ACCENT_DISABLED;
    }
    WINDOWCOMPOSITIONATTRIBDATA data{ 19, &policy, sizeof(policy) };
    g_setWCA(hwnd, &data);
}

BOOL CALLBACK EnumSecondaryProc(HWND hwnd, LPARAM lParam) {
    wchar_t cls[64]{};
    if (GetClassNameW(hwnd, cls, 64) > 0 && wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        ApplyToHwnd(hwnd, lParam != 0);
    }
    return TRUE;
}
} // namespace

void TaskbarMod::Start(bool enabled) {
    g_self = this;
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        g_setWCA = reinterpret_cast<FnSetWCA>(
            GetProcAddress(user32, "SetWindowCompositionAttribute"));
    }
    m_enabled = enabled;
    ApplyNow();
    if (!m_hook) {
        m_hook = SetWinEventHook(
            EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
            nullptr, WinEventProc, 0, 0,
            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }
}

void TaskbarMod::SetEnabled(bool enabled) {
    m_enabled = enabled;
    ApplyNow();
}

void TaskbarMod::ApplyNow() {
    HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr);
    ApplyToHwnd(primary, m_enabled);
    EnumWindows(EnumSecondaryProc, m_enabled ? 1 : 0);
}

void TaskbarMod::Shutdown() {
    if (m_hook) {
        UnhookWinEvent(m_hook);
        m_hook = nullptr;
    }
    m_enabled = false;
    ApplyNow();
    g_self = nullptr;
}

void CALLBACK TaskbarMod::WinEventProc(
    HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (g_self && g_self->m_enabled) {
        g_self->ApplyNow();
    }
}
