#pragma once
#include <windows.h>
#include <d2d1.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdint>

class CursorFxMod {
public:
    bool Start(HINSTANCE inst, bool enabled, int blurStrength, int animStyle,
               bool potatoMode, COLORREF accentColor);
    void SetEnabled(bool enabled);
    void SetBlurStrength(int strength); // 1 = Low, 2 = Clean, 3 = Strong
    void SetAnimStyle(int style);       // 0 = Off, 1 = Click Ripples, 2 = Halo + Ripples
    void SetPotatoMode(bool potato);
    void SetAccentColor(COLORREF color);
    void TriggerDemo();
    void Shutdown();

private:
    struct Sample {
        int x = 0;
        int y = 0;
        ULONGLONG t = 0;
    };

    static constexpr size_t RING_SIZE  = 128;
    static constexpr size_t RING_MASK  = RING_SIZE - 1;
    static constexpr size_t CLICK_SIZE = 16;
    static constexpr size_t CLICK_MASK = CLICK_SIZE - 1;

    static LRESULT CALLBACK MouseHookProc(int code, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void UpdateHook();
    void EnsureOverlaySurface();
    void UpdateAccentBrush();
    void RefreshCursorBitmap();
    void PushSample(int x, int y, ULONGLONG t);
    void PushClick(int x, int y, ULONGLONG t);
    void WakeAnimation();
    void ClearOverlay();
    void RenderFrame();

    HINSTANCE m_inst = nullptr;
    HWND m_hwnd = nullptr;
    HHOOK m_hook = nullptr;

    bool m_enabled = true;
    int m_blurStrength = 2;
    int m_animStyle = 2;
    bool m_potatoMode = false;
    COLORREF m_accentColor = RGB(82, 190, 255);
    bool m_animRunning = false;
    bool m_dirtyCleared = true;
    std::atomic<bool> m_wakePosted{ false };

    int m_screenW = 1920;
    int m_screenH = 1080;
    UINT m_dpi = 96;
    float m_scale = 1.0f;

    std::array<Sample, RING_SIZE> m_ring{};
    std::atomic<uint32_t> m_ringWrite{ 0 };
    std::array<Sample, CLICK_SIZE> m_clicks{};
    std::atomic<uint32_t> m_clickWrite{ 0 };

    bool m_demoActive = false;
    ULONGLONG m_demoStart = 0;
    ULONGLONG m_demoLastSample = 0;
    bool m_demoRippleFired = false;

    HCURSOR m_cachedCursor = nullptr;
    float m_hotX = 0.0f;
    float m_hotY = 0.0f;
    UINT m_curBmpW = 0;
    UINT m_curBmpH = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> m_cursorBmp;

    HDC m_memDC = nullptr;
    HBITMAP m_dib = nullptr;
    HBITMAP m_oldBmp = nullptr;
    void* m_bits = nullptr;
    int m_surfW = 0;
    int m_surfH = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> m_d2dFactory;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> m_rt;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_accentBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_coreBrush;
};
