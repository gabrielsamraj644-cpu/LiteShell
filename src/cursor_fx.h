#pragma once
#include <windows.h>
#include <d2d1.h>
#include <wrl/client.h>
#include <cstdint>
#include <deque>

class CursorFxMod {
public:
    bool Start(HINSTANCE inst, bool enabled, int blurStrength, int animStyle, bool potatoMode);
    void SetEnabled(bool enabled);
    void SetBlurStrength(int strength);
    void SetAnimStyle(int animStyle);
    void SetPotatoMode(bool potato);
    void TriggerDemo();
    void Shutdown();

private:
    struct TrailSample {
        POINT pt{};
        ULONGLONG tick = 0;
    };
    struct Ripple {
        POINT pt{};
        ULONGLONG startTick = 0;
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK MouseHookProc(int nCode, WPARAM wParam, LPARAM lParam);

    bool CreateRenderResources();
    void UpdateDpi();
    void WakeTimer();
    void DrainHookSamples();
    void PushSample(POINT pt, ULONGLONG tick);
    void OnTick();
    void EnsureCursorBitmap(HCURSOR hCur);
    void EnsureSurface(int w, int h);
    void RenderFrame(ULONGLONG now, POINT cur);

    HWND m_hwnd = nullptr;
    HHOOK m_mouseHook = nullptr;
    bool m_enabled = true;
    int m_blurStrength = 2;
    int m_animStyle = 2;
    bool m_potatoMode = false;
    bool m_timerActive = false;
    bool m_visible = false;
    float m_scale = 1.0f;

    bool m_hasLastPt = false;
    POINT m_lastPt{};
    ULONGLONG m_lastPtTick = 0;

    bool m_demoActive = false;
    bool m_demoRippleFired = false;
    ULONGLONG m_demoStart = 0;

    std::deque<TrailSample> m_trail;
    std::deque<Ripple> m_ripples;

    HDC m_memDC = nullptr;
    HBITMAP m_dib = nullptr;
    HBITMAP m_oldBmp = nullptr;
    void* m_bits = nullptr;
    int m_surfW = 0;
    int m_surfH = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> m_d2dFactory;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> m_rt;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_rippleBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_haloBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_trailBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_fallbackBrush;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> m_roundStroke;

    HCURSOR m_cachedCursor = nullptr;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> m_cursorBmp;
    int m_curW = 32;
    int m_curH = 32;
    int m_hotX = 0;
    int m_hotY = 0;
};
