@echo off
setlocal
echo [LiteShell] Configuring x64 Release build...
cmake -S . -B build -A x64
if errorlevel 1 exit /b 1

echo [LiteShell] Compiling native C++20 binary...
cmake --build build --config Release --parallel
if errorlevel 1 exit /b 1

echo.
echo [LiteShell] Build succeeded: build\Release\LiteShell.exe
endlocal
