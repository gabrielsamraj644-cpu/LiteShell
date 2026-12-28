#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>

struct AppConfig {
    bool clearTaskbar = true;
    bool cursorFx = true;
    int blurStrength = 2;      // 1 = Low, 2 = Clean, 3 = Strong
    int cursorAnim = 2;        // 0 = Off, 1 = Click Ripples, 2 = Halo + Ripples
    bool potatoMode = false;   // 30 FPS FX cap + battery-saver pause
    bool notchEnabled = true;
    std::wstring wallpaperPath;
    std::wstring notchMediaPath;
};

inline std::wstring GetAppDataDir() {
    PWSTR localPath = nullptr;
    std::wstring dir = L".";
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localPath))) {
        dir = std::wstring(localPath) + L"\\LiteShell";
        CoTaskMemFree(localPath);
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

inline std::wstring GetConfigFilePath() {
    return GetAppDataDir() + L"\\config.ini";
}

inline std::wstring ReadIniStr(const wchar_t* key, const std::wstring& path) {
    wchar_t buf[MAX_PATH * 2]{};
    GetPrivateProfileStringW(L"LiteShell", key, L"", buf, MAX_PATH * 2, path.c_str());
    return buf;
}

inline AppConfig LoadConfig() {
    AppConfig c;
    const auto p = GetConfigFilePath();
    c.clearTaskbar = GetPrivateProfileIntW(L"LiteShell", L"ClearTaskbar", 1, p.c_str()) != 0;
    c.cursorFx     = GetPrivateProfileIntW(L"LiteShell", L"CursorFx", 1, p.c_str()) != 0;
    c.blurStrength = GetPrivateProfileIntW(L"LiteShell", L"BlurStrength", 2, p.c_str());
    if (c.blurStrength < 1 || c.blurStrength > 3) c.blurStrength = 2;
    c.cursorAnim   = GetPrivateProfileIntW(L"LiteShell", L"CursorAnim", 2, p.c_str());
    if (c.cursorAnim < 0 || c.cursorAnim > 2) c.cursorAnim = 2;
    c.potatoMode   = GetPrivateProfileIntW(L"LiteShell", L"PotatoMode", 0, p.c_str()) != 0;
    c.notchEnabled = GetPrivateProfileIntW(L"LiteShell", L"NotchEnabled", 1, p.c_str()) != 0;
    c.wallpaperPath  = ReadIniStr(L"WallpaperPath", p);
    c.notchMediaPath = ReadIniStr(L"NotchMediaPath", p);
    return c;
}

inline void SaveConfig(const AppConfig& c) {
    const auto p = GetConfigFilePath();
    auto putBool = [&](const wchar_t* k, bool v) {
        WritePrivateProfileStringW(L"LiteShell", k, v ? L"1" : L"0", p.c_str());
    };
    putBool(L"ClearTaskbar", c.clearTaskbar);
    putBool(L"CursorFx", c.cursorFx);
    putBool(L"PotatoMode", c.potatoMode);
    putBool(L"NotchEnabled", c.notchEnabled);
    WritePrivateProfileStringW(L"LiteShell", L"BlurStrength", std::to_wstring(c.blurStrength).c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"CursorAnim", std::to_wstring(c.cursorAnim).c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"WallpaperPath", c.wallpaperPath.c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"NotchMediaPath", c.notchMediaPath.c_str(), p.c_str());
}
