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
    src/media_worker.cpp
    src/liteshell.rc
)

target_compile_definitions(LiteShell PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    target_compile_options(LiteShell PRIVATE /W3 /permissive- /EHsc /O2 /bigobj /utf-8)
    target_link_options(LiteShell PRIVATE
        /DELAYLOAD:d3d11.dll
        /DELAYLOAD:mfplat.dll
        /DELAYLOAD:winhttp.dll
    )
endif()

target_link_libraries(LiteShell PRIVATE
    user32
    gdi32
    advapi32
    dwmapi
    d2d1
    dwrite
    d3d11
    mfplat
    mfuuid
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
    delayimp
)
