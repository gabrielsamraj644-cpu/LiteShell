#pragma once
#include <windows.h>

class TaskbarMod {
public:
    void Start(bool enabled);
    void SetEnabled(bool enabled);
    void ApplyNow();
    void Shutdown();

private:
    static void CALLBACK WinEventProc(
        HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

    bool m_enabled = false;
    HWINEVENTHOOK m_fgHook = nullptr;
    HWINEVENTHOOK m_showHook = nullptr;
};
