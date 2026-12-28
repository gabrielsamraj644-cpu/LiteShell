#pragma once
#include <windows.h>

class TaskbarMod {
public:
    bool Start(bool enabled, int style);
    void SetEnabled(bool enabled);
    void SetStyle(int style); // 0 = Clear, 1 = Blur, 2 = Acrylic
    void ApplyNow();
    void Shutdown();

private:
    static LRESULT CALLBACK TimerWndProc(HWND, UINT, WPARAM, LPARAM);
    static BOOL CALLBACK EnumTaskbarProc(HWND, LPARAM);
    void ApplyToWindow(HWND hwnd, bool active) const;

    HWND m_timerHwnd = nullptr;
    bool m_enabled = true;
    int m_style = 0;
};
