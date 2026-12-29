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
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwchar>
#include <random>
#include <vector>

namespace {
constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT_PTR TIMER_PLAYLIST = 9001;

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
    ID_WP_PLAYLIST,
    ID_WP_NEXT,
    ID_WP_SHUFFLE,
    ID_WP_PAUSE,
    ID_WP_CLEAR,
    ID_NOTCH_TOGGLE,
    ID_NOTCH_MEDIA,
    ID_NOTCH_CLEAR,
    ID_POTATO,
    ID_HOTKEYS,
    ID_EXIT = 199,
    ID_PROFILE_BASE = 500,
    ID_MONITOR_BASE = 600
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

std::vector<std::wstring> g_playlistFiles;
size_t g_playlistIdx = 0;
std::wstring g_loadedWpPath;
std::wstring g_loadedNotchMedia;
std::wstring g_loadedPlaylistFolder;
int g_loadedPlaylistInterval = -1;
bool g_loadedPlaylistShuffle = false;

std::vector<std::wstring> g_trayProfiles;
std::vector<MonitorEntry> g_trayMonitors;

bool IsVideoFile(const std::wstring& fn) {
    static constexpr const wchar_t* EXTS[] = { L".mp4", L".mkv", L".webm", L".mov", L".wmv" };
    for (const wchar_t* ext : EXTS) {
        size_t el = wcslen(ext);
        if (fn.size() > el && _wcsicmp(fn.c_str() + fn.size() - el, ext) == 0) return true;
    }
    return false;
}

std::vector<std::wstring> ScanVideoFolder(const std::wstring& folder, bool shuffle) {
    std::vector<std::wstring> files;
    if (folder.empty()) return files;
    std::wstring base = folder;
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    std::wstring pat = base + L"\\*";

    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring fn = fd.cFileName;
            if (IsVideoFile(fn)) {
                files.push_back(base + L"\\" + fn);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    std::sort(files.begin(), files.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });

    if (shuffle && files.size() > 1) {
        std::mt19937_64 rng(GetTickCount64() ^ static_cast<ULONGLONG>(GetCurrentProcessId()));
        std::shuffle(files.begin(), files.end(), rng);
    }
    return files;
}

void SyncPlaylistRuntime(bool forceReload) {
    bool folderChanged = (_wcsicmp(g_cfg.playlistFolder.c_str(), g_loadedPlaylistFolder.c_str()) != 0);
    bool shuffleChanged = (g_cfg.playlistShuffle != g_loadedPlaylistShuffle);
    bool intervalChanged = (g_cfg.playlistIntervalMin != g_loadedPlaylistInterval);

    if (!forceReload && !folderChanged && !shuffleChanged && !intervalChanged) return;

    if (g_trayHwnd) KillTimer(g_trayHwnd, TIMER_PLAYLIST);
    g_loadedPlaylistFolder = g_cfg.playlistFolder;
    g_loadedPlaylistShuffle = g_cfg.playlistShuffle;
    g_loadedPlaylistInterval = g_cfg.playlistIntervalMin;

    if (g_cfg.playlistFolder.empty()) {
        g_playlistFiles.clear();
        g_playlistIdx = 0;
        return;
    }

    if (forceReload || folderChanged || shuffleChanged || g_playlistFiles.empty()) {
        g_playlistFiles = ScanVideoFolder(g_cfg.playlistFolder, g_cfg.playlistShuffle);
        g_playlistIdx = 0;
        if (!g_playlistFiles.empty()) {
            bool matched = false;
            if (!g_cfg.wallpaperPath.empty()) {
                for (size_t i = 0; i < g_playlistFiles.size(); ++i) {
                    if (_wcsicmp(g_playlistFiles[i].c_str(), g_cfg.wallpaperPath.c_str()) == 0) {
                        g_playlistIdx = i;
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                g_cfg.wallpaperPath = g_playlistFiles[0];
            }
        }
    }

    if (g_trayHwnd && !g_playlistFiles.empty()) {
        UINT intervalMs = static_cast<UINT>(std::clamp(g_cfg.playlistIntervalMin, 1, 1440)) * 60000u;
        SetTimer(g_trayHwnd, TIMER_PLAYLIST, intervalMs, nullptr);
    }
}

void AdvancePlaylist(bool manual) {
    if (g_cfg.playlistFolder.empty()) return;
    if (g_playlistFiles.empty()) {
        g_playlistFiles = ScanVideoFolder(g_cfg.playlistFolder, g_cfg.playlistShuffle);
        g_playlistIdx = 0;
    }
    if (g_playlistFiles.empty()) return;

    if (!manual) {
        if (g_wp.IsManuallyPaused()) return;
        if (g_cfg.potatoMode) {
            SYSTEM_POWER_STATUS sps{};
            if (GetSystemPowerStatus(&sps) && sps.ACLineStatus == 0) return;
        }
    }

    if (g_playlistFiles.size() == 1 &&
        _wcsicmp(g_playlistFiles[0].c_str(), g_loadedWpPath.c_str()) == 0) {
        return;
    }

    std::wstring prev = g_cfg.wallpaperPath;
    g_playlistIdx = (g_playlistIdx + 1) % g_playlistFiles.size();
    if (g_playlistIdx == 0 && g_cfg.playlistShuffle && g_playlistFiles.size() > 2) {
        std::mt19937_64 rng(GetTickCount64() ^ static_cast<ULONGLONG>(GetCurrentProcessId()));
        std::shuffle(g_playlistFiles.begin(), g_playlistFiles.end(), rng);
        if (_wcsicmp(g_playlistFiles[0].c_str(), prev.c_str()) == 0) {
            std::swap(g_playlistFiles[0], g_playlistFiles[1]);
        }
    }

    const std::wstring& nextPath = g_playlistFiles[g_playlistIdx];
    if (g_wp.SetVideo(nextPath)) {
        g_cfg.wallpaperPath = nextPath;
        g_loadedWpPath = nextPath;
        SaveConfig(g_cfg);
        g_hub.SyncFromConfig();
    }
}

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

std::wstring PickFolder(HWND owner) {
    std::wstring result;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(dlg.GetAddressOf())))) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
        }
        dlg->SetTitle(L"Select Wallpaper Playlist Folder");
        if (SUCCEEDED(dlg->Show(owner))) {
            Microsoft::WRL::ComPtr<IShellItem> item;
            if (SUCCEEDED(dlg->GetResult(item.GetAddressOf()))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    result = path;
                    CoTaskMemFree(path);
                }
            }
        }
    }
    return result;
}

void ApplyAllConfig(bool syncMedia = false) {
    g_taskbar.SetStyle(g_cfg.taskbarStyle);
    g_taskbar.SetEnabled(g_cfg.clearTaskbar);
    g_cursor.SetEnabled(g_cfg.cursorFx);
    g_cursor.SetBlurStrength(g_cfg.blurStrength);
    g_cursor.SetAnimStyle(g_cfg.cursorAnim);
    g_cursor.SetPotatoMode(g_cfg.potatoMode);
    g_cursor.SetAccentColor(g_cfg.accentColor);
    g_wp.SetPotatoMode(g_cfg.potatoMode);
    g_notch.SetMonitor(g_cfg.notchMonitor);
    g_notch.SetEnabled(g_cfg.notchEnabled);
    g_notch.SetPotatoMode(g_cfg.potatoMode);
    g_notch.SetAccentColor(g_cfg.accentColor);

    SyncPlaylistRuntime(false);

    if (syncMedia || _wcsicmp(g_cfg.wallpaperPath.c_str(), g_loadedWpPath.c_str()) != 0) {
        if (g_cfg.wallpaperPath.empty()) {
            g_wp.Clear();
            g_loadedWpPath.clear();
        } else if (g_wp.SetVideo(g_cfg.wallpaperPath)) {
            g_loadedWpPath = g_cfg.wallpaperPath;
        }
    }
    if (syncMedia || _wcsicmp(g_cfg.notchMediaPath.c_str(), g_loadedNotchMedia.c_str()) != 0) {
        g_notch.SetMedia(g_cfg.notchMediaPath);
        g_loadedNotchMedia = g_cfg.notchMediaPath;
    }

    UpdateHotkeys();
    SaveConfig(g_cfg);
}

void SelectProfileByName(const std::wstring& name) {
    AppConfig loaded;
    if (LoadProfile(name, loaded)) {
        g_cfg = std::move(loaded);
        ApplyAllConfig(true);
        g_hub.SyncFromConfig();
    }
}

void PickWallpaperSingle(HWND owner) {
    auto p = PickFile(owner, L"Video Files\0*.mp4;*.mkv;*.webm;*.mov;*.wmv\0All Files\0*.*\0");
    if (!p.empty() && g_wp.SetVideo(p)) {
        g_cfg.playlistFolder.clear();
        g_cfg.wallpaperPath = p;
        g_loadedWpPath = p;
        SyncPlaylistRuntime(true);
        SaveConfig(g_cfg);
    }
}

void PickPlaylistFolderAction(HWND owner) {
    auto folder = PickFolder(owner);
    if (folder.empty()) return;
    g_cfg.playlistFolder = folder;
    SyncPlaylistRuntime(true);
    if (!g_playlistFiles.empty()) {
        if (g_wp.SetVideo(g_cfg.wallpaperPath)) {
            g_loadedWpPath = g_cfg.wallpaperPath;
        }
    }
    SaveConfig(g_cfg);
}

void ClearWallpaperAction() {
    g_cfg.playlistFolder.clear();
    g_cfg.wallpaperPath.clear();
    g_loadedWpPath.clear();
    SyncPlaylistRuntime(true);
    g_wp.Clear();
    SaveConfig(g_cfg);
}

void OpenModHub() {
    HubCallbacks cb;
    cb.onConfigChanged = []() { ApplyAllConfig(false); };
    cb.onTestCursorFx = []() { g_cursor.TriggerDemo(); };
    cb.onPickWallpaper = []() { PickWallpaperSingle(g_trayHwnd); };
    cb.onPickPlaylistFolder = []() { PickPlaylistFolderAction(g_trayHwnd); };
    cb.onNextPlaylistWallpaper = []() { AdvancePlaylist(true); };
    cb.onTogglePauseWallpaper = []() { g_wp.ToggleManualPause(); };
    cb.onClearWallpaper = []() { ClearWallpaperAction(); };
    cb.onPickNotchMedia = []() {
        auto p = PickFile(g_trayHwnd, L"GIF & Video\0*.gif;*.mp4;*.webm;*.mov\0All Files\0*.*\0");
        if (!p.empty()) {
            g_cfg.notchMediaPath = p;
            g_loadedNotchMedia = p;
            g_notch.SetMedia(p);
            SaveConfig(g_cfg);
        }
    };
    cb.onClearNotchMedia = []() {
        g_cfg.notchMediaPath.clear();
        g_loadedNotchMedia.clear();
        g_notch.SetMedia(L"");
        SaveConfig(g_cfg);
    };
    cb.onSelectProfile = [](const std::wstring& name) { SelectProfileByName(name); };
    cb.onSaveProfile = [](const std::wstring& name) {
        std::wstring saved = SaveProfile(name, g_cfg);
        if (!saved.empty()) {
            g_cfg.activeProfile = saved;
            SaveConfig(g_cfg);
        }
    };
    cb.onDeleteProfile = [](const std::wstring& name) {
        std::wstring clean = SanitizeProfileName(name);
        if (!clean.empty() && _wcsicmp(clean.c_str(), L"Default") != 0) {
            if (DeleteProfile(clean) && _wcsicmp(g_cfg.activeProfile.c_str(), clean.c_str()) == 0) {
                g_cfg.activeProfile = L"Default";
                SaveConfig(g_cfg);
            }
        }
    };
    cb.onGetWorkerRamMB = []() { return g_wp.GetWorkerRamMB() + g_notch.GetWorkerRamMB(); };
    cb.onGetPlaylistCount = []() { return g_playlistFiles.size(); };
    g_hub.Show(g_inst, &g_cfg, std::move(cb));
}

void ShowTrayMenu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN_HUB, L"Open LiteShell Mod Hub...");

    // Profiles submenu
    g_trayProfiles = ListProfiles();
    HMENU profMenu = CreatePopupMenu();
    const size_t pCap = std::min<size_t>(g_trayProfiles.size(), 32);
    for (size_t i = 0; i < pCap; ++i) {
        UINT flags = MF_STRING | (_wcsicmp(g_trayProfiles[i].c_str(), g_cfg.activeProfile.c_str()) == 0 ? MF_CHECKED : 0);
        AppendMenuW(profMenu, flags, ID_PROFILE_BASE + static_cast<UINT>(i), g_trayProfiles[i].c_str());
    }
    if (pCap == 0) AppendMenuW(profMenu, MF_STRING | MF_GRAYED, 0, L"(No profiles)");
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(profMenu), L"Profiles");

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
    AppendMenuW(m, MF_STRING, ID_WP_PLAYLIST, L"Set Wallpaper Playlist Folder...");
    AppendMenuW(m, MF_STRING | (g_playlistFiles.size() < 2 ? MF_GRAYED : 0), ID_WP_NEXT, L"Next Playlist Wallpaper");
    AppendMenuW(m, MF_STRING | (g_cfg.playlistShuffle ? MF_CHECKED : 0), ID_WP_SHUFFLE, L"Playlist Shuffle");
    AppendMenuW(m, MF_STRING | (g_wp.IsManuallyPaused() ? MF_CHECKED : 0), ID_WP_PAUSE, L"Pause Wallpaper");
    AppendMenuW(m, MF_STRING, ID_WP_CLEAR, L"Clear Wallpaper");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_cfg.notchEnabled ? MF_CHECKED : 0), ID_NOTCH_TOGGLE, L"Dynamic Notch");

    // Notch Monitor submenu
    g_trayMonitors = EnumerateMonitors();
    HMENU monMenu = CreatePopupMenu();
    AppendMenuW(monMenu, MF_STRING | (g_cfg.notchMonitor.empty() ? MF_CHECKED : 0), ID_MONITOR_BASE, L"Primary Monitor");
    const size_t mCap = std::min<size_t>(g_trayMonitors.size(), 15);
    for (size_t i = 0; i < mCap; ++i) {
        bool active = !g_cfg.notchMonitor.empty() &&
            (_wcsicmp(g_trayMonitors[i].deviceName.c_str(), g_cfg.notchMonitor.c_str()) == 0);
        AppendMenuW(monMenu, MF_STRING | (active ? MF_CHECKED : 0),
            ID_MONITOR_BASE + 1 + static_cast<UINT>(i), g_trayMonitors[i].label.c_str());
    }
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(monMenu), L"Notch Monitor");

    AppendMenuW(m, MF_STRING, ID_NOTCH_MEDIA, L"Set Notch GIF / Video...");
    AppendMenuW(m, MF_STRING, ID_NOTCH_CLEAR, L"Clear Notch Media");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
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
    if (msg == WM_TIMER && wp == TIMER_PLAYLIST) {
        AdvancePlaylist(false);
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
        ApplyAllConfig(false);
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
        UINT id = LOWORD(wp);
        if (id >= ID_PROFILE_BASE && id < ID_PROFILE_BASE + 32) {
            size_t idx = static_cast<size_t>(id - ID_PROFILE_BASE);
            if (idx < g_trayProfiles.size()) SelectProfileByName(g_trayProfiles[idx]);
            return 0;
        }
        if (id >= ID_MONITOR_BASE && id < ID_MONITOR_BASE + 16) {
            size_t idx = static_cast<size_t>(id - ID_MONITOR_BASE);
            if (idx == 0) {
                g_cfg.notchMonitor.clear();
            } else if (idx - 1 < g_trayMonitors.size()) {
                g_cfg.notchMonitor = g_trayMonitors[idx - 1].deviceName;
            }
            ApplyAllConfig(false);
            g_hub.SyncFromConfig();
            return 0;
        }
        switch (id) {
        case ID_OPEN_HUB: OpenModHub(); return 0;
        case ID_TASKBAR:  g_cfg.clearTaskbar = !g_cfg.clearTaskbar; break;
        case ID_TB_CLEAR:   g_cfg.taskbarStyle = 0; g_cfg.clearTaskbar = true; break;
        case ID_TB_BLUR:    g_cfg.taskbarStyle = 1; g_cfg.clearTaskbar = true; break;
        case ID_TB_ACRYLIC: g_cfg.taskbarStyle = 2; g_cfg.clearTaskbar = true; break;
        case ID_CURSOR_FX:  g_cfg.cursorFx = !g_cfg.cursorFx; break;
        case ID_BLUR_LOW:    g_cfg.blurStrength = 1; break;
        case ID_BLUR_CLEAN:  g_cfg.blurStrength = 2; break;
        case ID_BLUR_STRONG: g_cfg.blurStrength = 3; break;
        case ID_WP_SET:      PickWallpaperSingle(hwnd); g_hub.SyncFromConfig(); return 0;
        case ID_WP_PLAYLIST: PickPlaylistFolderAction(hwnd); g_hub.SyncFromConfig(); return 0;
        case ID_WP_NEXT:     AdvancePlaylist(true); return 0;
        case ID_WP_SHUFFLE:  g_cfg.playlistShuffle = !g_cfg.playlistShuffle; break;
        case ID_WP_PAUSE:    g_wp.ToggleManualPause(); return 0;
        case ID_WP_CLEAR:    ClearWallpaperAction(); g_hub.SyncFromConfig(); return 0;
        case ID_NOTCH_TOGGLE: g_cfg.notchEnabled = !g_cfg.notchEnabled; break;
        case ID_NOTCH_MEDIA: {
            auto p = PickFile(hwnd, L"GIF & Video\0*.gif;*.mp4;*.webm;*.mov\0All Files\0*.*\0");
            if (!p.empty()) {
                g_cfg.notchMediaPath = p;
                g_loadedNotchMedia = p;
                g_notch.SetMedia(p);
                SaveConfig(g_cfg);
                g_hub.SyncFromConfig();
            }
            return 0;
        }
        case ID_NOTCH_CLEAR:
            g_cfg.notchMediaPath.clear();
            g_loadedNotchMedia.clear();
            g_notch.SetMedia(L"");
            SaveConfig(g_cfg);
            g_hub.SyncFromConfig();
            return 0;
        case ID_POTATO:  g_cfg.potatoMode = !g_cfg.potatoMode; break;
        case ID_HOTKEYS: g_cfg.hotkeysEnabled = !g_cfg.hotkeysEnabled; break;
        case ID_EXIT:
            SaveConfig(g_cfg);
            PostQuitMessage(0);
            return 0;
        }
        ApplyAllConfig(false);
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
    EnsureDefaultProfiles(g_cfg);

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
    wcscpy_s(g_nid.szTip, L"LiteShell v2.1.1 (Click for Mod Hub)");
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    g_taskbar.Start(g_cfg.clearTaskbar, g_cfg.taskbarStyle);
    g_cursor.Start(inst, g_cfg.cursorFx, g_cfg.blurStrength, g_cfg.cursorAnim,
                   g_cfg.potatoMode, g_cfg.accentColor);
    SyncPlaylistRuntime(true);
    g_wp.Start(inst, g_cfg.wallpaperPath, g_cfg.potatoMode);
    g_loadedWpPath = g_cfg.wallpaperPath;
    g_media.Start();
    g_notch.Start(inst, &g_media, g_cfg.notchEnabled, g_cfg.notchMediaPath,
                  g_cfg.notchMonitor, g_cfg.potatoMode, g_cfg.accentColor);
    g_loadedNotchMedia = g_cfg.notchMediaPath;
    UpdateHotkeys();

    OpenModHub();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    SaveConfig(g_cfg);
    if (g_trayHwnd) KillTimer(g_trayHwnd, TIMER_PLAYLIST);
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
