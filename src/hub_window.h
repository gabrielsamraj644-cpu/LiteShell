#pragma once
#include "config.h"
#include <windows.h>
#include <functional>

struct HubCallbacks {
    std::function<void()> onConfigChanged;
    std::function<void()> onPickWallpaper;
    std::function<void()> onTogglePauseWallpaper;
    std::function<void()> onClearWallpaper;
    std::function<void()> onPickNotchMedia;
    std::function<void()> onClearNotchMedia;
};

class HubWindow {
public:
    void Show(HINSTANCE inst, AppConfig* cfg, HubCallbacks cb);
    void SyncFromConfig();
    void Close();

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    void CreateControls();
    void UpdateRamLabel();

    HINSTANCE m_inst = nullptr;
    HWND m_hwnd = nullptr;
    AppConfig* m_cfg = nullptr;
    HubCallbacks m_cb;

    HFONT m_font = nullptr;
    HFONT m_titleFont = nullptr;
    HBRUSH m_bgBrush = nullptr;

    HWND m_chkTaskbar = nullptr;
    HWND m_chkCursor = nullptr;
    HWND m_cmbBlur = nullptr;
    HWND m_cmbAnim = nullptr;
    HWND m_chkNotch = nullptr;
    HWND m_chkPotato = nullptr;
    HWND m_lblRam = nullptr;
};
