cmake_minimum_required(VERSION 3.20)
project(LiteShell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(LiteShell WIN32
    src/main.cpp
    src/taskbar_mod.cpp
    src/cursor_fx.cpp
    src/wallpaper_mod.cpp
    src/media_lyrics.cpp
    src/notch_mod.cpp
    src/hub_window.cpp
)

target_compile_definitions(LiteShell PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    target_compile_options(LiteShell PRIVATE /W3 /permissive- /EHsc /O2 /bigobj /utf-8)
endif()

target_link_libraries(LiteShell PRIVATE
    user32
    gdi32
    dwmapi
    d2d1
    dwrite
    d3d11
    dxgi
    mfplat
    mfuuid
    mf
    windowscodecs
    winhttp
    windowsapp
    shlwapi
    shell32
    ole32
    oleaut32
    comdlg32
    uxtheme
    psapi
)
