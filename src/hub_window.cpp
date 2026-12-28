#include "hub_window.h"
#include <dwmapi.h>
#include <psapi.h>
#include <uxtheme.h>
#include <sstream>
#include <iomanip>

namespace {
HubWindow* g_hub = nullptr;
constexpr UINT_PTR RAM_TIMER = 1;

enum HubId {
    IDC_TASKBAR = 201,
    IDC_CURSOR,
    IDC_BLUR,
    IDC_ANIM,
    IDC_NOTCH,
    IDC_POTATO,
    IDC_WP_PICK,
    IDC_WP_PAUSE,
    IDC_WP_CLEAR,
    IDC_NM_PICK,
    IDC_NM_CLEAR
};

constexpr COLORREF BG_COLOR = RGB(20, 22, 28);
constexpr COLORREF FG_COLOR = RGB(236, 240, 246);
} // namespace

void HubWindow::Show(HINSTANCE inst, AppConfig* cfg, HubCallbacks cb) {
    g_hub = this;
    m_inst = inst;
    m_cfg = cfg;
    m_cb = std::move(cb);

    if (m_hwnd && IsWindow(m_hwnd)) {
        SyncFromConfig();
        ShowWindow(m_hwnd, SW_RESTORE);
        SetForegroundWindow(m_hwnd);
        return;
    }

    if (!m_bgBrush) m_bgBrush = CreateSolidBrush(BG_COLOR);
    if (!m_font) {
        m_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, L"Segoe UI");
    }
    if (!m_titleFont) {
        m_titleFont = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, L"Segoe UI");
    }

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hbrBackground = m_bgBrush;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LiteShellHub";
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"LiteShell Mod Hub",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 460, 440,
        nullptr, nullptr, inst, nullptr);
    if (!m_hwnd) return;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, 20, &dark, sizeof(dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE

    CreateControls();
    SyncFromConfig();
    UpdateRamLabel();
    SetTimer(m_hwnd, RAM_TIMER, 2000, nullptr);
    ShowWindow(m_hwnd, SW_SHOW);
}

void HubWindow::CreateControls() {
    auto addCtrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD style,
                       int x, int y, int w, int h, int id, HFONT f) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
            x, y, w, h, m_hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), m_inst, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
        return c;
    };

    addCtrl(L"STATIC", L"LiteShell Mods", 0, 22, 16, 220, 28, 0, m_titleFont);
    m_lblRam = addCtrl(L"STATIC", L"RAM: -- MB", SS_RIGHT, 250, 22, 175, 22, 0, m_font);

    m_chkTaskbar = addCtrl(L"BUTTON", L"Clear Transparent Taskbar", BS_AUTOCHECKBOX, 22, 58, 380, 24, IDC_TASKBAR, m_font);
    m_chkCursor  = addCtrl(L"BUTTON", L"Cursor Animation & Motion Blur Afterimage", BS_AUTOCHECKBOX, 22, 90, 380, 24, IDC_CURSOR, m_font);

    addCtrl(L"STATIC", L"Blur Strength:", 0, 42, 124, 110, 22, 0, m_font);
    m_cmbBlur = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 160, 120, 150, 120, IDC_BLUR, m_font);
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Low"));
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Clean (Recommended)"));
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Strong"));

    addCtrl(L"STATIC", L"Cursor Anim:", 0, 42, 158, 110, 22, 0, m_font);
    m_cmbAnim = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 160, 154, 150, 120, IDC_ANIM, m_font);
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Off"));
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Click Ripples"));
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Halo + Ripples"));

    addCtrl(L"STATIC", L"4K Live Wallpaper (Hardware Decoded):", 0, 22, 198, 380, 20, 0, m_font);
    addCtrl(L"BUTTON", L"Pick 4K Video...", BS_PUSHBUTTON, 22, 222, 130, 30, IDC_WP_PICK, m_font);
    addCtrl(L"BUTTON", L"Pause / Resume", BS_PUSHBUTTON, 160, 222, 125, 30, IDC_WP_PAUSE, m_font);
    addCtrl(L"BUTTON", L"Clear", BS_PUSHBUTTON, 293, 222, 85, 30, IDC_WP_CLEAR, m_font);

    m_chkNotch = addCtrl(L"BUTTON", L"Dynamic Notch (Lyrics + Music + Clipboard + Media)", BS_AUTOCHECKBOX, 22, 270, 405, 24, IDC_NOTCH, m_font);
    addCtrl(L"BUTTON", L"Set Notch GIF / Video...", BS_PUSHBUTTON, 22, 300, 175, 30, IDC_NM_PICK, m_font);
    addCtrl(L"BUTTON", L"Clear Notch Media", BS_PUSHBUTTON, 206, 300, 140, 30, IDC_NM_CLEAR, m_font);

    m_chkPotato = addCtrl(L"BUTTON", L"Potato PC Mode (30 FPS Cap + Battery Saver Auto-Pause)", BS_AUTOCHECKBOX, 22, 350, 405, 24, IDC_POTATO, m_font);

    // Disable Visual Styles on checkboxes so custom dark text renders cleanly
    SetWindowTheme(m_chkTaskbar, L"", L"");
    SetWindowTheme(m_chkCursor, L"", L"");
    SetWindowTheme(m_chkNotch, L"", L"");
    SetWindowTheme(m_chkPotato, L"", L"");
}

void HubWindow::SyncFromConfig() {
    if (!m_hwnd || !m_cfg) return;
    SendMessageW(m_chkTaskbar, BM_SETCHECK, m_cfg->clearTaskbar ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_chkCursor, BM_SETCHECK, m_cfg->cursorFx ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_cmbBlur, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->blurStrength - 1), 0);
    SendMessageW(m_cmbAnim, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->cursorAnim), 0);
    SendMessageW(m_chkNotch, BM_SETCHECK, m_cfg->notchEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_chkPotato, BM_SETCHECK, m_cfg->potatoMode ? BST_CHECKED : BST_UNCHECKED, 0);
}

void HubWindow::UpdateRamLabel() {
    if (!m_lblRam) return;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        double mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        std::wostringstream oss;
        oss << L"RAM: " << std::fixed << std::setprecision(1) << mb << L" MB";
        SetWindowTextW(m_lblRam, oss.str().c_str());
    }
}

void HubWindow::Close() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        KillTimer(m_hwnd, RAM_TIMER);
        DestroyWindow(m_hwnd);
    }
    m_hwnd = nullptr;
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    if (m_titleFont) { DeleteObject(m_titleFont); m_titleFont = nullptr; }
    if (m_bgBrush) { DeleteObject(m_bgBrush); m_bgBrush = nullptr; }
    g_hub = nullptr;
}

LRESULT CALLBACK HubWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_hub) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, FG_COLOR);
        SetBkColor(dc, BG_COLOR);
        return reinterpret_cast<LRESULT>(g_hub->m_bgBrush);
    }
    case WM_TIMER:
        if (wp == RAM_TIMER) g_hub->UpdateRamLabel();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (!g_hub->m_cfg) return 0;

        bool changed = false;
        if (id == IDC_TASKBAR && code == BN_CLICKED) {
            g_hub->m_cfg->clearTaskbar = SendMessageW(g_hub->m_chkTaskbar, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_CURSOR && code == BN_CLICKED) {
            g_hub->m_cfg->cursorFx = SendMessageW(g_hub->m_chkCursor, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_BLUR && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(g_hub->m_cmbBlur, CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel <= 2) { g_hub->m_cfg->blurStrength = sel + 1; changed = true; }
        } else if (id == IDC_ANIM && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(g_hub->m_cmbAnim, CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel <= 2) { g_hub->m_cfg->cursorAnim = sel; changed = true; }
        } else if (id == IDC_NOTCH && code == BN_CLICKED) {
            g_hub->m_cfg->notchEnabled = SendMessageW(g_hub->m_chkNotch, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_POTATO && code == BN_CLICKED) {
            g_hub->m_cfg->potatoMode = SendMessageW(g_hub->m_chkPotato, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_WP_PICK && g_hub->m_cb.onPickWallpaper) {
            g_hub->m_cb.onPickWallpaper();
        } else if (id == IDC_WP_PAUSE && g_hub->m_cb.onTogglePauseWallpaper) {
            g_hub->m_cb.onTogglePauseWallpaper();
        } else if (id == IDC_WP_CLEAR && g_hub->m_cb.onClearWallpaper) {
            g_hub->m_cb.onClearWallpaper();
        } else if (id == IDC_NM_PICK && g_hub->m_cb.onPickNotchMedia) {
            g_hub->m_cb.onPickNotchMedia();
        } else if (id == IDC_NM_CLEAR && g_hub->m_cb.onClearNotchMedia) {
            g_hub->m_cb.onClearNotchMedia();
        }
        if (changed && g_hub->m_cb.onConfigChanged) g_hub->m_cb.onConfigChanged();
        return 0;
    }
    case WM_CLOSE:
        // Destroy window to reclaim RAM; app keeps running in system tray
        KillTimer(hwnd, RAM_TIMER);
        DestroyWindow(hwnd);
        g_hub->m_hwnd = nullptr;
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
