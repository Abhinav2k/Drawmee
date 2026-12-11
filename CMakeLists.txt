cmake_minimum_required(VERSION 3.24)
project(Drawmee VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(Drawmee WIN32
    src/main.cpp
    src/app.manifest
    src/app.rc
    src/app/DrawmeeApp.cpp
    src/platform/Win32Window.cpp
    src/canvas/CanvasEngine.cpp
    src/glass/LiquidGlassRenderer.cpp
    src/glass/IconRenderer.cpp
    src/input/TouchpadManager.cpp
    src/ui/FloatingUI.cpp
)

target_include_directories(Drawmee PRIVATE src)

target_compile_definitions(Drawmee PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(Drawmee PRIVATE /W3 /utf-8 /EHsc /O2)
endif()

target_link_libraries(Drawmee PRIVATE
    d2d1
    d3d11
    dxgi
    dxguid
    dwrite
    dwmapi
    windowscodecs
    hid
    ole32
    shell32
    shlwapi
    comctl32
    uxtheme
    winmm
    uuid
)

add_custom_command(TARGET Drawmee POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:Drawmee>/assets"
)
