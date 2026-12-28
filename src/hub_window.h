#pragma once
#include "config.h"
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

struct HubCallbacks {
    std::function<void()> onConfigChanged;
    std::function<void()> onTestCursorFx;
    std::function<void()> onPickWallpaper;
    std::function<void()> onPickPlaylistFolder;
    std::function<void()> onNextPlaylistWallpaper;
    std::function<void()> onTogglePauseWallpaper;
    std::function<void()> onClearWallpaper;
    std::function<void()> onPickNotchMedia;
    std::function<void()> onClearNotchMedia;
    std::function<void(const std::wstring&)> onSelectProfile;
    std::function<void(const std::wstring&)> onSaveProfile;
    std::function<void(const std::wstring&)> onDeleteProfile;
    std::function<double()> onGetWorkerRamMB;
    std::function<size_t()> onGetPlaylistCount;
};

class HubWindow {
public:
    void Show(HINSTANCE inst, AppConfig* cfg, HubCallbacks cb);
    void SyncFromConfig();
    void Close();

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    void CreateControls();
    void PopulateProfiles();
    void PopulateMonitors();
    void UpdateRamLabel();
    void UpdateMediaLabels();
    void PickAccentColor();
    bool IsAutoStartEnabled() const;
    void SetAutoStartEnabled(bool enabled);

    HINSTANCE m_inst = nullptr;
    HWND m_hwnd = nullptr;
    AppConfig* m_cfg = nullptr;
    HubCallbacks m_cb;
    float m_scale = 1.0f;

    std::vector<MonitorEntry> m_monitors;

    HFONT m_font = nullptr;
    HFONT m_titleFont = nullptr;
    HBRUSH m_bgBrush = nullptr;
    HICON m_iconBig = nullptr;
    HICON m_iconSmall = nullptr;

    HWND m_cmbProfile = nullptr;
    HWND m_chkTaskbar = nullptr;
    HWND m_cmbTbStyle = nullptr;
    HWND m_chkCursor = nullptr;
    HWND m_cmbBlur = nullptr;
    HWND m_cmbAnim = nullptr;
    HWND m_btnSwatch = nullptr;
    HWND m_cmbInterval = nullptr;
    HWND m_chkShuffle = nullptr;
    HWND m_chkNotch = nullptr;
    HWND m_cmbNotchMon = nullptr;
    HWND m_chkPotato = nullptr;
    HWND m_chkHotkeys = nullptr;
    HWND m_chkAutoStart = nullptr;
    HWND m_lblRam = nullptr;
    HWND m_lblWpFile = nullptr;
    HWND m_lblNmFile = nullptr;
    HWND m_lblHint = nullptr;
};
