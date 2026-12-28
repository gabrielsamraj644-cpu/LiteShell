#include "config.h"
#include "resource.h"
#include "media_worker.h"
#include "taskbar_mod.h"
#include "cursor_fx.h"
#include "wallpaper_mod.h"
#include "media_lyrics.h"
#include "notch_mod.h"
#include "hub_window.h"
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <cwchar>

namespace {
constexpr UINT WM_TRAY = WM_APP + 1;

enum HotkeyId {
    HK_TASKBAR = 1,
    HK_CURSOR,
    HK_NOTCH,
    HK_WP_PAUSE,
    HK_HUB
};

enum MenuId {
    ID_OPEN_HUB = 100,
    ID_TASKBAR,
    ID_TB_CLEAR,
    ID_TB_BLUR,
    ID_TB_ACRYLIC,
    ID_CURSOR_FX,
    ID_BLUR_LOW,
    ID_BLUR_CLEAN,
    ID_BLUR_STRONG,
    ID_WP_SET,
    ID_WP_PAUSE,
    ID_WP_CLEAR,
    ID_NOTCH_TOGGLE,
    ID_NOTCH_MEDIA,
    ID_NOTCH_CLEAR,
    ID_POTATO,
    ID_HOTKEYS,
    ID_EXIT
};

HINSTANCE g_inst = nullptr;
HWND g_trayHwnd = nullptr;
HICON g_trayIcon = nullptr;
UINT g_wmTaskbarCreated = 0;
AppConfig g_cfg;
TaskbarMod g_taskbar;
CursorFxMod g_cursor;
WallpaperMod g_wp;
MediaLyricsService g_media;
NotchMod g_notch;
HubWindow g_hub;
NOTIFYICONDATAW g_nid{};

void UnregisterAllHotkeys() {
    if (!g_trayHwnd) return;
    UnregisterHotKey(g_trayHwnd, HK_TASKBAR);
    UnregisterHotKey(g_trayHwnd, HK_CURSOR);
    UnregisterHotKey(g_trayHwnd, HK_NOTCH);
    UnregisterHotKey(g_trayHwnd, HK_WP_PAUSE);
    UnregisterHotKey(g_trayHwnd, HK_HUB);
}

void UpdateHotkeys() {
    UnregisterAllHotkeys();
    if (!g_trayHwnd || !g_cfg.hotkeysEnabled) return;
    const UINT mods = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    RegisterHotKey(g_trayHwnd, HK_TASKBAR,  mods, 'T');
    RegisterHotKey(g_trayHwnd, HK_CURSOR,   mods, 'C');
    RegisterHotKey(g_trayHwnd, HK_NOTCH,    mods, 'N');
    RegisterHotKey(g_trayHwnd, HK_WP_PAUSE, mods, 'P');
    RegisterHotKey(g_trayHwnd, HK_HUB,      mods, 'H');
}

std::wstring PickFile(HWND owner, const wchar_t* filter) {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{ sizeof(ofn) };
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) return file;
    return {};
}

void ApplyAllConfig() {
    g_taskbar.SetStyle(g_cfg.taskbarStyle);
    g_taskbar.SetEnabled(g_cfg.clearTaskbar);
    g_cursor.SetEnabled(g_cfg.cursorFx);
    g_cursor.SetBlurStrength(g_cfg.blurStrength);
    g_cursor.SetAnimStyle(g_cfg.cursorAnim);
    g_cursor.SetPotatoMode(g_cfg.potatoMode);
    g_cursor.SetAccentColor(g_cfg.accentColor);
    g_wp.SetPotatoMode(g_cfg.potatoMode);
    g_notch.SetEnabled(g_cfg.notchEnabled);
    g_notch.SetPotatoMode(g_cfg.potatoMode);
    g_notch.SetAccentColor(g_cfg.accentColor);
    UpdateHotkeys();
    SaveConfig(g_cfg);
}

void OpenModHub() {
    HubCallbacks cb;
    cb.onConfigChanged = []() { ApplyAllConfig(); };
    cb.onTestCursorFx = []() { g_cursor.TriggerDemo(); };
    cb.onPickWallpaper = []() {
        auto p = PickFile(g_trayHwnd, L"Video Files\0*.mp4;*.mkv;*.webm;*.mov;*.wmv\0All Files\0*.*\0");
        if (!p.empty() && g_wp.SetVideo(p)) { g_cfg.wallpaperPath = p; SaveConfig(g_cfg); }
    };
    cb.onTogglePauseWallpaper = []() { g_wp.ToggleManualPause(); };
    cb.onClearWallpaper = []() { g_cfg.wallpaperPath.clear(); g_wp.Clear(); SaveConfig(g_cfg); };
    cb.onPickNotchMedia = []() {
        auto p = PickFile(g_trayHwnd, L"GIF & Video\0*.gif;*.mp4;*.webm;*.mov\0All Files\0*.*\0");
        if (!p.empty()) { g_cfg.notchMediaPath = p; g_notch.SetMedia(p); SaveConfig(g_cfg); }
    };
    cb.onClearNotchMedia = []() { g_cfg.notchMediaPath.clear(); g_notch.SetMedia(L""); SaveConfig(g_cfg); };
    cb.onGetWorkerRamMB = []() { return g_wp.GetWorkerRamMB() + g_notch.GetWorkerRamMB(); };
    g_hub.Show(g_inst, &g_cfg, std::move(cb));
}

void ShowTrayMenu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN_HUB, L"Open LiteShell Mod Hub...");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_cfg.clearTaskbar ? MF_CHECKED : 0), ID_TASKBAR, L"Styled Taskbar");
    AppendMenuW(m, MF_STRING | (g_cfg.taskbarStyle == 0 ? MF_CHECKED : 0), ID_TB_CLEAR, L"  Style: Clear");
    AppendMenuW(m, MF_STRING | (g_cfg.taskbarStyle == 1 ? MF_CHECKED : 0), ID_TB_BLUR, L"  Style: Blur");
    AppendMenuW(m, MF_STRING | (g_cfg.taskbarStyle == 2 ? MF_CHECKED : 0), ID_TB_ACRYLIC, L"  Style: Acrylic");
    AppendMenuW(m, MF_STRING | (g_cfg.cursorFx ? MF_CHECKED : 0), ID_CURSOR_FX, L"Cursor Animation && Blur");
    AppendMenuW(m, MF_STRING | (g_cfg.blurStrength == 1 ? MF_CHECKED : 0), ID_BLUR_LOW, L"  Blur: Low");
    AppendMenuW(m, MF_STRING | (g_cfg.blurStrength == 2 ? MF_CHECKED : 0), ID_BLUR_CLEAN, L"  Blur: Clean");
    AppendMenuW(m, MF_STRING | (g_cfg.blurStrength == 3 ? MF_CHECKED : 0), ID_BLUR_STRONG, L"  Blur: Strong");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_WP_SET, L"Set 4K Live Wallpaper...");
    AppendMenuW(m, MF_STRING | (g_wp.IsManuallyPaused() ? MF_CHECKED : 0), ID_WP_PAUSE, L"Pause Wallpaper");
    AppendMenuW(m, MF_STRING, ID_WP_CLEAR, L"Clear Wallpaper");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_cfg.notchEnabled ? MF_CHECKED : 0), ID_NOTCH_TOGGLE, L"Dynamic Notch");
    AppendMenuW(m, MF_STRING, ID_NOTCH_MEDIA, L"Set Notch GIF / Video...");
    AppendMenuW(m, MF_STRING, ID_NOTCH_CLEAR, L"Clear Notch Media");
    AppendMenuW(m, MF_STRING | (g_cfg.potatoMode ? MF_CHECKED : 0), ID_POTATO, L"Potato PC Mode");
    AppendMenuW(m, MF_STRING | (g_cfg.hotkeysEnabled ? MF_CHECKED : 0), ID_HOTKEYS, L"Global Hotkeys");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit LiteShell");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(m);
}

LRESULT CALLBACK TrayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_wmTaskbarCreated && msg == g_wmTaskbarCreated) {
        Shell_NotifyIconW(NIM_ADD, &g_nid);
        g_taskbar.ApplyNow();
        return 0;
    }
    if (msg == WM_HOTKEY) {
        switch (static_cast<int>(wp)) {
        case HK_TASKBAR:  g_cfg.clearTaskbar = !g_cfg.clearTaskbar; break;
        case HK_CURSOR:   g_cfg.cursorFx = !g_cfg.cursorFx; break;
        case HK_NOTCH:    g_cfg.notchEnabled = !g_cfg.notchEnabled; break;
        case HK_WP_PAUSE: g_wp.ToggleManualPause(); return 0;
        case HK_HUB:      OpenModHub(); return 0;
        default:          return 0;
        }
        ApplyAllConfig();
        g_hub.SyncFromConfig();
        return 0;
    }
    if (msg == WM_TRAY) {
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
            OpenModHub();
            return 0;
        }
        if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
            ShowTrayMenu(hwnd);
            return 0;
        }
    }
    if (msg == WM_COMMAND) {
        switch (LOWORD(wp)) {
        case ID_OPEN_HUB: OpenModHub(); return 0;
        case ID_TASKBAR:  g_cfg.clearTaskbar = !g_cfg.clearTaskbar; break;
        case ID_TB_CLEAR:   g_cfg.taskbarStyle = 0; g_cfg.clearTaskbar = true; break;
        case ID_TB_BLUR:    g_cfg.taskbarStyle = 1; g_cfg.clearTaskbar = true; break;
        case ID_TB_ACRYLIC: g_cfg.taskbarStyle = 2; g_cfg.clearTaskbar = true; break;
        case ID_CURSOR_FX:  g_cfg.cursorFx = !g_cfg.cursorFx; break;
        case ID_BLUR_LOW:    g_cfg.blurStrength = 1; break;
        case ID_BLUR_CLEAN:  g_cfg.blurStrength = 2; break;
        case ID_BLUR_STRONG: g_cfg.blurStrength = 3; break;
        case ID_WP_SET: {
            auto p = PickFile(hwnd, L"Video Files\0*.mp4;*.mkv;*.webm;*.mov;*.wmv\0All Files\0*.*\0");
            if (!p.empty() && g_wp.SetVideo(p)) g_cfg.wallpaperPath = p;
            break;
        }
        case ID_WP_PAUSE: g_wp.ToggleManualPause(); return 0;
        case ID_WP_CLEAR: g_cfg.wallpaperPath.clear(); g_wp.Clear(); break;
        case ID_NOTCH_TOGGLE: g_cfg.notchEnabled = !g_cfg.notchEnabled; break;
        case ID_NOTCH_MEDIA: {
            auto p = PickFile(hwnd, L"GIF & Video\0*.gif;*.mp4;*.webm;*.mov\0All Files\0*.*\0");
            if (!p.empty()) { g_cfg.notchMediaPath = p; g_notch.SetMedia(p); }
            break;
        }
        case ID_NOTCH_CLEAR: g_cfg.notchMediaPath.clear(); g_notch.SetMedia(L""); break;
        case ID_POTATO:  g_cfg.potatoMode = !g_cfg.potatoMode; break;
        case ID_HOTKEYS: g_cfg.hotkeysEnabled = !g_cfg.hotkeysEnabled; break;
        case ID_EXIT:
            SaveConfig(g_cfg);
            PostQuitMessage(0);
            return 0;
        }
        ApplyAllConfig();
        g_hub.SyncFromConfig();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int) {
    if (cmdLine && wcsstr(cmdLine, L"--media-worker") != nullptr) {
        return RunMediaWorker(inst);
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"LiteShell_SingleInstance_Mutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    g_inst = inst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    g_cfg = LoadConfig();

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = TrayProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"LiteShellTray";
    RegisterClassExW(&wc);
    g_trayHwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"LiteShell",
        WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);

    g_trayIcon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_LITESHELL),
        IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_trayHwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_trayIcon ? g_trayIcon : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"LiteShell v2.0 (Click for Mod Hub)");
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    g_taskbar.Start(g_cfg.clearTaskbar, g_cfg.taskbarStyle);
    g_cursor.Start(inst, g_cfg.cursorFx, g_cfg.blurStrength, g_cfg.cursorAnim,
                   g_cfg.potatoMode, g_cfg.accentColor);
    g_wp.Start(inst, g_cfg.wallpaperPath, g_cfg.potatoMode);
    g_media.Start();
    g_notch.Start(inst, &g_media, g_cfg.notchEnabled, g_cfg.notchMediaPath,
                  g_cfg.potatoMode, g_cfg.accentColor);
    UpdateHotkeys();

    OpenModHub();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    SaveConfig(g_cfg);
    UnregisterAllHotkeys();
    g_hub.Close();
    g_notch.Shutdown();
    g_media.Stop();
    g_wp.Shutdown();
    g_cursor.Shutdown();
    g_taskbar.Shutdown();

    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    if (g_trayIcon) DestroyIcon(g_trayIcon);
    DestroyWindow(g_trayHwnd);
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
