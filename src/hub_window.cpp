#include "hub_window.h"
#include "resource.h"
#include <commdlg.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace {
HubWindow* g_hub = nullptr;
constexpr UINT_PTR RAM_TIMER = 1;
constexpr wchar_t RUN_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RUN_VAL[] = L"LiteShell";

constexpr int INTERVAL_MINS[5] = { 1, 5, 15, 30, 60 };
constexpr const wchar_t* INTERVAL_LABELS[5] = { L"1 min", L"5 min", L"15 min", L"30 min", L"60 min" };

enum HubId {
    IDC_PROF_COMBO = 201,
    IDC_PROF_SAVE,
    IDC_PROF_DEL,
    IDC_TASKBAR,
    IDC_TB_STYLE,
    IDC_CURSOR,
    IDC_BLUR,
    IDC_ANIM,
    IDC_CURSOR_TEST,
    IDC_ACCENT_PICK,
    IDC_ACCENT_SWATCH,
    IDC_WP_PICK,
    IDC_WP_PLAYLIST,
    IDC_WP_NEXT,
    IDC_WP_PAUSE,
    IDC_WP_CLEAR,
    IDC_WP_INTERVAL,
    IDC_WP_SHUFFLE,
    IDC_NOTCH,
    IDC_NOTCH_MON,
    IDC_NM_PICK,
    IDC_NM_CLEAR,
    IDC_POTATO,
    IDC_HOTKEYS,
    IDC_AUTOSTART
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

void HubWindow::PickAccentColor() {
    if (!m_cfg) return;
    static COLORREF customColors[16] = {
        RGB(82, 190, 255), RGB(148, 120, 255), RGB(52, 211, 153), RGB(251, 191, 36),
        RGB(251, 113, 133), RGB(236, 240, 246), RGB(56, 189, 248), RGB(192, 132, 252),
        RGB(74, 222, 128), RGB(253, 186, 116), RGB(244, 114, 182), RGB(148, 163, 184),
        RGB(14, 165, 233), RGB(124, 58, 237), RGB(16, 185, 129), RGB(225, 29, 72)
    };
    CHOOSECOLORW cc{ sizeof(cc) };
    cc.hwndOwner = m_hwnd;
    cc.rgbResult = m_cfg->accentColor;
    cc.lpCustColors = customColors;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        m_cfg->accentColor = cc.rgbResult & 0x00FFFFFFu;
        if (m_btnSwatch) InvalidateRect(m_btnSwatch, nullptr, TRUE);
        if (m_cb.onConfigChanged) m_cb.onConfigChanged();
    }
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
    m_titleFont = CreateFontW(-S(19), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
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

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{ 0, 0, S(504), S(514) };
    AdjustWindowRectExForDpi(&wr, style, FALSE, 0, dpi);
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int workW = work.right - work.left;
    int workH = work.bottom - work.top;
    int posX = work.left + std::max(0, (workW - winW) / 2);
    int posY = work.top + std::max(0, (workH - winH) / 2);

    m_hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"LiteShell Mod Hub",
        style, posX, posY, winW, winH,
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

    // Header
    addCtrl(L"STATIC", L"LiteShell Mods v2.1.1", 0, 18, 12, 220, 24, 0, m_titleFont);
    m_lblRam = addCtrl(L"STATIC", L"RAM: -- MB", SS_RIGHT, 244, 15, 242, 20, 0, m_font);

    // Preset Profiles bar
    addCtrl(L"STATIC", L"Profile:", 0, 18, 46, 52, 20, 0, m_font);
    m_cmbProfile = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWN | WS_VSCROLL, 74, 42, 258, 150, IDC_PROF_COMBO, m_font);
    addCtrl(L"BUTTON", L"Save", BS_PUSHBUTTON, 340, 42, 70, 24, IDC_PROF_SAVE, m_font);
    addCtrl(L"BUTTON", L"Delete", BS_PUSHBUTTON, 416, 42, 70, 24, IDC_PROF_DEL, m_font);

    // Taskbar section
    m_chkTaskbar = addCtrl(L"BUTTON", L"Styled Taskbar (Multi-Monitor)", BS_AUTOCHECKBOX, 18, 78, 258, 22, IDC_TASKBAR, m_font);
    m_cmbTbStyle = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 282, 76, 204, 120, IDC_TB_STYLE, m_font);
    SendMessageW(m_cmbTbStyle, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Clear (Transparent)"));
    SendMessageW(m_cmbTbStyle, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Blur"));
    SendMessageW(m_cmbTbStyle, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Acrylic (Frosted)"));

    // Cursor FX section
    m_chkCursor = addCtrl(L"BUTTON", L"Cursor Animation && Motion Blur Afterimage", BS_AUTOCHECKBOX, 18, 108, 468, 22, IDC_CURSOR, m_font);

    addCtrl(L"STATIC", L"Blur Strength:", 0, 36, 137, 108, 20, 0, m_font);
    m_cmbBlur = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 150, 134, 224, 140, IDC_BLUR, m_font);
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Low"));
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Clean (Recommended)"));
    SendMessageW(m_cmbBlur, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Strong"));

    addCtrl(L"STATIC", L"Cursor Anim:", 0, 36, 167, 108, 20, 0, m_font);
    m_cmbAnim = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 150, 164, 224, 140, IDC_ANIM, m_font);
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Off"));
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Click Ripples"));
    SendMessageW(m_cmbAnim, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Halo + Ripples"));
    addCtrl(L"BUTTON", L"Test FX", BS_PUSHBUTTON, 382, 164, 104, 24, IDC_CURSOR_TEST, m_font);

    addCtrl(L"STATIC", L"Accent Colour:", 0, 36, 197, 108, 20, 0, m_font);
    m_btnSwatch = addCtrl(L"BUTTON", L"", BS_OWNERDRAW, 150, 194, 54, 24, IDC_ACCENT_SWATCH, m_font);
    addCtrl(L"BUTTON", L"Choose Colour...", BS_PUSHBUTTON, 212, 194, 162, 24, IDC_ACCENT_PICK, m_font);

    // 4K Live Wallpaper + Playlist section
    addCtrl(L"STATIC", L"4K Live Wallpaper && Playlist (Multi-Monitor, Hardware Decoded):", 0, 18, 228, 468, 18, 0, m_font);
    addCtrl(L"BUTTON", L"Pick Video...", BS_PUSHBUTTON, 18, 250, 106, 26, IDC_WP_PICK, m_font);
    addCtrl(L"BUTTON", L"Playlist...", BS_PUSHBUTTON, 130, 250, 96, 26, IDC_WP_PLAYLIST, m_font);
    addCtrl(L"BUTTON", L"Next", BS_PUSHBUTTON, 232, 250, 64, 26, IDC_WP_NEXT, m_font);
    addCtrl(L"BUTTON", L"Pause", BS_PUSHBUTTON, 302, 250, 88, 26, IDC_WP_PAUSE, m_font);
    addCtrl(L"BUTTON", L"Clear", BS_PUSHBUTTON, 396, 250, 90, 26, IDC_WP_CLEAR, m_font);

    addCtrl(L"STATIC", L"Rotate:", 0, 18, 285, 52, 20, 0, m_font);
    m_cmbInterval = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 74, 282, 96, 140, IDC_WP_INTERVAL, m_font);
    for (int i = 0; i < 5; ++i) {
        SendMessageW(m_cmbInterval, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(INTERVAL_LABELS[i]));
    }
    m_chkShuffle = addCtrl(L"BUTTON", L"Shuffle", BS_AUTOCHECKBOX, 182, 284, 84, 22, IDC_WP_SHUFFLE, m_font);
    m_lblWpFile  = addCtrl(L"STATIC", L"Wallpaper: None", SS_LEFT | SS_ENDELLIPSIS, 272, 285, 214, 20, 0, m_font);

    // Dynamic Notch + Monitor selector section
    m_chkNotch    = addCtrl(L"BUTTON", L"Dynamic Notch (Album Art + Lyrics)", BS_AUTOCHECKBOX, 18, 320, 258, 22, IDC_NOTCH, m_font);
    m_cmbNotchMon = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 282, 318, 204, 140, IDC_NOTCH_MON, m_font);
    addCtrl(L"BUTTON", L"Set Notch GIF / Video...", BS_PUSHBUTTON, 18, 348, 178, 26, IDC_NM_PICK, m_font);
    addCtrl(L"BUTTON", L"Clear Notch Media", BS_PUSHBUTTON, 204, 348, 142, 26, IDC_NM_CLEAR, m_font);
    m_lblNmFile = addCtrl(L"STATIC", L"Notch media: None", SS_LEFT | SS_ENDELLIPSIS, 18, 378, 468, 18, 0, m_font);

    // System toggles
    m_chkPotato    = addCtrl(L"BUTTON", L"Potato PC Mode (30 FPS Cap + Battery Saver Auto-Pause)", BS_AUTOCHECKBOX, 18, 406, 468, 22, IDC_POTATO, m_font);
    m_chkHotkeys   = addCtrl(L"BUTTON", L"Global Hotkeys (Ctrl+Alt: T / C / N / P / H)", BS_AUTOCHECKBOX, 18, 432, 468, 22, IDC_HOTKEYS, m_font);
    m_chkAutoStart = addCtrl(L"BUTTON", L"Start LiteShell automatically with Windows", BS_AUTOCHECKBOX, 18, 458, 468, 22, IDC_AUTOSTART, m_font);

    m_lblHint = addCtrl(L"STATIC", L"T: Taskbar  |  C: Cursor FX  |  N: Notch  |  P: Wallpaper  |  H: Hub",
        SS_LEFT, 18, 486, 468, 18, 0, m_font);

    SetWindowTheme(m_chkTaskbar, L"", L"");
    SetWindowTheme(m_chkCursor, L"", L"");
    SetWindowTheme(m_chkShuffle, L"", L"");
    SetWindowTheme(m_chkNotch, L"", L"");
    SetWindowTheme(m_chkPotato, L"", L"");
    SetWindowTheme(m_chkHotkeys, L"", L"");
    SetWindowTheme(m_chkAutoStart, L"", L"");
}

void HubWindow::PopulateProfiles() {
    if (!m_cmbProfile || !m_cfg) return;
    SendMessageW(m_cmbProfile, CB_RESETCONTENT, 0, 0);
    auto profiles = ListProfiles();
    int sel = -1;
    for (size_t i = 0; i < profiles.size(); ++i) {
        SendMessageW(m_cmbProfile, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(profiles[i].c_str()));
        if (_wcsicmp(profiles[i].c_str(), m_cfg->activeProfile.c_str()) == 0) {
            sel = static_cast<int>(i);
        }
    }
    if (sel >= 0) {
        SendMessageW(m_cmbProfile, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
    } else {
        SetWindowTextW(m_cmbProfile, m_cfg->activeProfile.c_str());
    }
}

void HubWindow::PopulateMonitors() {
    if (!m_cmbNotchMon || !m_cfg) return;
    m_monitors = EnumerateMonitors();
    SendMessageW(m_cmbNotchMon, CB_RESETCONTENT, 0, 0);
    SendMessageW(m_cmbNotchMon, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Primary Monitor"));
    int sel = 0;
    for (size_t i = 0; i < m_monitors.size(); ++i) {
        SendMessageW(m_cmbNotchMon, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m_monitors[i].label.c_str()));
        if (!m_cfg->notchMonitor.empty() &&
            _wcsicmp(m_monitors[i].deviceName.c_str(), m_cfg->notchMonitor.c_str()) == 0) {
            sel = static_cast<int>(i + 1);
        }
    }
    SendMessageW(m_cmbNotchMon, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
}

void HubWindow::UpdateMediaLabels() {
    if (!m_cfg) return;
    if (m_lblWpFile) {
        std::wstring wp;
        if (!m_cfg->playlistFolder.empty()) {
            size_t count = m_cb.onGetPlaylistCount ? m_cb.onGetPlaylistCount() : 0;
            std::wstring cur = m_cfg->wallpaperPath.empty()
                ? L"Empty"
                : std::wstring(PathFindFileNameW(m_cfg->wallpaperPath.c_str()));
            wp = L"Playlist (" + std::to_wstring(count) + L"): " + cur;
        } else if (!m_cfg->wallpaperPath.empty()) {
            wp = L"Video: " + std::wstring(PathFindFileNameW(m_cfg->wallpaperPath.c_str()));
        } else {
            wp = L"Wallpaper: None";
        }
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
    PopulateProfiles();
    PopulateMonitors();
    SendMessageW(m_chkTaskbar, BM_SETCHECK, m_cfg->clearTaskbar ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_cmbTbStyle, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->taskbarStyle), 0);
    SendMessageW(m_chkCursor, BM_SETCHECK, m_cfg->cursorFx ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_cmbBlur, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->blurStrength - 1), 0);
    SendMessageW(m_cmbAnim, CB_SETCURSEL, static_cast<WPARAM>(m_cfg->cursorAnim), 0);
    if (m_btnSwatch) InvalidateRect(m_btnSwatch, nullptr, TRUE);

    int intIdx = 2;
    for (int i = 0; i < 5; ++i) {
        if (INTERVAL_MINS[i] == m_cfg->playlistIntervalMin) { intIdx = i; break; }
    }
    SendMessageW(m_cmbInterval, CB_SETCURSEL, static_cast<WPARAM>(intIdx), 0);
    SendMessageW(m_chkShuffle, BM_SETCHECK, m_cfg->playlistShuffle ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(m_chkNotch, BM_SETCHECK, m_cfg->notchEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_chkPotato, BM_SETCHECK, m_cfg->potatoMode ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(m_chkHotkeys, BM_SETCHECK, m_cfg->hotkeysEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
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
        bool isDim = (ctrl == g_hub->m_lblWpFile || ctrl == g_hub->m_lblNmFile || ctrl == g_hub->m_lblHint);
        SetTextColor(dc, isDim ? DIM_COLOR : FG_COLOR);
        SetBkColor(dc, BG_COLOR);
        return reinterpret_cast<LRESULT>(g_hub->m_bgBrush);
    }
    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (dis && dis->CtlID == IDC_ACCENT_SWATCH && g_hub->m_cfg) {
            HBRUSH fill = CreateSolidBrush(g_hub->m_cfg->accentColor);
            FillRect(dis->hDC, &dis->rcItem, fill);
            DeleteObject(fill);
            HBRUSH frame = CreateSolidBrush(RGB(190, 200, 215));
            FrameRect(dis->hDC, &dis->rcItem, frame);
            DeleteObject(frame);
            return TRUE;
        }
        return FALSE;
    }
    case WM_DISPLAYCHANGE:
        g_hub->PopulateMonitors();
        return 0;
    case WM_TIMER:
        if (wp == RAM_TIMER) g_hub->UpdateRamLabel();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (!g_hub->m_cfg) return 0;

        bool changed = false;
        if (id == IDC_PROF_COMBO && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(g_hub->m_cmbProfile, CB_GETCURSEL, 0, 0));
            if (sel >= 0) {
                wchar_t buf[128]{};
                if (SendMessageW(g_hub->m_cmbProfile, CB_GETLBTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf)) > 0) {
                    if (g_hub->m_cb.onSelectProfile) g_hub->m_cb.onSelectProfile(buf);
                }
            }
            return 0;
        } else if (id == IDC_PROF_SAVE && code == BN_CLICKED) {
            wchar_t buf[128]{};
            GetWindowTextW(g_hub->m_cmbProfile, buf, 128);
            if (g_hub->m_cb.onSaveProfile) g_hub->m_cb.onSaveProfile(buf);
            g_hub->PopulateProfiles();
            return 0;
        } else if (id == IDC_PROF_DEL && code == BN_CLICKED) {
            wchar_t buf[128]{};
            GetWindowTextW(g_hub->m_cmbProfile, buf, 128);
            if (g_hub->m_cb.onDeleteProfile) g_hub->m_cb.onDeleteProfile(buf);
            g_hub->PopulateProfiles();
            return 0;
        } else if (id == IDC_TASKBAR && code == BN_CLICKED) {
            g_hub->m_cfg->clearTaskbar = SendMessageW(g_hub->m_chkTaskbar, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_TB_STYLE && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(g_hub->m_cmbTbStyle, CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel <= 2) { g_hub->m_cfg->taskbarStyle = sel; changed = true; }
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
        } else if ((id == IDC_ACCENT_PICK || id == IDC_ACCENT_SWATCH) && code == BN_CLICKED) {
            g_hub->PickAccentColor();
        } else if (id == IDC_WP_PICK && g_hub->m_cb.onPickWallpaper) {
            g_hub->m_cb.onPickWallpaper();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        } else if (id == IDC_WP_PLAYLIST && g_hub->m_cb.onPickPlaylistFolder) {
            g_hub->m_cb.onPickPlaylistFolder();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        } else if (id == IDC_WP_NEXT && g_hub->m_cb.onNextPlaylistWallpaper) {
            g_hub->m_cb.onNextPlaylistWallpaper();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        } else if (id == IDC_WP_PAUSE && g_hub->m_cb.onTogglePauseWallpaper) {
            g_hub->m_cb.onTogglePauseWallpaper();
        } else if (id == IDC_WP_CLEAR && g_hub->m_cb.onClearWallpaper) {
            g_hub->m_cb.onClearWallpaper();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        } else if (id == IDC_WP_INTERVAL && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(g_hub->m_cmbInterval, CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < 5) { g_hub->m_cfg->playlistIntervalMin = INTERVAL_MINS[sel]; changed = true; }
        } else if (id == IDC_WP_SHUFFLE && code == BN_CLICKED) {
            g_hub->m_cfg->playlistShuffle = SendMessageW(g_hub->m_chkShuffle, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_NOTCH && code == BN_CLICKED) {
            g_hub->m_cfg->notchEnabled = SendMessageW(g_hub->m_chkNotch, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_NOTCH_MON && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(g_hub->m_cmbNotchMon, CB_GETCURSEL, 0, 0));
            if (sel == 0) {
                g_hub->m_cfg->notchMonitor.clear();
                changed = true;
            } else if (sel > 0 && static_cast<size_t>(sel - 1) < g_hub->m_monitors.size()) {
                g_hub->m_cfg->notchMonitor = g_hub->m_monitors[static_cast<size_t>(sel - 1)].deviceName;
                changed = true;
            }
        } else if (id == IDC_NM_PICK && g_hub->m_cb.onPickNotchMedia) {
            g_hub->m_cb.onPickNotchMedia();
            g_hub->UpdateMediaLabels();
        } else if (id == IDC_NM_CLEAR && g_hub->m_cb.onClearNotchMedia) {
            g_hub->m_cb.onClearNotchMedia();
            g_hub->UpdateMediaLabels();
            g_hub->UpdateRamLabel();
        } else if (id == IDC_POTATO && code == BN_CLICKED) {
            g_hub->m_cfg->potatoMode = SendMessageW(g_hub->m_chkPotato, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_HOTKEYS && code == BN_CLICKED) {
            g_hub->m_cfg->hotkeysEnabled = SendMessageW(g_hub->m_chkHotkeys, BM_GETCHECK, 0, 0) == BST_CHECKED;
            changed = true;
        } else if (id == IDC_AUTOSTART && code == BN_CLICKED) {
            bool on = SendMessageW(g_hub->m_chkAutoStart, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_hub->SetAutoStartEnabled(on);
        }
        if (changed && g_hub->m_cb.onConfigChanged) g_hub->m_cb.onConfigChanged();
        return 0;
    }
    case WM_CLOSE:
        KillTimer(hwnd, RAM_TIMER);
        DestroyWindow(hwnd);
        g_hub->m_hwnd = nullptr;
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}
