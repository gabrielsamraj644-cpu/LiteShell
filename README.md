# LiteShell

Ultra-lightweight native Windows C++20 desktop customizer built for low-end ("potato") PCs — zero Electron, zero WebView2, zero Python runtime.

## Features
- **Clear Taskbar:** Transparent primary & secondary taskbars via native composition attributes (re-applies automatically on focus/shell changes).
- **Cursor Animation + Clean Motion Blur:** Ghosted cursor afterimage ribbon with velocity sub-sampling, click ripple animations, and optional subtle cursor halo. Sleeps at 0% CPU when mouse is idle.
- **4K Live Wallpaper:** Hardware-decoded (`IMFMediaEngine` + `D3D11/DXGI`) desktop video behind icons (Windows 10 & Windows 11 24H2 compatible). Auto-pauses when any app is maximized/fullscreen or when Battery Saver is active in Potato Mode.
- **Dynamic Top Notch:** Compact pill that expands smoothly on hover with:
  - **Music & Synced Lyrics:** Works with Spotify, YouTube, Apple Music, browsers, etc. via Windows GSMTC + local cached `.lrc` lyrics from `lrclib.net`.
  - **Clipboard Manager:** Zero-polling clipboard history (last 20 items, one-click copy).
  - **GIF / Video Player:** Loop any GIF or video clip inside the notch (pauses automatically when collapsed).
- **Mod Hub UI + Tray Menu:** Left-click tray icon for the dark-mode Mod Hub dashboard, or right-click for quick toggles.

## Build (Windows 10/11 + Visual Studio 2022 Build Tools + CMake)
```bat
build.bat
Run build\Release\LiteShell.exe.
