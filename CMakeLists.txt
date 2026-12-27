cmake_minimum_required(VERSION 3.20)
project(LiteView VERSION 1.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(LITEVIEW_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.ico")
configure_file(src/app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)

add_executable(LiteView WIN32
    src/main.cpp
    src/app.cpp
    src/actions.cpp
    src/render.cpp
    src/ui_draw.cpp
    src/common.cpp
    src/image_decoder.cpp
    src/video_player.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/app.rc"
)

target_include_directories(LiteView PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(LiteView PRIVATE
    UNICODE
    _UNICODE
)
target_compile_options(LiteView PRIVATE
    /utf-8
    /W4
    /permissive-
    /EHsc
    /Zc:__cplusplus
    /Gw
    /Gy
)
target_link_options(LiteView PRIVATE
    /MANIFEST:EMBED
    "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest"
    /OPT:REF
    /OPT:ICF
)

set_property(TARGET LiteView PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

target_link_libraries(LiteView PRIVATE
    d2d1
    dwrite
    windowscodecs
    mfplat
    mfreadwrite
    mfuuid
    ole32
    oleaut32
    uuid
    propsys
    shlwapi
    shell32
    comctl32
    dwmapi
    avrt
    mmdevapi
    user32
    gdi32
    advapi32
)

set_target_properties(LiteView PROPERTIES
    OUTPUT_NAME "LiteView"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
