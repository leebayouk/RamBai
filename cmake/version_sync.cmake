set(RAMBAI_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.hpp.in"
    "${RAMBAI_GENERATED_DIR}/version.hpp"
    @ONLY
)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/res/version_info.rc.in"
    "${RAMBAI_GENERATED_DIR}/version_info.rc"
    @ONLY
)

function(rambai_attach_generated_version target_name)
    target_include_directories(${target_name} PRIVATE "${RAMBAI_GENERATED_DIR}")
endfunction()
