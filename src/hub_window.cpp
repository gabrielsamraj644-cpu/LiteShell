#include "hub_window.h"
#include "resource.h"
#include <dwmapi.h>
#include <psapi.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace {
HubWindow* g_hub = nullptr;
constexpr UINT_PTR RAM_TIMER = 1;
constexpr wchar_t RUN_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RUN_VAL[] = L"LiteShell";

enum HubId {
    IDC_TASKBAR = 201,
    IDC_CURSOR,
    IDC_BLUR,
    IDC_ANIM,
    IDC_CURSOR_TEST,
    IDC_NOTCH,
    IDC_POTATO,
    IDC_AUTOSTART,
    IDC_WP_PICK,
    IDC_WP_PAUSE,
    IDC_WP_CLEAR,
    IDC_NM_PICK,
    IDC_NM_CLEAR
};

constexpr COLORREF BG_COLOR  = RGB(20, 22, 28);
constexpr COLORREF FG_COLOR  = RGB(236, 240, 246);
constexpr COLORREF DIM_COLOR = RGB(165, 174, 190);
} // namespace

bool HubWindow::IsAutoStartEnabled() const {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = 0;
    bool ok = (RegQueryValueExW(key, RUN_VAL, nullptr, &type, nullptr, &size) == ERROR_SUCCESS && size > 0);
    RegCloseKey(key);
    return ok;
}

void HubWindow::SetAutoStartEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
    if (enabled) {
        wchar_t exe[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exe, MAX_PATH) > 0) {
            std::wstring val = L"\"" + std::wstring(exe) + L"\"";
            RegSetValueExW(key, RUN_VAL, 0, REG_SZ,
                reinterpret_cast<const BYTE*>(val.c_str()),
                static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(key, RUN_VAL);
    }
    RegCloseKey(key);
}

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

    UINT dpi = GetDpiForSystem();
    if (dpi == 0) dpi = 96;
    m_scale = static_cast<float>(dpi) / 96.0f;
    auto S = [&](int v) { return static_cast<int>(std::lround(v * m_scale)); };

    if (!m_bgBrush) m_bgBrush = CreateSolidBrush(BG_COLOR);
    if (m_font) { DeleteObject(m_font); m_font = nullptr; }
    if (m_titleFont) { DeleteObject(m_titleFont); m_titleFont = nullptr; }
    m_font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Segoe UI");
    m_titleFont = CreateFontW(-S(20), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Segoe UI");

    if (!m_iconBig) {
        m_iconBig = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_LITESHELL),
            IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    }
    if (!m_iconSmall) {
        m_iconSmall = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_LITESHELL),
            IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    }

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hbrBackground = m_bgBrush;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = m_iconBig;
    wc.hIconSm = m_iconSmall;
    wc.lpszClassName = L"LiteShellHub";
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"LiteShell Mod Hub",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, S(510), S(515),
        nullptr, nullptr, inst, nullptr);
    if (!m_hwnd) return;

    if (m_iconBig) SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(m_iconBig));
    if (m_iconSmall) SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(m_iconSmall));

    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, 20, &dark, sizeof(dark));

    CreateControls();
    SyncFromConfig();
    UpdateRamLabel();
    SetTimer(m_hwnd, RAM_TIMER, 2000, nullptr);
    ShowWindow(m_hwnd, SW_SHOW);
}

void HubWindow::CreateControls() {
    auto S = [&](int v) { return static_cast<int>(std::lround(v * m_scale)); };
    auto addCtrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD style,
                       int x, int y, int w, int h, int id, HFONT f) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
            S(x), S(y), S(w), S(h), m_hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), m_inst, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
        return c;
    };

    addCtrl(L"STATIC", L"LiteShell Mods", 0, 22, 16, 215, 28, 0, m_titleFont);
    m_lblRam = addCtrl(L"STATIC", L"RAM: -- MB", SS_RIGHT, 245, 22, 225, 22, 0, m_font);

    m_chkTaskbar = addCtrl(L"BUTTON", L"Clear Transparent Taskbar", BS_AUTOCHECKBOX, 22, 58, 440, 24, IDC_TASKBAR, m_font);
    m_chkCursor  = addCtrl(L"BUTTON", L"Cursor Animation && Motion Blur Afterimage", BS_AUTOCHECKBOX, 22, 90, 440, 24, IDC_CURSOR, m_font);

    addCtrl(L"STATIC", L"Blur Strength:", 0, 42, 126, 110, 22, 0, m_font);
    m_cmbBlur = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 162, 122, 210, 140, IDC_BLUR, m_font);
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Low"));
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Clean (Recommended)"));
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Strong"));

    addCtrl(L"STATIC", L"Cursor Anim:", 0, 42, 162, 110, 22, 0, m_font);
    m_cmbAnim = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 162, 158, 210, 140, IDC_ANIM, m_font);
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Off"));
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Click Ripples"));
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Halo + Ripples"));
    addCtrl(L"BUTTON", L"Test FX", BS_PUSHBUTTON, 384, 158, 86, 26, IDC_CURSOR_TEST, m_font);

    addCtrl(L"STATIC", L"4K Live Wallpaper (Multi-Monitor, Hardware Decoded):", 0, 22, 202, 448, 20, 0, m_font);
    addCtrl(L"BUTTON", L"Pick 4K Video...", BS_PUSHBUTTON, 22, 226, 140, 30, IDC_WP_PICK, m_font);
    addCtrl(L"BUTTON", L"Pause / Resume", BS_PUSHBUTTON, 170, 226, 130, 30, IDC_WP_PAUSE, m_font);
    addCtrl(L"BUTTON", L"Clear", BS_PUSHBUTTON, 308, 226, 85, 30, IDC_WP_CLEAR, m_font);
    m_lblWpFile = addCtrl(L"STATIC", L"Wallpaper: None", SS_LEFT | SS_ENDELLIPSIS, 22, 260, 448, 20, 0, m_font);

    m_chkNotch = addCtrl(L"BUTTON", L"Dynamic Notch (Lyrics + Music + Clipboard + Media)", BS_AUTOCHECKBOX, 22, 290, 448, 24, IDC_NOTCH, m_font);
    addCtrl(L"BUTTON", L"Set Notch GIF / Video...", BS_PUSHBUTTON, 22, 320, 185, 30, IDC_NM_PICK, m_font);
    addCtrl(L"BUTTON", L"Clear Notch Media", BS_PUSHBUTTON, 215, 320, 145, 30, IDC_NM_CLEAR, m_font);
    m_lblNmFile = addCtrl(L"STATIC", L"Notch media: None", SS_LEFT | SS_ENDELLIPSIS, 22, 354, 448, 20, 0, m_font);

    m_chkPotato    = addCtrl(L"BUTTON", L"Potato PC Mode (30 FPS Cap + Battery Saver Auto-Pause)", BS_AUTOCHECKBOX, 22, 386, 448, 24, IDC_POTATO, m_font);
    m_chkAutoStart = addCtrl(L"BUTTON", L"Start LiteShell automatically with Windows", BS_AUTOCHECKBOX, 22, 418, 448, 24, IDC_AUTOSTART, m_font);

    SetWindowTheme(m_chkTaskbar, L"", L"");
    SetWindowTheme(m_chkCursor, L"", L"");
    SetWindowTheme(m_chkNotch, L"", L"");
    SetWindowTheme(m_chkPotato, L"", L"");
    SetWindowTheme(m_chkAutoStart, L"", L"");
}

void HubWindow::UpdateMediaLabels() {
    if (!m_cfg) return;
    if (m_lblWpFile) {
        std::wstring wp = m_cfg->wallpaperPath.empty() ? L"Wallpaper: None"
            : (L"Wallpaper: " + std::wstring(PathFindFileNameW(m_cfg->wallpaperPath.c_str())));
        SetWindowTextW(m_lblWpFile, wp.c_str());
    }
    if (m_lblNmFile) {
        std::wstring nm = m_cfg->notchMediaPath.empty() ? L"Notch media: None"
            : (L"Notch media: " + std::wstring(PathFindFileNameW(m_cfg->notchMediaPath.c_str())));
        SetWindowTextW(m_lblNmFile, nm.c_str());
    }
}

void HubWindow::SyncFromConfig() {
    if (!m_hwnd || !m_cfg) return;
    SendMessageW(m_chkTaskbar, BM_SETCHECK, m_cfg->clearTaskbar ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_chkCursor, BM_SETCHECK, m_cfg->cursorFx ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_cmbBlur, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->blurStrength - 1), 0);
    SendMessageW(m_cmbAnim, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->cursorAnim), 0);
    SendMessageW(m_chkNotch, BM_SETCHECK, m_cfg->notchEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_chkPotato, BM_SETCHECK, m_cfg->potatoMode ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_chkAutoStart, BM_SETCHECK, IsAutoStartEnabled() ? BST_CHECKED : BST_UNCHECKED, 0);
    UpdateMediaLabels();
}

void HubWindow::UpdateRamLabel() {
    if (!m_lblRam) return;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        double mainMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        double workerMb = m_cb.onGetWorkerRamMB ? m_cb.onGetWorkerRamMB() : 0.0;
        std::wostringstream oss;
        oss << L"RAM: " << std::fixed << std::setprecision(1) << mainMb;
        if (workerMb > 0.05) {
            oss << L" + " << workerMb << L" MB";
        } else {
            oss << L" MB";
        }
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
    if (m_iconBig) { DestroyIcon(m_iconBig); m_iconBig = nullptr; }
    if (m_iconSmall) { DestroyIcon(m_iconSmall); m_iconSmall = nullptr; }
    g_hub = nullptr;
}

LRESULT CALLBACK HubWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_hub) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wp);
        HWND ctrl = reinterpret_cast<HWND>(lp);
        bool isDim = (ctrl == g_hub->m_lblWpFile || ctrl == g_hub->m_lblNmFile);
        SetTextColor(dc, isDim ? DIM_COLOR : FG_COLOR);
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
        } else if (id == IDC_CURSOR_TEST && code == BN_CLICKED && g_hub->m_cb.onTestCursorFx) {
            g_hub->m_cb.onTestCursorFx();
        } else if (id == IDC_NOTCH && code == BN_CLICKED) {
            g_hub->m_cfg->notchEnabled = SendMessageW(g_hub->m_chkNotch, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_POTATO && code == BN_CLICKED) {
            g_hub->m_cfg->potatoMode = SendMessageW(g_hub->m_chkPotato, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_AUTOSTART && code == BN_CLICKED) {
            bool on = SendMessageW(g_hub->m_chkAutoStart, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_hub->SetAutoStartEnabled(on);
        } else if (id == IDC_WP_PICK && g_hub->m_cb.onPickWallpaper) {
            g_hub->m_cb.onPickWallpaper();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        } else if (id == IDC_WP_PAUSE && g_hub->m_cb.onTogglePauseWallpaper) {
            g_hub->m_cb.onTogglePauseWallpaper();
        } else if (id == IDC_WP_CLEAR && g_hub->m_cb.onClearWallpaper) {
            g_hub->m_cb.onClearWallpaper();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        } else if (id == IDC_NM_PICK && g_hub->m_cb.onPickNotchMedia) {
            g_hub->m_cb.onPickNotchMedia();
            g_hub->UpdateMediaLabels();
        } else if (id == IDC_NM_CLEAR && g_hub->m_cb.onClearNotchMedia) {
            g_hub->m_cb.onClearNotchMedia();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        }
        if (changed && g_hub->m_cb.onConfigChanged) g_hub->m_cb.onConfigChanged();
        return 0;
    }
    case WM_CLOSE:
        KillTimer(hwnd, RAM_TIMER);
        DestroyWindow(hwnd);
        g_hub->m_hwnd = nullptr;
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
