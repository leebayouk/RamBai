cmake_minimum_required(VERSION 3.20)

project(RamBai VERSION 1.5.1 LANGUAGES CXX)

option(RAMBAI_BUILD_TESTS "Build RamBai unit tests" ON)

set(RAMBAI_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h.in"
    "${RAMBAI_GENERATED_DIR}/version.h"
    @ONLY
)

add_executable(RamBai WIN32
    src/main.cpp
    src/MemoryQuery.cpp
    src/GamingSafetyDetector.cpp
    src/TrayController.cpp
    src/TrayTooltipFormatter.cpp
    src/AutoUpdater.cpp
    src/UpdateVerifier.cpp
    res/RamBai.rc
    res/RamBai.manifest
)

target_include_directories(RamBai PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${RAMBAI_GENERATED_DIR}"
)

target_compile_features(RamBai PRIVATE cxx_std_17)

target_compile_definitions(RamBai PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(RamBai PRIVATE /W4 /permissive- /utf-8)
endif()

target_link_libraries(RamBai PRIVATE
    d2d1
    dwrite
    d3d11
    dcomp
    dxgi
    dwmapi
    winhttp
    bcrypt
    comctl32
    shell32
    advapi32
)

if(RAMBAI_BUILD_TESTS)
    include(CTest)

    add_executable(rambai_tests
        tests/RamBaiTests.cpp
        src/MemoryQuery.cpp
        src/TrayTooltipFormatter.cpp
        src/UpdateVerifier.cpp
    )

    target_include_directories(rambai_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${RAMBAI_GENERATED_DIR}"
    )

    target_compile_features(rambai_tests PRIVATE cxx_std_17)

    target_compile_definitions(rambai_tests PRIVATE
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
    )

    if(MSVC)
        target_compile_options(rambai_tests PRIVATE /W4 /permissive- /utf-8)
    endif()

    target_link_libraries(rambai_tests PRIVATE
        bcrypt
        advapi32
    )

    add_test(NAME RamBaiUnitTests COMMAND rambai_tests)
endif()
