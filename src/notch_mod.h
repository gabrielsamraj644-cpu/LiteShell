#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <wrl/client.h>
#include <deque>
#include <string>
#include <vector>

class MediaLyricsService;

class NotchMod {
public:
    bool Start(HINSTANCE inst, MediaLyricsService* media, bool enabled,
               const std::wstring& mediaPath, bool potatoMode);
    void SetEnabled(bool enabled);
    void SetMedia(const std::wstring& path);
    void SetPotatoMode(bool potato);
    void Shutdown();

private:
    struct GifFrame {
        std::vector<BYTE> bgra;
        UINT w = 0, h = 0;
        UINT delayMs = 80;
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    void UpdateDpi();
    void EnsureSurface(int pxW, int pxH);
    bool LoadGif(const std::wstring& path);
    bool EnsureVideoEngine();
    void ReleaseVideoEngine();
    void ClearMedia();
    void UpdateVideoWindow();
    void OnClipboardUpdate();
    void CopyClipToSystem(size_t idx);
    void OnClick(float dipX, float dipY);
    void DrawTransportIcon(float cx, float cy, int kind); // 0=prev, 1=play, 2=pause, 3=next
    void Render(bool force = true);

    HINSTANCE m_inst = nullptr;
    MediaLyricsService* m_media = nullptr;
    HWND m_hwnd = nullptr;
    HWND m_videoHwnd = nullptr;
    bool m_enabled = true;
    bool m_potatoMode = false;
    bool m_hovered = false;
    int m_tab = 0; // 0 = Music, 1 = Clipboard, 2 = GIF/Video

    UINT m_dpi = 96;
    float m_scale = 1.0f;

    // Logical DIPs (scaled by m_scale on render)
    float m_curW = 280.0f;
    float m_curH = 36.0f;
    float m_tgtW = 280.0f;
    float m_tgtH = 36.0f;
    bool m_animTimer = false;
    bool m_gifTimer = false;
    bool m_vidReleaseTimer = false;

    std::wstring m_lastRenderedText;
    bool m_lastPlaying = false;
    int m_lastProgBucket = -1;

    std::deque<std::wstring> m_clips;
    bool m_ignoreNextClip = false;

    std::vector<GifFrame> m_gifFrames;
    size_t m_gifIdx = 0;
    size_t m_uploadedGifIdx = static_cast<size_t>(-1);
    Microsoft::WRL::ComPtr<ID2D1Bitmap> m_gifBmp;

    std::wstring m_mediaPath;
    bool m_isVideo = false;
    Microsoft::WRL::ComPtr<ID3D11Device> m_d3d;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> m_dxgi;
    Microsoft::WRL::ComPtr<IMFMediaEngine> m_engine;

    HDC m_memDC = nullptr;
    HBITMAP m_dib = nullptr;
    HBITMAP m_oldBmp = nullptr;
    void* m_bits = nullptr;
    int m_surfW = 0;
    int m_surfH = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> m_d2dFactory;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> m_rt;
    Microsoft::WRL::ComPtr<IDWriteFactory> m_dwFactory;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fontTitle;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fontSmall;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_bgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_fgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_dimBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_accBrush;
};
