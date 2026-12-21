# Host-side unit tests. A standalone CMake project, NOT a subdirectory of the top-level
# CMakeLists.txt: it builds with the host's own compiler (MSVC / gcc / clang), not the
# arm-none-eabi cross toolchain, and never takes part in a firmware configure or build.
#
# Layout: tests/<dir>/tests.cmake declares that directory's tests (one canary_add_test() line each,
# see cmake/canary_test.cmake); cmake/libs.cmake holds the libraries tests share; netglue/ and
# fuzz/ are their own subdirectories. The lwIP glue (src/nt4/networktables_ws.c and the other
# network clients) is not linked into the tests below: tests/netglue/ drives it through a fake lwIP
# raw API, and the pure logic beside it is tested directly.
#
# Usage:
#   cmake -S tests -B tests/build
#   cmake --build tests/build
#   ctest --test-dir tests/build --output-on-failure

cmake_minimum_required(VERSION 3.17)
project(canary_tests C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
include(${CMAKE_CURRENT_LIST_DIR}/../cmake/pins.cmake)  # LVGL, Unity and JPEGDEC pins
canary_declare_unity()
FetchContent_MakeAvailable(unity)
# Unity disables double-precision assertion support by default (many of
# its embedded targets have no FPU); this project's NT4 double topic
# values need it.
target_compile_definitions(unity PUBLIC UNITY_INCLUDE_DOUBLE)
if (MSVC)
  # Unity's own CMakeLists compiles unity.c at /Wall on MSVC, which trips
  # C5045 (a note that /Qspectre mitigation would be inserted) on its
  # memcpy/memset-style helpers. Informational only; silence it rather than
  # patch the fetched source.
  target_compile_options(unity PRIVATE /wd5045)
endif()

# The paths the test files use (tests/fuzz/ reads TOP_SRC_DIR, NT4_SRC_DIR and ALERTS_SRC_DIR too).
set(TESTS_DIR ${CMAKE_CURRENT_LIST_DIR})
set(TOP_SRC_DIR ${CMAKE_CURRENT_LIST_DIR}/../src)
set(SRC ${TOP_SRC_DIR})
set(NT4_SRC_DIR ${SRC}/nt4)
set(ALERTS_SRC_DIR ${SRC}/alerts)
set(FAKES ${CMAKE_CURRENT_LIST_DIR}/fakes)
set(BOARDS_DIR ${CMAKE_CURRENT_LIST_DIR}/../src/boards)

# The board whose board_config.h (src/board/board_info.h) the tests are built for: the shipped one.
file(STRINGS ${BOARDS_DIR}/default_board.txt CANARY_DEFAULT_BOARD LIMIT_COUNT 1)
set(CANARY_HOST_BOARD ${CANARY_DEFAULT_BOARD} CACHE STRING "src/boards/<id> whose board_config.h the host tests use")
if (NOT EXISTS ${BOARDS_DIR}/${CANARY_HOST_BOARD}/board_config.h)
  message(FATAL_ERROR "CANARY_HOST_BOARD='${CANARY_HOST_BOARD}' has no src/boards/${CANARY_HOST_BOARD}/board_config.h")
endif()
set(FAKES_NETGLUE_DIR ${FAKES}/netglue)

# Reuses the firmware's own lv_conf.h (LV_BUILD_CONF_DIR), same as tools/lv_preview's
# CMakeLists.txt, so this builds against the exact same LVGL configuration
# (color depth, feature set, and critically LV_MEM_SIZE/LV_USE_ASSERT_MALLOC)
# the real firmware ships with.
set(LV_BUILD_CONF_DIR ${CMAKE_CURRENT_LIST_DIR}/.. CACHE PATH "")
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "")
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "")
# No fused multiply-add, for LVGL (its float math: arcs, transforms) and every target below: GCC/Clang on AArch64
# fuse by default and x86-64 does not, so without this a host test could round differently on the ARM64 CI runners
# than on a developer's PC. Set before the fetch so it reaches LVGL, as tools/lv_preview does.
if (NOT MSVC)
  add_compile_options(-ffp-contract=off)
endif()
canary_declare_lvgl()
FetchContent_MakeAvailable(lvgl)
# The pinned JPEGDEC, shared with the firmware: sets jpegdec_SOURCE_DIR (camera tests, tests/fuzz/).
canary_fetch_jpegdec()

# --- CANARY_SANITIZE: AddressSanitizer + UndefinedBehaviorSanitizer on every target below -------
# Declared after Unity and LVGL are fetched so third-party code is not instrumented (its findings
# are not ours to fix); the link option still reaches every executable. A no-op when OFF.
option(CANARY_SANITIZE "Build the host tests with AddressSanitizer + UndefinedBehaviorSanitizer (GCC/Clang)" OFF)
if (CANARY_SANITIZE)
  if (MSVC OR NOT (CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$"
                   AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$"))
    message(FATAL_ERROR "CANARY_SANITIZE needs GCC or Clang (found C: ${CMAKE_C_COMPILER_ID}, "
                        "C++: ${CMAKE_CXX_COMPILER_ID}). Configure with -DCMAKE_C_COMPILER=clang "
                        "-DCMAKE_CXX_COMPILER=clang++, or build it in CI (host-tests-sanitize).")
  endif()
  set(CANARY_SANITIZE_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer
      -fno-sanitize-recover=undefined)
  add_compile_options(${CANARY_SANITIZE_FLAGS})
  add_link_options(${CANARY_SANITIZE_FLAGS})
endif()
# --- end CANARY_SANITIZE ------------------------------------------------------------------------

# Applies to every target declared below (not Unity or LVGL, fetched above): a widget kind or
# other enumerator with no case in a switch fails the build, so a new WidgetType cannot be
# missed in page_manager.cpp / page_loader.cpp. CANARY_WERROR (CI) makes every warning fatal.
option(CANARY_WERROR "Treat every warning in the host tests and the sources they build as an error" OFF)
if (MSVC)
  add_compile_options(/we4062)
  if (CANARY_WERROR)
    add_compile_options(/WX)
  endif()
else()
  add_compile_options(-Werror=switch)
  if (CANARY_WERROR)
    add_compile_options(-Werror)
  endif()
endif()

# Directory-scoped: the tests below and the subdirectories added after this line see it; the
# fetched Unity and LVGL above do not need it.
include_directories(${BOARDS_DIR}/${CANARY_HOST_BOARD})

enable_testing()
include(${CMAKE_CURRENT_LIST_DIR}/cmake/canary_test.cmake)

# The shared theme styles, built once; linked into every target declared after this point (so every
# test target also links lvgl).
add_library(theme_canary STATIC ${SRC}/widgets/lv_theme_canary.cpp)
target_include_directories(theme_canary PRIVATE ${SRC}/widgets ${FAKES} ${CMAKE_CURRENT_LIST_DIR}/..)
target_link_libraries(theme_canary PUBLIC lvgl PRIVATE canary_test_warnings)
if (MSVC)
  target_compile_options(theme_canary PRIVATE /wd4244)
endif()
link_libraries(theme_canary)

include(${CMAKE_CURRENT_LIST_DIR}/cmake/libs.cmake)

canary_add_test(test_cstr_copy SOURCES test_cstr_copy.cpp)
foreach(dir nt4 ws_session alerts camera drivers board boards/amoled164 widgets wpilib pages display_power robot_contact bootsel log_store accent
            orientation debug_log nt4_widgets diagnostics network systemcore_control system_menu
            systemcore_diag systemcore_status pkg_version version radio drive input behavior)
  include(${CMAKE_CURRENT_LIST_DIR}/${dir}/tests.cmake)
endforeach()

# Host tests of the lwIP/TinyUSB glue on a fake lwIP raw API (tests/netglue/). A
# subdirectory, so those targets and their working directory stay under tests/build/netglue.
add_subdirectory(netglue)

# --- CANARY_FUZZ: libFuzzer harnesses for the network parsers (tests/fuzz/, Clang only) ----------
option(CANARY_FUZZ "Build the libFuzzer harnesses in tests/fuzz (Clang only; scripts/run-fuzz.py)" OFF)
if (CANARY_FUZZ)
  add_subdirectory(fuzz)
endif()
# --- end CANARY_FUZZ ----------------------------------------------------------------------------

# Per-target CTest LABELS, derived from the // BEHAVIOR: tags in the test sources (see
# docs/internals/behavior.md): `ctest -L CAM-DISC-008` runs every test proving that behavior.
# Generated by scripts/check-behavior-links.py --write-labels (committed; its audit fails if it
# drifts). The tests under tests/netglue/ are labeled from tests/netglue/CMakeLists.txt instead.
# OPTIONAL so a bare configure works before the generator has ever run. Keep it last.
include(${CMAKE_CURRENT_LIST_DIR}/behavior_labels.cmake OPTIONAL)
