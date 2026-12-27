# Host-side unit tests.
#
# Only for code that can be exercised without the game: no ISO, no renderer, no device. Sources
# under test are compiled straight into the test binary, so this builds on any host compiler
# without the Dusklight SDK or an Android toolchain:
#
#   cmake -S tests -B build-tests
#   cmake --build build-tests
#   ctest --test-dir build-tests --output-on-failure
#
# guide_convert_test.cpp comes from igawa6/dusklight (CC0), where this converter originated.

cmake_minimum_required(VERSION 3.25)
project(multiscreen_tests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()

include(FetchContent)
find_package(GTest QUIET)
if (NOT TARGET GTest::gtest_main)
    # Git rather than a release tarball: works behind proxies that block archive downloads.
    FetchContent_Declare(googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG v1.17.0
            GIT_SHALLOW TRUE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
endif ()

include(GoogleTest)

add_executable(guide_tests
        guide_convert_test.cpp
        ../src/guide/convert.cpp
)
target_include_directories(guide_tests PRIVATE ../src/include)
target_link_libraries(guide_tests PRIVATE GTest::gtest_main)

# Optional check against a page actually saved from the in-app browser. Real pages are not
# committed (third-party content); point this at one locally for the coverage:
#   cmake -S tests -B build-tests -DGUIDE_TEST_PAGE=/path/to/saved.html
if (DEFINED GUIDE_TEST_PAGE AND EXISTS "${GUIDE_TEST_PAGE}")
    target_compile_definitions(guide_tests PRIVATE GUIDE_TEST_PAGE="${GUIDE_TEST_PAGE}")
endif ()

gtest_discover_tests(guide_tests)

# Canvas size, letterbox and touch mapping shared by drawing and input (header-only).
add_executable(canvas_layout_tests canvas_layout_test.cpp)
target_include_directories(canvas_layout_tests PRIVATE ../src)
target_link_libraries(canvas_layout_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(canvas_layout_tests)

# The companion map's geometry: window-shaped render, zoom, pan limits (header-only).
add_executable(map_view_tests map_view_test.cpp)
target_include_directories(map_view_tests PRIVATE ../src)
target_link_libraries(map_view_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(map_view_tests)

# Guide "you are here" chapter from place and story progress (header-only).
add_executable(guide_progress_tests guide_progress_test.cpp)
target_include_directories(guide_progress_tests PRIVATE ../src)
target_link_libraries(guide_progress_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(guide_progress_tests)

# Protocol with the Dusklight Item Tracker mod: HTTP parsing, /check-places, check keys.
if (NOT TARGET nlohmann_json::nlohmann_json)
    FetchContent_Declare(nlohmann_json
            GIT_REPOSITORY https://github.com/nlohmann/json.git
            GIT_TAG v3.12.0
            GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(nlohmann_json)
endif ()
add_executable(tracker_protocol_tests tracker_protocol_test.cpp ../src/tracker/tracker_protocol.cpp)
target_include_directories(tracker_protocol_tests PRIVATE ../src)
target_link_libraries(tracker_protocol_tests PRIVATE GTest::gtest_main nlohmann_json::nlohmann_json)
gtest_discover_tests(tracker_protocol_tests)

# Marker states and spots for randomizer checks.
add_executable(check_markers_tests check_markers_test.cpp ../src/tracker/check_markers.cpp)
target_include_directories(check_markers_tests PRIVATE ../src)
target_link_libraries(check_markers_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(check_markers_tests)

# TPTracker's bundled check data: zip + inflate reader and the catalogue/positions parser.
add_executable(tptracker_data_tests zip_read_test.cpp ../src/tracker/zip_read.cpp
        ../src/tracker/tptracker_data.cpp)
target_include_directories(tptracker_data_tests PRIVATE ../src)
target_link_libraries(tptracker_data_tests PRIVATE GTest::gtest_main nlohmann_json::nlohmann_json)
gtest_discover_tests(tptracker_data_tests)

# TPTracker's collection guide as a walkthrough page.
add_executable(tptracker_guide_tests
        tptracker_guide_test.cpp
        ../src/tracker/tptracker_guide.cpp
        ../src/guide/convert.cpp
)
target_include_directories(tptracker_guide_tests PRIVATE ../src ../src/include)
target_link_libraries(tptracker_guide_tests PRIVATE GTest::gtest_main nlohmann_json::nlohmann_json)
gtest_discover_tests(tptracker_guide_tests)

# Which checks can be reached with what the player has.
add_executable(rando_logic_tests rando_logic_test.cpp ../src/tracker/rando_logic.cpp)
target_include_directories(rando_logic_tests PRIVATE ../src)
target_link_libraries(rando_logic_tests PRIVATE GTest::gtest_main nlohmann_json::nlohmann_json)
gtest_discover_tests(rando_logic_tests)

# Which checks a seed's settings switch off.
add_executable(seed_settings_tests seed_settings_test.cpp ../src/tracker/rando_logic.cpp)
target_include_directories(seed_settings_tests PRIVATE ../src)
target_link_libraries(seed_settings_tests PRIVATE GTest::gtest_main nlohmann_json::nlohmann_json)
gtest_discover_tests(seed_settings_tests)

# Which seed a save slot uses.
add_executable(seed_lookup_tests seed_lookup_test.cpp ../src/tracker/seed_lookup.cpp)
target_include_directories(seed_lookup_tests PRIVATE ../src)
target_link_libraries(seed_lookup_tests PRIVATE GTest::gtest_main nlohmann_json::nlohmann_json)
gtest_discover_tests(seed_lookup_tests)

# Raw fingers -> the companion's pointer and pinch (header-only), used by the Touchveil output.
add_executable(touch_input_tests touch_input_test.cpp)
target_include_directories(touch_input_tests PRIVATE ../src)
target_link_libraries(touch_input_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(touch_input_tests)

# What of the HUD stays on the main window (header-only).
add_executable(main_hud_tests main_hud_test.cpp)
target_include_directories(main_hud_tests PRIVATE ../src)
target_link_libraries(main_hud_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(main_hud_tests)
