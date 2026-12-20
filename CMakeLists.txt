# Maintainer: leebayouk
cmake_minimum_required(VERSION 3.24)
project(RamBai VERSION 1.5.15 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(RAMBAI_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.hpp.in"
    "${RAMBAI_GENERATED_DIR}/version.hpp"
    @ONLY
)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/res/version_info.rc.in")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/res/version_info.rc.in"
        "${RAMBAI_GENERATED_DIR}/version_info.rc"
        @ONLY
    )
endif()

add_executable(RamBai WIN32
    src/main.cpp
    src/memory_engine.cpp
    src/config.cpp
    src/startup_task.cpp
    src/updater.cpp
    src/tray_icon.cpp
    src/main_window.cpp
    res/RamBai.rc
)

target_include_directories(RamBai PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${RAMBAI_GENERATED_DIR}"
)

target_compile_definitions(RamBai PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(RamBai PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        /utf-8
        $<$<CONFIG:Release>:/O2 /GL /Gy /Gw /GS>
    )
    target_link_options(RamBai PRIVATE
        /MANIFEST:NO
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
endif()

target_link_libraries(RamBai PRIVATE
    user32
    gdi32
    d2d1
    dwrite
    ole32
    oleaut32
    shell32
    advapi32
    dwmapi
    psapi
    winhttp
    bcrypt
    taskschd
)
