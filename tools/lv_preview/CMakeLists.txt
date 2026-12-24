# Headless LVGL preview tool. A separate, standalone CMake project --
# NOT a subdirectory of the top-level CMakeLists.txt -- so it configures
# and builds with the host's own compiler instead of the arm-none-eabi
# cross toolchain the firmware uses.
#
# Usage:
#   python ./scripts/render-preview.py

cmake_minimum_required(VERSION 3.17)
project(lv_preview C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)

# The board whose board_config.h (src/board/board_info.h) every tool here is built for.
file(STRINGS ${REPO_ROOT}/src/boards/default_board.txt CANARY_DEFAULT_BOARD LIMIT_COUNT 1)
set(CANARY_HOST_BOARD ${CANARY_DEFAULT_BOARD} CACHE STRING "src/boards/<id> whose board_config.h the preview tools use")
if (NOT EXISTS ${REPO_ROOT}/src/boards/${CANARY_HOST_BOARD}/board_config.h)
  message(FATAL_ERROR "CANARY_HOST_BOARD='${CANARY_HOST_BOARD}' has no src/boards/${CANARY_HOST_BOARD}/board_config.h")
endif()
set(CANARY_BOARD_CONFIG_DIR ${REPO_ROOT}/src/boards/${CANARY_HOST_BOARD})
# A display profile (tests/fakes/boards/<name>_board/, e.g. compact) instead of a board, for ad-hoc previews
# (scripts/render-preview.py --profile). Never used for the goldens.
set(CANARY_HOST_PROFILE "" CACHE STRING "tests/fakes/boards/<name>_board whose board_config.h replaces the board's")
if (CANARY_HOST_PROFILE)
  set(CANARY_BOARD_CONFIG_DIR ${REPO_ROOT}/tests/fakes/boards/${CANARY_HOST_PROFILE}_board)
  if (NOT EXISTS ${CANARY_BOARD_CONFIG_DIR}/board_config.h)
    message(FATAL_ERROR "CANARY_HOST_PROFILE='${CANARY_HOST_PROFILE}' has no tests/fakes/boards/${CANARY_HOST_PROFILE}_board/board_config.h")
  endif()
endif()

# Reuse the firmware's own lv_conf.h (color depth, feature set, etc.) so
# this renders with the exact same LVGL configuration as the real
# display, and pre-seed LVGL's demo/example build options off before its
# CMakeLists.txt (which defaults both ON) runs, to keep this build quick.
set(LV_BUILD_CONF_DIR ${REPO_ROOT} CACHE PATH "")
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "")
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "")

# No fused multiply-add (GCC/Clang on AArch64 fuse by default, x86-64 does not): the golden images render
# the same on an ARM64 CI runner as on x86-64. Set before LVGL is fetched so it applies to LVGL too.
if (NOT MSVC)
  add_compile_options(-ffp-contract=off)
endif()

include(FetchContent)
include(${REPO_ROOT}/cmake/pins.cmake)  # the pinned LVGL commit
canary_declare_lvgl()
FetchContent_MakeAvailable(lvgl)
# Directory-scoped, after LVGL is fetched: only the tools below see it.
include_directories(${CANARY_BOARD_CONFIG_DIR})

add_executable(lv_preview
  main.cpp
  ${REPO_ROOT}/src/widgets/lv_key_value.cpp
  ${REPO_ROOT}/src/widgets/lv_card_row.cpp
  ${REPO_ROOT}/src/widgets/lv_boolean_box.cpp
  ${REPO_ROOT}/src/widgets/lv_can_status.cpp
  ${REPO_ROOT}/src/widgets/lv_canivore_status.cpp
  ${REPO_ROOT}/src/widgets/lv_channel_status.cpp
  ${REPO_ROOT}/src/widgets/lv_readout.cpp
  ${REPO_ROOT}/src/widgets/lv_bar_gauge.cpp
  ${REPO_ROOT}/src/widgets/lv_radial_gauge.cpp
  ${REPO_ROOT}/src/widgets/lv_match_time.cpp
  ${REPO_ROOT}/src/widgets/lv_color_view.cpp
  ${REPO_ROOT}/src/widgets/lv_field.cpp
  ${REPO_ROOT}/src/widgets/lv_page_indicator.cpp
  ${REPO_ROOT}/src/widgets/lv_safe_area_calibration.cpp
  ${REPO_ROOT}/src/system_menu/lv_system_menu.cpp
  ${REPO_ROOT}/src/widgets/lv_modal_overlay.cpp
  ${REPO_ROOT}/src/widgets/lv_theme_canary.cpp
  ${REPO_ROOT}/src/widgets/lv_click_guard.cpp
  ${REPO_ROOT}/src/img/field26_img.c
)
target_include_directories(lv_preview PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${REPO_ROOT}/src
  ${REPO_ROOT}/src/widgets
)
target_link_libraries(lv_preview PRIVATE lvgl)

# golden_render: renders the REAL built-in pages (real page_manager.cpp /
# page_registry.cpp and every NT4-bound widget, against the host fakes in
# tests/fakes/ -- the same source set as the host tests' canary_pages
# library, tests/cmake/libs.cmake) for the golden-image regression gate,
# scripts/golden-images.py. See golden_render.cpp.
set(TESTS_DIR ${REPO_ROOT}/tests)
set(FAKES_DIR ${TESTS_DIR}/fakes)
set(SRC_DIR ${REPO_ROOT}/src)
include(${CMAKE_CURRENT_LIST_DIR}/real_page_sources.cmake)
add_executable(golden_render
  golden_render.cpp
  ${CANARY_REAL_PAGE_SOURCES}
  # The System menu scenes (golden_render.cpp "Sys:*"): the menu, the diagnostics X and the hold ring.
  ${SRC_DIR}/system_menu/lv_system_menu.cpp
  ${SRC_DIR}/widgets/lv_exit_button.cpp
  ${SRC_DIR}/widgets/lv_hold_ring.cpp
)
target_include_directories(golden_render PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${FAKES_DIR}
  ${SRC_DIR}
)
target_compile_definitions(golden_render PRIVATE DEBUG_LOG_VERBOSE=0)
target_link_libraries(golden_render PRIVATE lvgl)
if (MSVC)
  target_compile_options(golden_render PRIVATE /wd4996)
endif()

# promo_render: plays a scenario script through the REAL page code and writes video frames, for the promo
# video pipeline (tools/promo/, see tools/promo/README.md). Same source set as test_scripted_drive (real NT4
# decoders and topic table, real page_manager and widgets, the simulated robot server) with scriptable
# stand-ins for the hardware-backed rows (promo_providers.cpp) and a transport fake that accepts selectable
# writes (promo_nt4_table.cpp).
set(PROMO_DIR ${REPO_ROOT}/tools/promo)
set(NT4_SRC_DIR ${SRC_DIR}/nt4)
add_library(promo_nt4_core STATIC
  ${NT4_SRC_DIR}/nt4_msgpack.c
  ${SRC_DIR}/ws_session/ws_frame.c
  ${NT4_SRC_DIR}/nt4_handshake.c
  ${NT4_SRC_DIR}/nt4_topics.c
  ${NT4_SRC_DIR}/nt4_subscriptions.c
  ${NT4_SRC_DIR}/nt4_announce.c
  ${NT4_SRC_DIR}/nt4_binary_frame.c
  ${NT4_SRC_DIR}/nt4_router.c
  ${NT4_SRC_DIR}/nt4_clock_sync.c
  ${SRC_DIR}/identity/device_identity.c
  ${SRC_DIR}/debug_log.c
)
target_include_directories(promo_nt4_core PUBLIC ${NT4_SRC_DIR} ${SRC_DIR})
target_compile_definitions(promo_nt4_core PUBLIC DEBUG_LOG_VERBOSE=0 NT4_TOPIC_AGE_TRACKING=1)
if (MSVC)
  target_compile_definitions(promo_nt4_core PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

add_executable(promo_render
  ${PROMO_DIR}/promo_render.cpp
  ${PROMO_DIR}/promo_nt4_table.cpp
  ${PROMO_DIR}/promo_providers.cpp
  ${SRC_DIR}/pages/page_manager.cpp
  ${SRC_DIR}/pages/page_request.cpp
  ${SRC_DIR}/pages/widget_factory.cpp
  ${SRC_DIR}/pages/mounted_page.cpp
  ${SRC_DIR}/pages/page_presentation.cpp
  ${SRC_DIR}/pages/widget_size_guard.cpp
  ${SRC_DIR}/auto_selectable/auto_selectable_discovery.cpp
  ${SRC_DIR}/auto_selectable/auto_selectable_widget.cpp
  ${SRC_DIR}/swerve/swerve_source.cpp
  ${SRC_DIR}/widgets/page_modal.cpp
  ${SRC_DIR}/pages/swipe_tiers.cpp
  ${SRC_DIR}/pages/active_page_decision.cpp
  ${SRC_DIR}/pages/held_page.cpp
  ${SRC_DIR}/pages/swipe_navigation.cpp
  ${SRC_DIR}/pages/page_registry.cpp
  ${SRC_DIR}/pages/page_def_json.c
  ${SRC_DIR}/nt4_widgets/nt4_boolean_box.cpp
  ${SRC_DIR}/nt4_widgets/nt4_chassis_velocities.cpp
  ${SRC_DIR}/nt4_widgets/nt4_color_view.cpp
  ${SRC_DIR}/nt4_widgets/nt4_command_button.cpp
  ${SRC_DIR}/nt4_widgets/nt4_toggle_switch.cpp
  ${SRC_DIR}/nt4_widgets/nt4_number_slider.cpp
  ${SRC_DIR}/nt4_widgets/nt4_selectable.cpp
  ${SRC_DIR}/nt4_widgets/nt4_selectable_view.cpp
  ${SRC_DIR}/nt4_widgets/nt4_button_group_view.cpp
  ${SRC_DIR}/nt4_widgets/nt4_control_word_bool_box.cpp
  ${SRC_DIR}/nt4_widgets/nt4_double_key_value.cpp
  ${SRC_DIR}/nt4_widgets/nt4_field.cpp
  ${SRC_DIR}/nt4_widgets/nt4_match_time.cpp
  ${SRC_DIR}/nt4_widgets/nt4_number_bar.cpp
  ${SRC_DIR}/nt4_widgets/nt4_numeric_key_value.cpp
  ${SRC_DIR}/nt4_widgets/nt4_pose2d.cpp
  ${SRC_DIR}/nt4_widgets/nt4_radial_gauge.cpp
  ${SRC_DIR}/nt4_widgets/nt4_string_key_value.cpp
  ${SRC_DIR}/nt4_widgets/nt4_swerve_chassis.cpp
  ${SRC_DIR}/nt4_widgets/nt4_voltage_view.cpp
  ${SRC_DIR}/nt4_widgets/nt4_bandwidth_view.cpp
  ${SRC_DIR}/nt4_widgets/nt4_camera_stream.cpp
  ${FAKES_DIR}/fake_camera_stream.cpp
  ${SRC_DIR}/widgets/lv_key_value.cpp
  ${SRC_DIR}/widgets/lv_card_row.cpp
  ${SRC_DIR}/widgets/lv_polled_key_value.cpp
  ${SRC_DIR}/widgets/lv_boolean_box.cpp
  ${SRC_DIR}/widgets/lv_can_status.cpp
  ${SRC_DIR}/widgets/lv_canivore_status.cpp
  ${SRC_DIR}/widgets/lv_channel_status.cpp
  ${SRC_DIR}/widgets/lv_readout.cpp
  ${SRC_DIR}/widgets/lv_bar_gauge.cpp
  ${SRC_DIR}/widgets/lv_radial_gauge.cpp
  ${SRC_DIR}/widgets/lv_match_time.cpp
  ${SRC_DIR}/widgets/lv_color_view.cpp
  ${SRC_DIR}/widgets/lv_field.cpp
  ${SRC_DIR}/widgets/lv_command_button.cpp
  ${SRC_DIR}/widgets/lv_toggle_switch.cpp
  ${SRC_DIR}/widgets/lv_click_guard.cpp
  ${SRC_DIR}/widgets/lv_selectable.cpp
  ${SRC_DIR}/widgets/lv_modal_overlay.cpp
  ${SRC_DIR}/widgets/lv_button_group.cpp
  ${SRC_DIR}/widgets/lv_theme_canary.cpp
  ${SRC_DIR}/widgets/lv_alerts_list.cpp
  ${SRC_DIR}/widgets/lv_alert_count.cpp
  ${SRC_DIR}/widgets/lv_connection_splash.cpp
  ${SRC_DIR}/widgets/lv_page_indicator.cpp
  ${SRC_DIR}/widgets/lv_safe_area_calibration.cpp
  # The System menu scenes (promo_render.cpp: menuopen, menuhold).
  ${SRC_DIR}/system_menu/lv_system_menu.cpp
  ${SRC_DIR}/widgets/lv_hold_ring.cpp
  ${SRC_DIR}/img/field26_img.c
  ${SRC_DIR}/wpilib/control_word.c
  ${SRC_DIR}/alerts/alerts_table.c
  ${SRC_DIR}/alerts/alerts_protocol.c
  ${SRC_DIR}/alerts/alerts_providers.cpp
)
target_include_directories(promo_render PRIVATE
  ${TESTS_DIR}/fakes/drive_clock   # the hand-driven pico/time.h, found BEFORE the creeping one
  ${FAKES_DIR}
  ${TESTS_DIR}
  ${SRC_DIR}
  ${SRC_DIR}/nt4_widgets
)
# The promo renders at 60 fps: let the Field and swerve widgets redraw for every frame (firmware caps at ~30 Hz).
target_compile_definitions(promo_render PRIVATE NT4_FIELD_MIN_REDRAW_MS=8 NT4_SWERVE_MIN_REDRAW_MS=8 CANARY_PROMO_SMOOTH_LINES=1)
# (CANARY_PROMO_SMOOTH_LINES: antialiased lines/arrows instead of the on-device square stamps; see lv_stamped_draw.h)
target_link_libraries(promo_render PRIVATE promo_nt4_core lvgl)
if (MSVC)
  target_compile_options(promo_render PRIVATE /wd4996 /wd4244)
endif()
