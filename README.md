# LiteShell v2.0.1

![Version](https://img.shields.io/github/v/release/gabrielsamraj644-cpu/LiteShell)
![Build](https://img.shields.io/github/actions/workflow/status/gabrielsamraj644-cpu/LiteShell/release.yml)
![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-lightgrey)

Lightweight, native C++20 desktop mods for Windows 10/11 — engineered for low RAM, **0.00% idle CPU**, and zero runtime bloat. Ships as a single portable `.exe` or per-user installer.

## Quick Start

1. Download the latest release from [GitHub Releases](https://github.com/gabrielsamraj644-cpu/LiteShell/releases): either `LiteShell-vX.X.X-win64.zip` (portable) or `LiteShell-vX.X.X-Setup.exe` (per-user installer, no admin required).
2. _(Optional, recommended)_ Verify the download against `SHA256SUMS.txt`: `Get-FileHash .\LiteShell-vX.X.X-win64.zip -Algorithm SHA256`.
3. Run `LiteShell.exe` (or install via Setup.exe and launch from the Start menu). Left-click the tray icon to open the Mod Hub; right-click it for quick toggles and clean exit.
4. In the Mod Hub, pick your taskbar style, tweak cursor FX / accent colour, and enable **Start LiteShell automatically with Windows** for autostart.

## Features

- **Styled Taskbar (Multi-Monitor)** — Live switch between **Clear**, **Blur**, and **Acrylic** backdrops across primary and secondary taskbars, with Win11 border suppression and Explorer restart recovery (`TaskbarCreated`).
- **Cursor Animation & Motion Blur Afterimage** — Lock-free `WH_MOUSE_LL` ring buffer, double-render real-cursor alpha extraction, tapered motion-blur ribbon, hover halo, click ripples, customizable **accent colour**, and a **Test FX** button. Drops to **0.00% CPU** when idle.
- **Multi-Monitor 4K Live Wallpaper** — Hardware-decoded (`D3D11` / Media Foundation) desktop video host with **per-monitor fullscreen/maximized auto-pause** and hot-plug recovery.
- **Dynamic Notch** — DPI-aware top pill expanding on hover with three tabs:
  - **Music:** GSMTC album art thumbnail, crisp vector transport controls, and automatic LRCLIB synced lyrics.
  - **Clipboard:** Captures recent text clips newest-first with one-click copy back.
  - **GIF / Video:** Full WIC delta-frame composited animated GIFs and lazy-loaded video clips.
- **Global Hotkeys** — System-wide toggles (disable anytime in Mod Hub or tray):
  | Shortcut | Action |
  |---|---|
  | `Ctrl + Alt + T` | Toggle Styled Taskbar |
  | `Ctrl + Alt + C` | Toggle Cursor FX |
  | `Ctrl + Alt + N` | Toggle Dynamic Notch |
  | `Ctrl + Alt + P` | Pause / Resume Wallpaper |
  | `Ctrl + Alt + H` | Open LiteShell Mod Hub |
- **Potato PC Mode & Auto-Start** — Optional 30 FPS cap, battery-saver auto-pause, and **Start with Windows** toggle.

## Architecture & Footprint

Video decoding (`IMFMediaEngine` + `D3D11`) runs inside self-spawned `LiteShell.exe --media-worker` child processes bound to a Job Object (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`), so `mfplat.dll` never loads into the main process.

- **Main process (idle / post-teardown):** ~45–48 MB Working Set, ~69 MB Private, ~9 threads, **0.00% CPU**.
- **True RAM reclamation:** Collapsing the Notch video tab exits its worker after 4 s; clearing the wallpaper exits its worker immediately.
- **Zero orphans:** Tray exit or force-killing the main process reaps all workers within 1 second.

## Build & Package

**Requirements:** Windows 10/11 x64, Visual Studio 2022 (Desktop C++ workload), CMake 3.20+. Optional: Inno Setup 6 for `Setup.exe`.

```bat
build.bat
Package portable zip + checksums (+ Setup.exe if Inno Setup 6 is installed):PowerShellpowershell -NoProfile -ExecutionPolicy Bypass -File scripts\package_release.ps1
Pushing any v* tag triggers .github/workflows/release.yml to build, package, and publish the GitHub Release automatically.
