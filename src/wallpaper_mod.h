#pragma once
#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <wrl/client.h>
#include <string>

class WallpaperMod {
public:
    bool Start(HINSTANCE inst, const std::wstring& videoPath, bool potatoMode);
    bool SetVideo(const std::wstring& videoPath);
    void Clear();
    void ToggleManualPause();
    bool IsManuallyPaused() const { return m_manualPause; }
    void SetPotatoMode(bool potato);
    void Shutdown();

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    bool EnsureHostWindow();
    bool InitEngine();
    void ReleaseEngine();
    void UpdateVideoBounds();
    void CheckAutoPause();
    bool ShouldPauseForFullscreen() const;

    HINSTANCE m_inst = nullptr;
    HWND m_hwnd = nullptr;
    std::wstring m_videoPath;
    bool m_potatoMode = false;
    bool m_manualPause = false;
    bool m_autoPaused = false;
    bool m_mfAcquired = false;

    Microsoft::WRL::ComPtr<ID3D11Device> m_d3dDevice;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> m_dxgiMgr;
    Microsoft::WRL::ComPtr<IMFMediaEngine> m_engine;
};
