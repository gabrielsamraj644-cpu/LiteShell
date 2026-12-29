#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

class MediaLyricsService;
struct MediaSnapshot;

class NotchMod {
public:
    bool Start(HINSTANCE inst, MediaLyricsService* media, bool enabled,
               const std::wstring& mediaPath, const std::wstring& monitorDevice,
               bool potatoMode, COLORREF accentColor);
    void SetEnabled(bool enabled);
    void SetMedia(const std::wstring& path);
    void SetMonitor(const std::wstring& monitorDevice);
    void SetPotatoMode(bool potato);
    void SetAccentColor(COLORREF color);
    double GetWorkerRamMB() const;
    void Shutdown();

private:
    struct GifFrame {
        std::vector<BYTE> bgra;
        UINT w = 0, h = 0;
        UINT delayMs = 80;
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    void UpdateDpi();
    void RepositionForMonitor();
    void EnsureSurface(int pxW, int pxH);
    bool LoadGif(const std::wstring& path);
    void UpdateAlbumArt(const MediaSnapshot& snap);
    void ComputeVideoRect(int& vx, int& vy, int& vw, int& vh, int& vr) const;
    bool EnsureVideoWorker();
    void ReleaseVideoWorker();
    void ClearMedia();
    void UpdateVideoWindow();
    void CollapseNotch();
    void OnClipboardUpdate();
    void CopyClipToSystem(size_t idx);
    void OnClick(float dipX, float dipY);
    void DrawTransportIcon(float cx, float cy, int kind);
    void Render(bool force = true);

    HINSTANCE m_inst = nullptr;
    MediaLyricsService* m_media = nullptr;
    HWND m_hwnd = nullptr;
    bool m_enabled = true;
    std::wstring m_monitorDevice;
    RECT m_monitorRect{};
    UINT m_pollIntervalMs = 2000;
    bool m_potatoMode = false;
    COLORREF m_accentColor = RGB(82, 190, 255);
    bool m_hovered = false;
    bool m_trackingLeave = false;
    bool m_hoverWatchTimer = false;
    int m_tab = 0;

    UINT m_dpi = 96;
    float m_scale = 1.0f;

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
    uint64_t m_lastArtSig = 0;

    uint64_t m_uploadedArtVersion = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> m_artBmp;
    Microsoft::WRL::ComPtr<ID2D1BitmapBrush> m_artBrush;

    std::deque<std::wstring> m_clips;
    bool m_ignoreNextClip = false;

    std::vector<GifFrame> m_gifFrames;
    size_t m_gifIdx = 0;
    size_t m_uploadedGifIdx = static_cast<size_t>(-1);
    Microsoft::WRL::ComPtr<ID2D1Bitmap> m_gifBmp;

    std::wstring m_mediaPath;
    bool m_isVideo = false;
    bool m_videoReady = false;
    HANDLE m_workerProc = nullptr;
    HWND m_workerHwnd = nullptr;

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
