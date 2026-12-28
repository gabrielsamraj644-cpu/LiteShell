#pragma once
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

struct AppConfig {
    bool clearTaskbar = true;
    int taskbarStyle = 0; // 0 = Clear, 1 = Blur, 2 = Acrylic
    bool cursorFx = true;
    int blurStrength = 2; // 1 = Low, 2 = Clean, 3 = Strong
    int cursorAnim = 2;   // 0 = Off, 1 = Click Ripples, 2 = Halo + Ripples
    COLORREF accentColor = RGB(82, 190, 255);
    bool notchEnabled = true;
    std::wstring notchMonitor; // Empty = Primary, otherwise MONITORINFOEXW::szDevice
    bool potatoMode = false;
    bool hotkeysEnabled = true;
    std::wstring wallpaperPath;
    std::wstring playlistFolder;
    int playlistIntervalMin = 15; // 1, 5, 15, 30, 60
    bool playlistShuffle = false;
    std::wstring notchMediaPath;
    std::wstring activeProfile = L"Default";
};

struct MonitorEntry {
    std::wstring deviceName;
    std::wstring label;
    RECT rcMonitor{};
    bool isPrimary = false;
};

inline BOOL CALLBACK EnumMonitorsHelper(HMONITOR hMon, HDC, LPRECT, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        MonitorEntry e;
        e.deviceName = mi.szDevice;
        e.rcMonitor = mi.rcMonitor;
        e.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        list->push_back(std::move(e));
    }
    return TRUE;
}

inline std::vector<MonitorEntry> EnumerateMonitors() {
    std::vector<MonitorEntry> list;
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorsHelper, reinterpret_cast<LPARAM>(&list));
    std::sort(list.begin(), list.end(), [](const MonitorEntry& a, const MonitorEntry& b) {
        if (a.isPrimary != b.isPrimary) return a.isPrimary;
        if (a.rcMonitor.left != b.rcMonitor.left) return a.rcMonitor.left < b.rcMonitor.left;
        return a.rcMonitor.top < b.rcMonitor.top;
    });
    for (size_t i = 0; i < list.size(); ++i) {
        int w = list[i].rcMonitor.right - list[i].rcMonitor.left;
        int h = list[i].rcMonitor.bottom - list[i].rcMonitor.top;
        wchar_t buf[96]{};
        if (list[i].isPrimary) {
            swprintf_s(buf, L"Monitor %zu (Primary, %dx%d)", i + 1, w, h);
        } else {
            swprintf_s(buf, L"Monitor %zu (%dx%d)", i + 1, w, h);
        }
        list[i].label = buf;
    }
    return list;
}

inline RECT ResolveMonitorRect(const std::wstring& deviceName) {
    auto mons = EnumerateMonitors();
    if (!deviceName.empty()) {
        for (const auto& m : mons) {
            if (_wcsicmp(m.deviceName.c_str(), deviceName.c_str()) == 0) {
                return m.rcMonitor;
            }
        }
    }
    for (const auto& m : mons) {
        if (m.isPrimary) return m.rcMonitor;
    }
    if (!mons.empty()) return mons[0].rcMonitor;
    return RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
}

inline std::wstring GetConfigDir() {
    wchar_t base[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH);
    std::wstring dir;
    if (n > 0 && n < MAX_PATH) {
        dir = std::wstring(base) + L"\\LiteShell";
        CreateDirectoryW(dir.c_str(), nullptr);
    } else {
        GetModuleFileNameW(nullptr, base, MAX_PATH);
        dir = base;
        size_t pos = dir.find_last_of(L"\\/");
        if (pos != std::wstring::npos) dir = dir.substr(0, pos);
    }
    return dir;
}

inline std::wstring GetConfigPath() {
    return GetConfigDir() + L"\\config.ini";
}

inline std::wstring GetProfilesDir() {
    return GetConfigDir() + L"\\profiles";
}

inline std::wstring SanitizeProfileName(const std::wstring& raw) {
    std::wstring out;
    out.reserve(raw.size());
    for (wchar_t ch : raw) {
        if (ch < 32 || ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' ||
            ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') {
            continue;
        }
        out.push_back(ch);
        if (out.size() >= 40) break;
    }
    while (!out.empty() && (iswspace(out.front()) || out.front() == L'.')) out.erase(out.begin());
    while (!out.empty() && (iswspace(out.back()) || out.back() == L'.')) out.pop_back();
    return out;
}

inline std::wstring GetProfilePath(const std::wstring& name) {
    std::wstring clean = SanitizeProfileName(name);
    if (clean.empty()) return {};
    return GetProfilesDir() + L"\\" + clean + L".ini";
}

inline AppConfig LoadConfigFromPath(const std::wstring& p) {
    AppConfig c;
    c.clearTaskbar        = GetPrivateProfileIntW(L"LiteShell", L"ClearTaskbar", 1, p.c_str()) != 0;
    c.taskbarStyle        = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"LiteShell", L"TaskbarStyle", 0, p.c_str())), 0, 2);
    c.cursorFx            = GetPrivateProfileIntW(L"LiteShell", L"CursorFx", 1, p.c_str()) != 0;
    c.blurStrength        = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"LiteShell", L"BlurStrength", 2, p.c_str())), 1, 3);
    c.cursorAnim          = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"LiteShell", L"CursorAnim", 2, p.c_str())), 0, 2);
    c.accentColor         = static_cast<COLORREF>(GetPrivateProfileIntW(L"LiteShell", L"AccentColor", static_cast<int>(RGB(82, 190, 255)), p.c_str())) & 0x00FFFFFFu;
    c.notchEnabled        = GetPrivateProfileIntW(L"LiteShell", L"NotchEnabled", 1, p.c_str()) != 0;
    c.potatoMode          = GetPrivateProfileIntW(L"LiteShell", L"PotatoMode", 0, p.c_str()) != 0;
    c.hotkeysEnabled      = GetPrivateProfileIntW(L"LiteShell", L"HotkeysEnabled", 1, p.c_str()) != 0;
    c.playlistIntervalMin = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"LiteShell", L"PlaylistIntervalMin", 15, p.c_str())), 1, 1440);
    c.playlistShuffle     = GetPrivateProfileIntW(L"LiteShell", L"PlaylistShuffle", 0, p.c_str()) != 0;

    auto readStr = [&](const wchar_t* k, const wchar_t* defVal) {
        wchar_t buf[MAX_PATH * 2]{};
        GetPrivateProfileStringW(L"LiteShell", k, defVal, buf, MAX_PATH * 2, p.c_str());
        return std::wstring(buf);
    };
    c.notchMonitor   = readStr(L"NotchMonitor", L"");
    c.wallpaperPath  = readStr(L"WallpaperPath", L"");
    c.playlistFolder = readStr(L"PlaylistFolder", L"");
    c.notchMediaPath = readStr(L"NotchMediaPath", L"");
    std::wstring prof = SanitizeProfileName(readStr(L"ActiveProfile", L"Default"));
    c.activeProfile  = prof.empty() ? L"Default" : prof;
    return c;
}

inline void SaveConfigToPath(const AppConfig& c, const std::wstring& p) {
    auto putInt = [&](const wchar_t* k, UINT v) {
        wchar_t b[32]{};
        swprintf_s(b, L"%u", v);
        WritePrivateProfileStringW(L"LiteShell", k, b, p.c_str());
    };
    putInt(L"ClearTaskbar",        c.clearTaskbar ? 1u : 0u);
    putInt(L"TaskbarStyle",        static_cast<UINT>(std::clamp(c.taskbarStyle, 0, 2)));
    putInt(L"CursorFx",            c.cursorFx ? 1u : 0u);
    putInt(L"BlurStrength",        static_cast<UINT>(std::clamp(c.blurStrength, 1, 3)));
    putInt(L"CursorAnim",          static_cast<UINT>(std::clamp(c.cursorAnim, 0, 2)));
    putInt(L"AccentColor",         static_cast<UINT>(c.accentColor & 0x00FFFFFFu));
    putInt(L"NotchEnabled",        c.notchEnabled ? 1u : 0u);
    putInt(L"PotatoMode",          c.potatoMode ? 1u : 0u);
    putInt(L"HotkeysEnabled",      c.hotkeysEnabled ? 1u : 0u);
    putInt(L"PlaylistIntervalMin", static_cast<UINT>(std::clamp(c.playlistIntervalMin, 1, 1440)));
    putInt(L"PlaylistShuffle",     c.playlistShuffle ? 1u : 0u);
    WritePrivateProfileStringW(L"LiteShell", L"NotchMonitor",   c.notchMonitor.c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"WallpaperPath",  c.wallpaperPath.c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"PlaylistFolder", c.playlistFolder.c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"NotchMediaPath", c.notchMediaPath.c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"ActiveProfile",  c.activeProfile.c_str(), p.c_str());
}

inline AppConfig LoadConfig() {
    return LoadConfigFromPath(GetConfigPath());
}

inline void SaveConfig(const AppConfig& c) {
    SaveConfigToPath(c, GetConfigPath());
}

inline void EnsureDefaultProfiles(const AppConfig& base) {
    std::wstring dir = GetProfilesDir();
    DWORD attrs = GetFileAttributesW(dir.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) return;

    CreateDirectoryW(dir.c_str(), nullptr);

    AppConfig def = base;
    def.activeProfile = L"Default";
    SaveConfigToPath(def, GetProfilePath(L"Default"));

    AppConfig minimal;
    minimal.clearTaskbar = true;
    minimal.taskbarStyle = 0;
    minimal.cursorFx = false;
    minimal.notchEnabled = true;
    minimal.potatoMode = true;
    minimal.hotkeysEnabled = true;
    minimal.accentColor = RGB(148, 163, 184);
    minimal.activeProfile = L"Minimal";
    SaveConfigToPath(minimal, GetProfilePath(L"Minimal"));

    AppConfig showcase;
    showcase.clearTaskbar = true;
    showcase.taskbarStyle = 2;
    showcase.cursorFx = true;
    showcase.blurStrength = 3;
    showcase.cursorAnim = 2;
    showcase.accentColor = RGB(56, 189, 248);
    showcase.notchEnabled = true;
    showcase.potatoMode = false;
    showcase.hotkeysEnabled = true;
    showcase.activeProfile = L"Showcase";
    SaveConfigToPath(showcase, GetProfilePath(L"Showcase"));
}

inline std::vector<std::wstring> ListProfiles() {
    std::vector<std::wstring> names;
    std::wstring pat = GetProfilesDir() + L"\\*.ini";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring fn = fd.cFileName;
            if (fn.size() > 4) {
                std::wstring stem = fn.substr(0, fn.size() - 4);
                if (!stem.empty()) names.push_back(std::move(stem));
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) {
        bool aDef = (_wcsicmp(a.c_str(), L"Default") == 0);
        bool bDef = (_wcsicmp(b.c_str(), L"Default") == 0);
        if (aDef != bDef) return aDef;
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    return names;
}

inline bool LoadProfile(const std::wstring& name, AppConfig& outCfg) {
    std::wstring clean = SanitizeProfileName(name);
    if (clean.empty()) return false;
    std::wstring path = GetProfilePath(clean);
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    outCfg = LoadConfigFromPath(path);
    outCfg.activeProfile = clean;
    return true;
}

inline std::wstring SaveProfile(const std::wstring& name, const AppConfig& cfg) {
    std::wstring clean = SanitizeProfileName(name);
    if (clean.empty()) return {};
    CreateDirectoryW(GetProfilesDir().c_str(), nullptr);
    AppConfig copy = cfg;
    copy.activeProfile = clean;
    SaveConfigToPath(copy, GetProfilePath(clean));
    return clean;
}

inline bool DeleteProfile(const std::wstring& name) {
    std::wstring clean = SanitizeProfileName(name);
    if (clean.empty()) return false;
    std::wstring path = GetProfilePath(clean);
    return DeleteFileW(path.c_str()) != 0;
}
