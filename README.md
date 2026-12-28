# LiteShell

Lightweight, native C++20 desktop mods for Windows 10/11 — engineered for low RAM, **0.00% idle CPU**, and zero bloat. Ships as a single ~230 KB portable `.exe` with no runtime dependencies.

## Features

- **Clear Transparent Taskbar** — Cleanly strips the taskbar backdrop across primary and secondary displays, with automatic recovery after Explorer restarts (`TaskbarCreated`) and auto-hide reveals.
- **Cursor Animation & Motion Blur Afterimage** — Lock-free `WH_MOUSE_LL` ring-buffer capture with double-render alpha extraction, tapered motion-blur ribbon, optional hover halo, click ripples, and a built-in **Test FX** preview. Sleeps completely to **0.00% CPU** when the mouse stops.
- **Multi-Monitor 4K Live Wallpaper** — Hardware-decoded (`D3D11` / Media Foundation) desktop video host supporting multiple displays with **per-monitor fullscreen/maximized auto-pause** (drops to **0.00% CPU** when covered) and hot-plug recovery.
- **Dynamic Notch** — DPI-aware top pill that expands on hover with three tabs:
  - **Music & Synced Lyrics:** GSMTC playback controls (crisp vector icons) + automatic LRCLIB synced lyrics.
  - **Clipboard History:** Captures recent text clips newest-first with one-click copy back.
  - **GIF / Video:** Full WIC delta-frame composited animated GIFs and lazy-loaded video clips.
- **Potato PC Mode & Auto-Start** — Optional 30 FPS animation cap, battery-saver auto-pause, and optional **Start with Windows** toggle in the Mod Hub.

## Architecture & Verified Footprint

To keep the main shell process tiny, video decoding (`IMFMediaEngine` + `D3D11`) runs inside self-spawned `LiteShell.exe --media-worker` child processes bound to a Windows Job Object (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`).

- **Main process (idle / post-teardown):** ~45–47 MB Working Set, ~69 MB Private, 9 threads, **0.00% CPU** (`mfplat.dll` never loads into the main process).
- **100% RAM reclamation:** Closing the Notch video tab triggers a 4-second idle teardown that exits the worker process cleanly; clearing the wallpaper exits its worker immediately.
- **Zero orphans:** Exiting from the tray or force-killing the main process reaps all media workers within 1 second.

## Building from Source

**Requirements:** Windows 10/11 x64, Visual Studio 2022 (Desktop C++ workload), CMake 3.20+.

```bat
build.bat
build.bat generates assets\liteshell.ico via scripts\make_icon.ps1 if missing, configures CMake for x64 Release, and outputs build\Release\LiteShell.exe.

Packaging a Release
PowerShell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package_release.ps1
Outputs dist\LiteShell-v1.3.1-win64.zip and dist\SHA256SUMS.txt.

Usage
Run build\Release\LiteShell.exe. Left-click the tray icon to open the LiteShell Mod Hub, or right-click it for quick toggles and clean exit. Settings persist automatically across restarts.
