# desktop_host: runs the mod's desktop second-screen code (window, presentation, mouse input)
# against real SDL3 and Dawn, without the game. See README.md in this directory.
#
# Linux/X11 only (the self-test runs under Xvfb). Needs the Dusklight checkout in
# extern/dusklight (with its extern/aurora submodule) for the SDK headers and the Dawn package.
#
#   cmake -S tests/desktop_host -B build-host -G Ninja
#   cmake --build build-host
#   python3 tests/desktop_host/selftest.py build-host/desktop_host

cmake_minimum_required(VERSION 3.25)
project(desktop_host LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(DUSK_DIR "${_root}/extern/dusklight" CACHE PATH "Path to the Dusklight source root")
if (NOT EXISTS "${DUSK_DIR}/sdk/include/mods/api.h")
    message(FATAL_ERROR "desktop_host: Dusklight checkout not found at ${DUSK_DIR}")
endif ()

include(FetchContent)

# Dawn: the same prebuilt package Dusklight and the mod SDK use.
include("${DUSK_DIR}/extern/aurora/cmake/AuroraDependencyVersions.cmake")
set(AURORA_DAWN_PROVIDER "package" CACHE STRING "How to provide Dawn")
include("${DUSK_DIR}/extern/aurora/cmake/AuroraDawnProvider.cmake")

# SDL3: a system install if there is one, otherwise built from source (static). Git rather than
# a release tarball, which some proxies block.
find_package(SDL3 CONFIG QUIET)
if (NOT TARGET SDL3::SDL3)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
    set(SDL_WAYLAND OFF CACHE BOOL "" FORCE)  # the self-test runs on X11 (Xvfb)
    FetchContent_Declare(SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG release-3.2.24
            GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL3)
endif ()

# fmt: header-only, for mods::log (the SDK's FEATURES fmt).
if (NOT TARGET fmt::fmt-header-only)
    FetchContent_Declare(fmt
            GIT_REPOSITORY https://github.com/fmtlib/fmt.git
            GIT_TAG 12.1.0
            GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(fmt)
endif ()

# nlohmann/json for the tracker protocol (the mod gets it from its own CMakeLists).
if (NOT TARGET nlohmann_json::nlohmann_json)
    FetchContent_Declare(nlohmann_json
            GIT_REPOSITORY https://github.com/nlohmann/json.git
            GIT_TAG v3.12.0
            GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(nlohmann_json)
endif ()

add_executable(desktop_host
        main.cpp
        host_services.cpp
        # The mod's own sources, unchanged:
        ${_root}/src/screen.cpp
        ${_root}/src/touchveil/touchveil_lib.cpp
        ${_root}/src/touchveil/touchveil_screen.cpp
        ${_root}/src/touchveil/frame_readback.cpp
        ${_root}/src/desktop_window.cpp
        ${_root}/src/desktop_mouse.cpp
        ${_root}/src/present.cpp
        ${_root}/src/tracker/tracker_client.cpp
        ${_root}/src/tracker/tracker_protocol.cpp
        ${_root}/src/tracker/tptracker_source.cpp
        ${_root}/src/tracker/tptracker_data.cpp
        ${_root}/src/tracker/tptracker_guide.cpp
        ${_root}/src/tracker/seed_lookup.cpp
        ${_root}/src/tracker/rando_logic.cpp
        ${_root}/src/tracker/zip_read.cpp
)
target_include_directories(desktop_host PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${_root}/src"
        "${_root}/src/include"
        "${DUSK_DIR}/sdk/include")
# What add_mod(... FEATURES fmt webgpu) defines for a mod.
target_compile_definitions(desktop_host PRIVATE DUSK_MOD_FEATURE_FMT=1 DUSK_MOD_FEATURE_WEBGPU=1
        DSC_TOUCHVEIL=1)
target_link_libraries(desktop_host PRIVATE SDL3::SDL3 dawn::webgpu_dawn fmt::fmt-header-only
        nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
