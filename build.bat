@echo off
setlocal
cd /d "%~dp0"

if not exist assets\liteshell.ico (
    echo [LiteShell] Generating custom icon...
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\make_icon.ps1
    if errorlevel 1 exit /b 1
)

echo [LiteShell] Configuring x64 Release build...
cmake -S . -B build -A x64
if errorlevel 1 exit /b 1

echo [LiteShell] Compiling native C++20 binary...
cmake --build build --config Release
if errorlevel 1 exit /b 1

echo.
echo [LiteShell] Build succeeded: build\Release\LiteShell.exe
endlocal
