#pragma once
#include <windows.h>
#include <string>

class WallpaperMod {
public:
    bool Start(HINSTANCE inst, const std::wstring& videoPath, bool potatoMode);
    bool SetVideo(const std::wstring& videoPath);
    void Clear();
    void ToggleManualPause();
    bool IsManuallyPaused() const { return m_manualPause; }
    void SetPotatoMode(bool potato);
    double GetWorkerRamMB() const;
    void Shutdown();

private:
    static LRESULT CALLBACK CtrlProc(HWND, UINT, WPARAM, LPARAM);

    HINSTANCE m_inst = nullptr;
    HWND m_ctrlHwnd = nullptr;
    HANDLE m_workerProc = nullptr;
    HWND m_workerHwnd = nullptr;
    std::wstring m_videoPath;
    bool m_potatoMode = false;
    bool m_manualPause = false;
};
