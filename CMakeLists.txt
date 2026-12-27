cmake_minimum_required(VERSION 3.25)
project(dusklight_multiscreen CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(DUSK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern/dusklight" CACHE PATH "Path to the Dusklight source root")
    option(DUSK_MOD_USE_FULL_TREE "Use full build instead of the minimal mod SDK" OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    if (DUSK_MOD_USE_FULL_TREE)
        add_subdirectory("${DUSK_DIR}" dusk EXCLUDE_FROM_ALL)
    else ()
        add_subdirectory("${DUSK_DIR}/sdk" dusk-sdk EXCLUDE_FROM_ALL)
    endif ()
endif ()

# Desktop only (Windows, macOS, Linux): the second screen is a WindowService window on another
# monitor. Android and iOS have no such window; the original Dual Screen Companion covers Android.
if (IOS OR ANDROID)
    message(STATUS "dusklight_multiscreen: desktop only, skipping")
    return()
endif ()

set(_platform_sources src/screen.cpp src/desktop_window.cpp src/desktop_mouse.cpp)

# Linux: the second screen can also be a Touchveil touch app (src/touchveil, src/screen.hpp).
# libtouchveil is loaded at run time, so the mod builds and runs without it. To ship it inside
# the .dusk, point DSC_TOUCHVEIL_LIBRARY at a built libtouchveil.so (from touchveil-ai:
# `cargo build -p touchveil-sdk --profile sdk`, target/sdk/libtouchveil.so; not --release, whose
# internal errors end the game).
set(_touchveil_supported OFF)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_touchveil_supported ON)
endif ()
option(DSC_TOUCHVEIL "Touchveil touch app output (Linux)" ${_touchveil_supported})
set(DSC_TOUCHVEIL_LIBRARY "" CACHE FILEPATH "libtouchveil.so to package with the mod (optional)")
set(_runtime_libraries)
if (DSC_TOUCHVEIL)
    list(APPEND _platform_sources
        src/touchveil/touchveil_lib.cpp
        src/touchveil/touchveil_screen.cpp
        src/touchveil/frame_readback.cpp)
    if (DSC_TOUCHVEIL_LIBRARY)
        if (NOT EXISTS "${DSC_TOUCHVEIL_LIBRARY}")
            message(FATAL_ERROR "DSC_TOUCHVEIL_LIBRARY does not exist: ${DSC_TOUCHVEIL_LIBRARY}")
        endif ()
        list(APPEND _runtime_libraries RUNTIME_LIBRARIES "${DSC_TOUCHVEIL_LIBRARY}")
    endif ()
endif ()

# The mod catalogue requires the native metadata (abi, service imports/exports) in mod.json.
# symgen reads it from the built library and merges it into a generated copy of mod.json that
# the package uses; the source mod.json stays hand-written.
include("${DUSK_DIR}/cmake/SymbolManifest.cmake")
ensure_symgen(TRUE)
set(_mod_json_generated "${CMAKE_CURRENT_BINARY_DIR}/mod.json")
configure_file(mod.json "${_mod_json_generated}" COPYONLY)  # add_mod wants it to exist now

add_mod(com.otzlotz.dusklight_multiscreen
    FEATURES fmt game webgpu
    SOURCES
        src/mod.cpp
        src/present.cpp
        src/game_access.cpp
        src/hooks.cpp
        src/config.cpp
        src/slots.cpp
        src/tracker/tracker_protocol.cpp
        src/tracker/tracker_client.cpp
        src/tracker/tptracker_source.cpp
        src/tracker/tptracker_data.cpp
        src/tracker/tptracker_guide.cpp
        src/tracker/seed_lookup.cpp
        src/tracker/rando_logic.cpp
        src/tracker/check_inventory.cpp
        src/tracker/check_markers.cpp
        src/tracker/zip_read.cpp
        src/multiscreen/multiscreen_display.cpp
        src/multiscreen/multiscreen.cpp
        src/multiscreen/multiscreen_areamap.cpp
        src/multiscreen/multiscreen_checks.cpp
        src/multiscreen/multiscreen_collect.cpp
        src/multiscreen/multiscreen_dmap.cpp
        src/multiscreen/multiscreen_functional.cpp
        src/multiscreen/multiscreen_gfx.cpp
        src/multiscreen/multiscreen_guide.cpp
        src/guide/convert.cpp
        src/guide/fetch.cpp
        src/guide/image.cpp
        src/guide/store.cpp
        src/multiscreen/multiscreen_hud.cpp
        src/multiscreen/multiscreen_icons.cpp
        src/multiscreen/multiscreen_pages.cpp
        src/multiscreen/multiscreen_strings.cpp
        src/multiscreen/multiscreen_touch.cpp
        ${_platform_sources}
    MOD_JSON "${_mod_json_generated}"
    RES_DIR  res
    ${_runtime_libraries}
)
add_custom_command(
    OUTPUT "${_mod_json_generated}"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/mod.json" "${_mod_json_generated}"
    COMMAND "${SYMGEN_EXE}" modmeta --update-json "${_mod_json_generated}"
            "$<TARGET_FILE:com.otzlotz.dusklight_multiscreen>"
    DEPENDS com.otzlotz.dusklight_multiscreen "${CMAKE_CURRENT_SOURCE_DIR}/mod.json" symgen
    COMMENT "dusklight_multiscreen: merging native metadata into mod.json"
    VERBATIM)
target_include_directories(com.otzlotz.dusklight_multiscreen PRIVATE src/include)
if (DSC_TOUCHVEIL)
    target_compile_definitions(com.otzlotz.dusklight_multiscreen PRIVATE DSC_TOUCHVEIL=1)
    target_link_libraries(com.otzlotz.dusklight_multiscreen PRIVATE ${CMAKE_DL_LIBS})
endif ()

# The guide store's index is JSON (header-only nlohmann_json, same version Dusklight uses).
if (NOT TARGET nlohmann_json::nlohmann_json)
    include(FetchContent)
    FetchContent_Declare(nlohmann_json
            URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
            URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
            DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
    FetchContent_MakeAvailable(nlohmann_json)
endif ()
target_link_libraries(com.otzlotz.dusklight_multiscreen PRIVATE nlohmann_json::nlohmann_json)
