#pragma once
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <string>

struct AppConfig {
    bool clearTaskbar = true;
    int taskbarStyle = 0; // 0 = Clear, 1 = Blur, 2 = Acrylic
    bool cursorFx = true;
    int blurStrength = 2; // 1 = Low, 2 = Clean, 3 = Strong
    int cursorAnim = 2;   // 0 = Off, 1 = Click Ripples, 2 = Halo + Ripples
    COLORREF accentColor = RGB(82, 190, 255);
    bool notchEnabled = true;
    bool potatoMode = false;
    bool hotkeysEnabled = true;
    std::wstring wallpaperPath;
    std::wstring notchMediaPath;
};

inline std::wstring GetConfigPath() {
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
    return dir + L"\\config.ini";
}

inline AppConfig LoadConfig() {
    AppConfig c;
    std::wstring p = GetConfigPath();
    c.clearTaskbar   = GetPrivateProfileIntW(L"LiteShell", L"ClearTaskbar", 1, p.c_str()) != 0;
    c.taskbarStyle   = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"LiteShell", L"TaskbarStyle", 0, p.c_str())), 0, 2);
    c.cursorFx       = GetPrivateProfileIntW(L"LiteShell", L"CursorFx", 1, p.c_str()) != 0;
    c.blurStrength   = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"LiteShell", L"BlurStrength", 2, p.c_str())), 1, 3);
    c.cursorAnim     = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"LiteShell", L"CursorAnim", 2, p.c_str())), 0, 2);
    c.accentColor    = static_cast<COLORREF>(GetPrivateProfileIntW(L"LiteShell", L"AccentColor", static_cast<int>(RGB(82, 190, 255)), p.c_str())) & 0x00FFFFFFu;
    c.notchEnabled   = GetPrivateProfileIntW(L"LiteShell", L"NotchEnabled", 1, p.c_str()) != 0;
    c.potatoMode     = GetPrivateProfileIntW(L"LiteShell", L"PotatoMode", 0, p.c_str()) != 0;
    c.hotkeysEnabled = GetPrivateProfileIntW(L"LiteShell", L"HotkeysEnabled", 1, p.c_str()) != 0;

    wchar_t buf[MAX_PATH * 2]{};
    GetPrivateProfileStringW(L"LiteShell", L"WallpaperPath", L"", buf, MAX_PATH * 2, p.c_str());
    c.wallpaperPath = buf;

    buf[0] = L'\0';
    GetPrivateProfileStringW(L"LiteShell", L"NotchMediaPath", L"", buf, MAX_PATH * 2, p.c_str());
    c.notchMediaPath = buf;
    return c;
}

inline void SaveConfig(const AppConfig& c) {
    std::wstring p = GetConfigPath();
    auto putInt = [&](const wchar_t* k, UINT v) {
        wchar_t b[32]{};
        swprintf_s(b, L"%u", v);
        WritePrivateProfileStringW(L"LiteShell", k, b, p.c_str());
    };
    putInt(L"ClearTaskbar",   c.clearTaskbar ? 1u : 0u);
    putInt(L"TaskbarStyle",   static_cast<UINT>(std::clamp(c.taskbarStyle, 0, 2)));
    putInt(L"CursorFx",       c.cursorFx ? 1u : 0u);
    putInt(L"BlurStrength",   static_cast<UINT>(std::clamp(c.blurStrength, 1, 3)));
    putInt(L"CursorAnim",     static_cast<UINT>(std::clamp(c.cursorAnim, 0, 2)));
    putInt(L"AccentColor",    static_cast<UINT>(c.accentColor & 0x00FFFFFFu));
    putInt(L"NotchEnabled",   c.notchEnabled ? 1u : 0u);
    putInt(L"PotatoMode",     c.potatoMode ? 1u : 0u);
    putInt(L"HotkeysEnabled", c.hotkeysEnabled ? 1u : 0u);
    WritePrivateProfileStringW(L"LiteShell", L"WallpaperPath", c.wallpaperPath.c_str(), p.c_str());
    WritePrivateProfileStringW(L"LiteShell", L"NotchMediaPath", c.notchMediaPath.c_str(), p.c_str());
}
