# The web page builder's WebAssembly module: the firmware's strict page parser and its real LVGL page
# code (the same source list golden_render renders, tools/lv_preview/real_page_sources.cmake), exposed to
# JavaScript by pagebuilder.cpp. Standalone like tools/lv_preview, and meant for Emscripten:
#
#   python ./scripts/build-pagebuilder-wasm.py
#
# (which runs this inside the pinned emscripten/emsdk Docker image, or with a local emcc). Output:
# pagebuilder.js (ES module glue) + pagebuilder.wasm.

cmake_minimum_required(VERSION 3.17)
project(pagebuilder C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)

# The firmware's own lv_conf.h, so the picture is the display's LVGL configuration exactly.
set(LV_BUILD_CONF_DIR ${REPO_ROOT} CACHE PATH "")
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "")
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "")

include(FetchContent)
include(${REPO_ROOT}/cmake/pins.cmake)  # the pinned LVGL commit (shared with tools/lv_preview)
canary_declare_lvgl()
FetchContent_MakeAvailable(lvgl)

set(TESTS_DIR ${REPO_ROOT}/tests)
set(FAKES_DIR ${TESTS_DIR}/fakes)
set(SRC_DIR ${REPO_ROOT}/src)

# The board whose board_config.h (src/board/board_info.h) the page code reads its panel size from.
file(STRINGS ${REPO_ROOT}/src/boards/default_board.txt CANARY_DEFAULT_BOARD LIMIT_COUNT 1)
set(CANARY_HOST_BOARD ${CANARY_DEFAULT_BOARD} CACHE STRING "src/boards/<id> whose board_config.h the page builder uses")
if (NOT EXISTS ${REPO_ROOT}/src/boards/${CANARY_HOST_BOARD}/board_config.h)
  message(FATAL_ERROR "CANARY_HOST_BOARD='${CANARY_HOST_BOARD}' has no src/boards/${CANARY_HOST_BOARD}/board_config.h")
endif()
include(${REPO_ROOT}/tools/lv_preview/real_page_sources.cmake)

# The module is served publicly and must not carry the product name: the diag fake's default OS name does.
set_source_files_properties(${FAKES_DIR}/fake_systemcore_diag_client.cpp
  PROPERTIES COMPILE_DEFINITIONS "FAKE_SYSCORE_OSVER=\"osr-2027.0.0\"")

add_executable(pagebuilder
  pagebuilder.cpp
  ${CANARY_REAL_PAGE_SOURCES}
)
target_include_directories(pagebuilder PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${FAKES_DIR}
  ${SRC_DIR}
  ${REPO_ROOT}/src/boards/${CANARY_HOST_BOARD}
)
target_compile_definitions(pagebuilder PRIVATE DEBUG_LOG_VERBOSE=0)
target_link_libraries(pagebuilder PRIVATE lvgl)

if (EMSCRIPTEN)
  set(PB_EXPORTS
    _pb_limits _pb_validate _pb_parse _pb_check_key _pb_render _pb_width _pb_height _pb_framebuffer _pb_info _malloc _free)
  list(JOIN PB_EXPORTS "," PB_EXPORTS_ARG)
  target_link_options(pagebuilder PRIVATE
    --no-entry
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sEXPORT_NAME=createPageBuilder
    "-sEXPORTED_FUNCTIONS=${PB_EXPORTS_ARG}"
    "-sEXPORTED_RUNTIME_METHODS=UTF8ToString,stringToUTF8,lengthBytesUTF8,HEAPU8,HEAPU16"
    -sALLOW_MEMORY_GROWTH=1
    -sENVIRONMENT=web,node
    -sFILESYSTEM=0
    -sASSERTIONS=0
    -Oz
  )
  target_compile_options(pagebuilder PRIVATE -Oz)
  set_target_properties(pagebuilder PROPERTIES SUFFIX ".js")
endif()
