# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.0)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
cmake_minimum_required(VERSION 3.17)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# --- The board this build is for: src/boards/<id>/board.cmake (docs/developing.md, "Boards") --------
# Included before the SDK is imported because it names the SDK's board. One board per build
# directory; scripts/build.py --board <id> picks the directory too.
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/src/boards/default_board.txt CANARY_DEFAULT_BOARD LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/src/boards/default_board.txt)
file(GLOB canary_board_files RELATIVE ${CMAKE_CURRENT_LIST_DIR}/src/boards ${CMAKE_CURRENT_LIST_DIR}/src/boards/*/board.cmake)
set(CANARY_BOARD_IDS "")
foreach(board_file IN LISTS canary_board_files)
    get_filename_component(board_id ${board_file} DIRECTORY)
    # A directory starting with _ is a skeleton (src/boards/_template), not a board.
    if (NOT board_id MATCHES "^_")
        list(APPEND CANARY_BOARD_IDS ${board_id})
    endif()
endforeach()
list(SORT CANARY_BOARD_IDS)
set(CANARY_BOARD ${CANARY_DEFAULT_BOARD} CACHE STRING "Board to build for: a directory under src/boards/ with a board.cmake")
set_property(CACHE CANARY_BOARD PROPERTY STRINGS ${CANARY_BOARD_IDS})
# _template is let through so that its own board.cmake says what to do.
if (NOT CANARY_BOARD IN_LIST CANARY_BOARD_IDS AND NOT CANARY_BOARD STREQUAL "_template")
    list(JOIN CANARY_BOARD_IDS ", " canary_board_list)
    message(FATAL_ERROR "CANARY_BOARD='${CANARY_BOARD}' is not a board. Valid boards: ${canary_board_list}")
endif()
include(${CMAKE_CURRENT_LIST_DIR}/src/boards/${CANARY_BOARD}/board.cmake)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_LIST_DIR}/src/boards/${CANARY_BOARD}/board.cmake)
foreach(required PICO_BOARD FLASH_BYTES SOURCES STATUS MIN_HEADROOM TEXT_EXCLUDES)
    if (NOT DEFINED CANARY_BOARD_${required})
        message(FATAL_ERROR "src/boards/${CANARY_BOARD}/board.cmake does not set CANARY_BOARD_${required}")
    endif()
endforeach()
if (NOT CANARY_BOARD_STATUS MATCHES "^(supported|experimental)$")
    message(FATAL_ERROR "src/boards/${CANARY_BOARD}/board.cmake: CANARY_BOARD_STATUS must be supported or experimental, not '${CANARY_BOARD_STATUS}'")
endif()
# canary.elf/.uf2 for the default board; canary-<id> for every other one, so a wrong-board image
# is never mistaken for the default.
if (CANARY_BOARD STREQUAL CANARY_DEFAULT_BOARD)
    set(CANARY_OUTPUT_NAME canary)
else()
    set(CANARY_OUTPUT_NAME canary-${CANARY_BOARD})
endif()
set(PICO_BOARD ${CANARY_BOARD_PICO_BOARD} CACHE STRING "Board type" FORCE)
# --- end board selection ------------------------------------------------------------------------

# The build type's own flags carry an -O of their own (-O3 for Release, -Og for Debug). GCC honors
# the last -O on the command line, so the level set below, which comes later, is what applies.
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
option(CANARY_ALLOW_DEBUG
       "Allow CMAKE_BUILD_TYPE=Debug (scripts/build.py --build-type Debug sets it; never for a board with no debugger attached)" OFF)
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT CANARY_ALLOW_DEBUG)
    message(FATAL_ERROR "CMAKE_BUILD_TYPE=Debug turns the SDK's and TinyUSB's assert()s into traps that hard-fault a board with no debugger; use a preset (cmake --preset dev) or pass -DCANARY_ALLOW_DEBUG=ON")
endif()

include(pico_sdk_import.cmake)
project(canary C CXX ASM)

# Optimization level for everything, LVGL and the SDK included. -O2 rather than -O3 because the
# SRAM-resident objects (ld/default_text_excludes.incl.in) are copied into scarce RAM and -O2 makes
# them ~35 KB smaller; the pixel and JPEG-decode hot files stay at -O3.
# Applied before any target exists so every one inherits it.
set(CANARY_OPT_LEVEL -O2 CACHE STRING "Optimization level for every target except the hot files below")
add_compile_options(${CANARY_OPT_LEVEL})

# A release image must not carry the build machine's paths: __FILE__ (assert and log-style
# macros in this project, LVGL and the SDK) would put the user name, folder layout and source
# file names into the firmware. Declared here, not with the other options, because the
# options below must reach LVGL and the SDK too, and they are only applied to targets created
# after this line. GCC applies the LAST matching map, so the most specific is listed last.
option(CANARY_RELEASE
       "Build the firmware that is distributed to users: all debug-log text removed from the image (src/debug_log.h), no binary-info strings, no build paths, and none of the diagnostic options. Use scripts/build.py --release, which also stages the UF2s and checks the image. OFF = the development build." OFF)
if (CANARY_RELEASE)
    add_compile_options(
        -ffile-prefix-map=${USERHOME}=home
        -ffile-prefix-map=${PICO_SDK_PATH}=sdk
        -ffile-prefix-map=${CMAKE_SOURCE_DIR}=.
        -ffile-prefix-map=${CMAKE_BINARY_DIR}=build
    )
endif()

# Third-party pins (LVGL, JPEGDEC) live in cmake/pins.cmake; tool versions in versions.env.
include(${CMAKE_CURRENT_LIST_DIR}/cmake/pins.cmake)

# The three set() lines at the top of this file are owned by the Pico VS Code extension, which
# rewrites them when the SDK or toolchain is switched, so they stay literal. versions.env is the
# source of truth: refuse to configure when they disagree with it.
canary_read_versions_env()
string(REPLACE "." "_" _canary_toolchain_dir "${CANARY_ARM_TOOLCHAIN_VERSION}")
string(TOLOWER "${toolchainVersion}" _canary_toolchain_have)
string(TOLOWER "${_canary_toolchain_dir}" _canary_toolchain_want)
if (NOT sdkVersion STREQUAL CANARY_PICO_SDK_VERSION
    OR NOT picotoolVersion STREQUAL CANARY_PICOTOOL_VERSION
    OR NOT _canary_toolchain_have STREQUAL _canary_toolchain_want)
    message(FATAL_ERROR "The set(sdkVersion/toolchainVersion/picotoolVersion) lines at the top of "
        "CMakeLists.txt (${sdkVersion}, ${toolchainVersion}, ${picotoolVersion}) disagree with "
        "versions.env (${CANARY_PICO_SDK_VERSION}, ${CANARY_ARM_TOOLCHAIN_VERSION}, "
        "${CANARY_PICOTOOL_VERSION}). Change both together.")
endif()

canary_declare_lvgl()
FetchContent_MakeAvailable(lvgl)
# LVGL's pixel inner loops stay at -O3 (see the comment on CANARY_OPT_LEVEL).
foreach(lvgl_hot_file lv_draw_sw_blend.c lv_draw_sw_blend_to_rgb565.c lv_draw_sw_fill.c
                      lv_draw_sw_mask.c lv_draw_sw_utils.c)
    file(GLOB_RECURSE lvgl_hot_path ${lvgl_SOURCE_DIR}/src/draw/sw/${lvgl_hot_file})
    set_source_files_properties(${lvgl_hot_path} TARGET_DIRECTORY lvgl PROPERTIES COMPILE_OPTIONS -O3)
endforeach()

# bitbank2's JPEGDEC: the camera page's baseline-JPEG decoder -- see src/camera/camera_jpeg.c.
# The pin (shared with tests/CMakeLists.txt) lives in cmake/pins.cmake.
canary_fetch_jpegdec()
set(JPEGDEC_SRC ${jpegdec_SOURCE_DIR}/src)

# On-device JPEG decode benchmark: point this at a directory of .jpg files
# (tools/camera_bench/fixtures/ holds a set) and src/camera/camera_bench.cpp
# decodes each one on core1 at boot and logs the timings over UDP. Off by
# default; fixtures are baked in by scripts/jpeg-fixtures-to-c.py.
set(CANARY_CAMERA_BENCH_FIXTURES "" CACHE PATH "Directory of JPEG fixtures for the on-device decode bench (empty = bench off)")
set(CANARY_SYS_CLK_KHZ 150000 CACHE STRING "clk_sys in kHz (150000 = RP2350 stock)")
# Soak builds only (scripts/dev/page-soak.py): how many custom pages the board holds; empty keeps the default in src/pages/page_loader.h.
set(CANARY_PAGE_LOADER_MAX_PAGES "" CACHE STRING "Override PAGE_LOADER_MAX_PAGES (empty = the default)")
option(CANARY_WERROR
       "Treat every warning in this project's own sources as an error (CI turns it on; third-party code is never affected)" OFF)
option(CANARY_NT4_TOPIC_AGE_TRACKING
       "Track per-topic receipt/source timestamps for NT4 lag diagnostics (uses about 3.3 KB of RAM)" OFF)
option(CANARY_STACK_WATERMARK
       "Measure peak main and camera-core stack use (diagnostic build only)" OFF)
option(CANARY_DISPLAY_POWER_MANAGEMENT
       "Dim / turn off the OLED screen per the policy in src/display_power/ (OFF = the screen is never dimmed or turned off)" ON)
option(CANARY_PAGE_TRANSITIONS
       "Slide the new page in when a swipe changes the page (OFF = pages change instantly)" ON)
option(CANARY_PC_SAMPLE
       "Enable the PC-sampling profiler (diagnostic build only)" OFF)
if (CANARY_RELEASE)
    # A release image is what users flash, so the options
    # that exist to look inside the firmware are refused rather than silently combined.
    if (NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "CANARY_RELEASE needs CMAKE_BUILD_TYPE=Release (got '${CMAKE_BUILD_TYPE}')")
    endif()
    foreach(diagnostic CANARY_PC_SAMPLE CANARY_STACK_WATERMARK CANARY_NT4_TOPIC_AGE_TRACKING)
        if (${diagnostic})
            message(FATAL_ERROR "CANARY_RELEASE cannot be combined with ${diagnostic} (a diagnostic option)")
        endif()
    endforeach()
    if (CANARY_CAMERA_BENCH_FIXTURES)
        message(FATAL_ERROR "CANARY_RELEASE cannot be combined with CANARY_CAMERA_BENCH_FIXTURES (it bakes test JPEGs into the image)")
    endif()
    # No program name / version / pin tables in the image for `picotool info` to print.
    add_compile_definitions(PICO_NO_BINARY_INFO=1)
endif()
set(CANARY_PC_SAMPLE_COUNT 512 CACHE STRING
    "Number of PC samples per profiler round (4 bytes each)")
if (CANARY_PC_SAMPLE AND NOT CANARY_PC_SAMPLE_COUNT MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "CANARY_PC_SAMPLE_COUNT must be a positive integer")
endif()
if (CANARY_CAMERA_BENCH_FIXTURES)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
endif()

set(PICO_PLATFORM rp2350-arm-s)
pico_sdk_init()

set(LWIP ${PICO_SDK_PATH}/lib/lwip)
set(TINYUSB_NETWORKING ${PICO_SDK_PATH}/lib/tinyusb/lib/networking)

# Single-source version: the repo-root VERSION file, plus the short git revision at configure
# time (no "-dirty" suffix, so release builds stay reproducible). See src/firmware_version.h.
file(READ ${CMAKE_CURRENT_LIST_DIR}/VERSION CANARY_FIRMWARE_VERSION)
string(STRIP "${CANARY_FIRMWARE_VERSION}" CANARY_FIRMWARE_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/VERSION)
# Release epoch: the repo-root RELEASE_EPOCH integer, bumped by scripts/release.py. Read by
# firmware_release_epoch() so a flashed image can say which release generation it belongs to.
file(READ ${CMAKE_CURRENT_LIST_DIR}/RELEASE_EPOCH CANARY_RELEASE_EPOCH)
string(STRIP "${CANARY_RELEASE_EPOCH}" CANARY_RELEASE_EPOCH)
if (NOT CANARY_RELEASE_EPOCH MATCHES "^[0-9]+$")
    message(FATAL_ERROR "RELEASE_EPOCH must hold a single non-negative integer")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/RELEASE_EPOCH)
execute_process(COMMAND git rev-parse --short=7 HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    OUTPUT_VARIABLE CANARY_GIT_SHA OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET RESULT_VARIABLE CANARY_GIT_SHA_RESULT)
if (NOT CANARY_GIT_SHA_RESULT EQUAL 0 OR CANARY_GIT_SHA STREQUAL "")
    set(CANARY_GIT_SHA "unknown")
endif()

# The linker's list of objects that run from SRAM: ld/default_text_excludes.incl.in with this
# board's own objects (src/boards/<id>/text_excludes.incl) filled in.
file(READ ${CMAKE_CURRENT_LIST_DIR}/${CANARY_BOARD_TEXT_EXCLUDES} CANARY_BOARD_TEXT_EXCLUDES_CONTENT)
string(REGEX REPLACE "
+$" "" CANARY_BOARD_TEXT_EXCLUDES_CONTENT "${CANARY_BOARD_TEXT_EXCLUDES_CONTENT}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_LIST_DIR}/${CANARY_BOARD_TEXT_EXCLUDES})
configure_file(${CMAKE_CURRENT_LIST_DIR}/ld/default_text_excludes.incl.in
               ${CMAKE_BINARY_DIR}/ld/default_text_excludes.incl @ONLY NEWLINE_STYLE UNIX)

string(TOUPPER "${PICO_PLATFORM}" CANARY_UF2_FAMILY)
string(REPLACE "-" "_" CANARY_UF2_FAMILY "${CANARY_UF2_FAMILY}")
# What this build is, for scripts (build.py, report-memory.py, release.py) to read instead of
# hardcoding a board.
file(WRITE ${CMAKE_BINARY_DIR}/canary-board.json
"{
  \"id\": \"${CANARY_BOARD}\",
  \"status\": \"${CANARY_BOARD_STATUS}\",
  \"output_name\": \"${CANARY_OUTPUT_NAME}\",
  \"flash_bytes\": ${CANARY_BOARD_FLASH_BYTES},
  \"uf2_family\": \"${CANARY_UF2_FAMILY}\",
  \"min_headroom\": ${CANARY_BOARD_MIN_HEADROOM}
}
")

# Sources shared by every board target: NT4 protocol/client, the page
# system, the widget catalog, and USB-Ethernet/lwIP networking glue. Only
# the hardware layer (src/boards/<id>/ and the src/drivers/ it lists)
# differs per board; portable driver helpers live in src/drivers/common.
# See src/board/board.h.
set(CANARY_COMMON_SOURCES
    src/main.cpp
    src/boot_sequence.cpp
    src/app_loop_ui.cpp
    src/debug_log.c
    src/debug_log_udp.cpp
    src/boot_trace.c
    src/firmware_version.c
    src/diagnostics/diagnostics_device.cpp
    src/network/network_candidates.cpp
    src/network/usb_netif.cpp
    src/identity/device_identity.c
    src/network/http_get.cpp
    src/network/http_response_head.cpp
    src/network/http_poller.cpp
    src/network/http_request.cpp
    src/network/tcp_queue.c
    src/board/sys_clock.cpp
    src/diagnostics/connection_status.cpp
    src/diagnostics/memory_watermarks.cpp
    src/diagnostics/loop_profile.cpp
    src/diagnostics/pc_sample.cpp
    src/widgets/lv_key_value.cpp
    src/widgets/lv_card_row.cpp
    src/widgets/lv_polled_key_value.cpp
    src/widgets/lv_boolean_box.cpp
    src/widgets/lv_can_status.cpp
    src/widgets/lv_canivore_status.cpp
    src/widgets/lv_channel_status.cpp
    src/widgets/lv_readout.cpp
    src/widgets/lv_bar_gauge.cpp
    src/widgets/lv_radial_gauge.cpp
    src/widgets/lv_match_time.cpp
    src/widgets/lv_color_view.cpp
    src/widgets/lv_field.cpp
    src/widgets/lv_command_button.cpp
    src/widgets/lv_toggle_switch.cpp
    src/widgets/lv_click_guard.cpp
    src/widgets/lv_selectable.cpp
    src/widgets/lv_modal_overlay.cpp
    src/widgets/lv_button_group.cpp
    src/widgets/lv_theme_canary.cpp
    src/widgets/lv_alerts_list.cpp
    src/widgets/lv_alert_count.cpp
    src/widgets/lv_connection_splash.cpp
    src/widgets/lv_page_indicator.cpp
    src/widgets/lv_safe_area_calibration.cpp
    src/img/field26_img.c
    src/nt4_widgets/nt4_boolean_box.cpp
    src/nt4_widgets/nt4_pose2d.cpp
    src/nt4_widgets/nt4_chassis_velocities.cpp
    src/nt4_widgets/nt4_swerve_chassis.cpp
    src/nt4_widgets/nt4_double_key_value.cpp
    src/nt4_widgets/nt4_numeric_key_value.cpp
    src/nt4_widgets/nt4_string_key_value.cpp
    src/nt4_widgets/nt4_control_word_bool_box.cpp
    src/nt4_widgets/nt4_voltage_view.cpp
    src/nt4_widgets/nt4_bandwidth_view.cpp
    src/nt4_widgets/nt4_number_bar.cpp
    src/nt4_widgets/nt4_radial_gauge.cpp
    src/nt4_widgets/nt4_match_time.cpp
    src/nt4_widgets/nt4_color_view.cpp
    src/nt4_widgets/nt4_field.cpp
    src/nt4_widgets/nt4_command_button.cpp
    src/nt4_widgets/nt4_toggle_switch.cpp
    src/nt4_widgets/nt4_number_slider.cpp
    src/nt4_widgets/nt4_selectable.cpp
    src/nt4_widgets/nt4_selectable_view.cpp
    src/nt4_widgets/nt4_button_group_view.cpp
    src/nt4_widgets/nt4_camera_stream.cpp
    src/wpilib/control_word.c
    src/pages/page_registry.cpp
    src/pages/page_manager.cpp
    src/pages/page_request.cpp
    src/pages/widget_factory.cpp
    src/pages/mounted_page.cpp
    src/pages/page_presentation.cpp
    src/pages/widget_size_guard.cpp
    src/auto_selectable/auto_selectable_discovery.cpp
    src/auto_selectable/auto_selectable_widget.cpp
    src/swerve/swerve_source.cpp
    src/widgets/page_modal.cpp
    src/pages/swipe_tiers.cpp
    src/pages/active_page_decision.cpp
    src/pages/held_page.cpp
    src/pages/swipe_navigation.cpp
    src/pages/nt4_status_topics.cpp
    src/pages/page_def_json.c
    src/pages/page_loader.cpp
    src/camera/camera_discovery_parser.c
    src/camera/camera_pages.cpp
    src/usb_descriptors.c
    src/bootsel/bootsel_trigger.cpp
    src/system_menu/system_menu.cpp
    src/log_store/log_store.cpp
    src/log_store/log_sink.cpp
    src/log_store/log_fetch.cpp
    src/log_store/log_turn.cpp
    src/log_store/log_triggers.cpp
    src/log_store/log_export.cpp
    src/system_menu/lv_system_menu.cpp
    src/widgets/lv_hold_ring.cpp
    src/widgets/lv_exit_button.cpp
    src/pages/diagnostics_exit.cpp
    src/input/gesture_router.cpp
    src/input/hold_decision.cpp
    src/input/robot_contact_touch.cpp
    src/widgets/lv_robot_enabled_border.cpp
    src/display_power/display_power_feed.cpp
    src/robot_contact/robot_contact.cpp
    src/accent/accent_color_apply.cpp
    src/accent/accent_color_feed.cpp
    src/pages/excluded_pages_feed.cpp
    src/orientation/render_orientation_feed.cpp
    src/nt4/networktables_ws.c
    src/nt4/nt4_publishers.c
    src/canary_nt4/nt4_canary_publishers.c
    src/canary_nt4/nt4_solo.c
    src/canary_nt4/nt4_peers.c
    src/nt4/nt4_msgpack.c
    src/ws_session/ws_frame.c
    src/ws_session/ws_session.c
    src/ws_session/ws_session_owed.c
    src/nt4/nt4_handshake.c
    src/nt4/nt4_topics.c
    src/nt4/nt4_subscriptions.c
    src/nt4/nt4_announce.c
    src/nt4/nt4_binary_frame.c
    src/nt4/nt4_router.c
    src/nt4/nt4_clock_sync.c
    src/systemcore_diag/systemcore_diag_protocol.c
    src/systemcore_diag/systemcore_diag_protocol_announce.c
    src/systemcore_diag/systemcore_diag_protocol_values.c
    src/systemcore_diag/systemcore_diag_readout.c
    src/systemcore_diag/systemcore_diag_client.cpp
    src/systemcore_diag/systemcore_diag_alerts.cpp
    src/systemcore_diag/systemcore_diag_phonehome.cpp
    src/systemcore_diag/systemcore_diag_hub_open.cpp
    src/systemcore_diag/systemcore_diag_pkg_alert.cpp
    src/systemcore_diag/systemcore_diag_logging.cpp
    src/systemcore_diag/systemcore_diag_providers.cpp
    src/systemcore_status/hwmon_parse.c
    src/systemcore_status/hwmon_client.cpp
    src/systemcore_status/wifi_ap_parse.c
    src/systemcore_status/wifi_ap_client.cpp
    src/radio/radio_status_parser.c
    src/radio/radio_client.cpp
    src/pkg_version/pkg_version.c
    src/pkg_version/pkg_version_client.cpp
    src/alerts/alerts_hub.c
    src/systemcore_control/systemcore_control_client.cpp
    src/alerts/alerts_protocol.c
    src/alerts/alerts_table.c
    src/alerts/alerts_providers.cpp
    src/camera/camera_stream.cpp
    src/camera/mjpeg_stream.c
    ${TINYUSB_NETWORKING}/dhserver.c
    ${TINYUSB_NETWORKING}/dnserver.c
    ${TINYUSB_NETWORKING}/rndis_reports.c
)

set(CANARY_LWIP_SOURCES
    ${LWIP}/src/core/altcp.c
    ${LWIP}/src/core/altcp_alloc.c
    ${LWIP}/src/core/altcp_tcp.c
    ${LWIP}/src/core/def.c
    ${LWIP}/src/core/dns.c
    ${LWIP}/src/core/inet_chksum.c
    ${LWIP}/src/core/init.c
    ${LWIP}/src/core/ip.c
    ${LWIP}/src/core/mem.c
    ${LWIP}/src/core/memp.c
    ${LWIP}/src/core/netif.c
    ${LWIP}/src/core/pbuf.c
    ${LWIP}/src/core/raw.c
    ${LWIP}/src/core/stats.c
    ${LWIP}/src/core/sys.c
    ${LWIP}/src/core/tcp.c
    ${LWIP}/src/core/tcp_in.c
    ${LWIP}/src/core/tcp_out.c
    ${LWIP}/src/core/timeouts.c
    ${LWIP}/src/core/udp.c
    ${LWIP}/src/core/ipv4/autoip.c
    ${LWIP}/src/core/ipv4/dhcp.c
    ${LWIP}/src/core/ipv4/etharp.c
    ${LWIP}/src/core/ipv4/icmp.c
    ${LWIP}/src/core/ipv4/igmp.c
    ${LWIP}/src/core/ipv4/ip4.c
    ${LWIP}/src/core/ipv4/ip4_addr.c
    ${LWIP}/src/core/ipv4/ip4_frag.c
    ${LWIP}/src/netif/ethernet.c
)

# Applies every piece of configuration common to all board targets
# (include dirs, lwIP sources, link libraries, warning suppressions, extra
# UF2/ELF/etc. outputs) -- kept in one place so adding a board target
# doesn't mean duplicating this block. `target` must already exist (via
# add_executable) and list its own board-specific sources before this is
# called.
function(canary_configure_target target)
    pico_set_program_name(${target} "${CANARY_OUTPUT_NAME}")
    pico_set_program_version(${target} "${CANARY_FIRMWARE_VERSION}")
    target_compile_definitions(${target} PRIVATE
        CANARY_FIRMWARE_VERSION="${CANARY_FIRMWARE_VERSION}"
        CANARY_GIT_SHA="${CANARY_GIT_SHA}"
        CANARY_RELEASE_EPOCH=${CANARY_RELEASE_EPOCH}u)
    # GNU build-id (a SHA-1 of the linked content, so a rebuilt identical image has the same id
    # and release builds stay reproducible). The note lives in flash; it lets a debug ELF be
    # matched to any image in the field. The compiler driver passes --build-id=none, so this
    # must come after it.
    target_link_options(${target} PRIVATE "LINKER:--build-id=sha1")

    pico_enable_stdio_uart(${target} 1)
    pico_enable_stdio_usb(${target} 0)

    target_include_directories(${target} PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/src
        ${LWIP}/src/include
        ${LWIP}/src/include/ipv4
        ${LWIP}/src/include/lwip/apps
        ${TINYUSB_NETWORKING}
    )

    target_sources(${target} PRIVATE ${CANARY_LWIP_SOURCES})

    # clk_sys in kHz; 150000 is the RP2350's stock clock. See
    # apply_sys_clock() in src/board/sys_clock.cpp.
    target_compile_definitions(${target} PRIVATE CANARY_SYS_CLK_KHZ=${CANARY_SYS_CLK_KHZ})
    if (CANARY_PAGE_LOADER_MAX_PAGES)
        target_compile_definitions(${target} PRIVATE PAGE_LOADER_MAX_PAGES=${CANARY_PAGE_LOADER_MAX_PAGES})
    endif()
    target_compile_definitions(${target} PRIVATE
        NT4_TOPIC_AGE_TRACKING=$<BOOL:${CANARY_NT4_TOPIC_AGE_TRACKING}>
        CANARY_STACK_WATERMARK=$<BOOL:${CANARY_STACK_WATERMARK}>
        CANARY_PC_SAMPLE=$<BOOL:${CANARY_PC_SAMPLE}>
        CANARY_DISPLAY_POWER_MANAGEMENT=$<BOOL:${CANARY_DISPLAY_POWER_MANAGEMENT}>
        CANARY_PAGE_TRANSITIONS=$<BOOL:${CANARY_PAGE_TRANSITIONS}>
        CANARY_RELEASE=$<BOOL:${CANARY_RELEASE}>
        CANARY_PC_SAMPLE_COUNT=${CANARY_PC_SAMPLE_COUNT}
        # The measured core0 watermark exhausted 2 KiB. Reserve all Scratch Y
        # for core0; core1 gets its own stack at launch, leaving Scratch X free.
        PICO_STACK_SIZE=0x1000
        PICO_CORE1_STACK_SIZE=0
    )

    target_sources(${target} PRIVATE src/camera/camera_jpeg.c)
    target_include_directories(${target} PRIVATE ${JPEGDEC_SRC})
    target_link_libraries(${target} PRIVATE pico_multicore)

    if (CANARY_CAMERA_BENCH_FIXTURES)
        set(fixtures_c ${CMAKE_CURRENT_BINARY_DIR}/camera_bench_fixtures_${target}.c)
        file(GLOB fixture_files ${CANARY_CAMERA_BENCH_FIXTURES}/*.jpg)
        add_custom_command(
            OUTPUT ${fixtures_c}
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/scripts/jpeg-fixtures-to-c.py
                    ${CANARY_CAMERA_BENCH_FIXTURES} ${fixtures_c}
            DEPENDS ${fixture_files} ${CMAKE_CURRENT_LIST_DIR}/scripts/jpeg-fixtures-to-c.py
        )
        target_sources(${target} PRIVATE
            src/camera/camera_bench.cpp
            ${fixtures_c}
        )
        target_compile_definitions(${target} PRIVATE CANARY_CAMERA_BENCH=1)
    endif()

    target_link_libraries(${target} PRIVATE
        pico_stdlib
        pico_unique_id
        pico_bootrom
        tinyusb_device
        tinyusb_board
        hardware_timer
        hardware_dma
        hardware_watchdog
        hardware_irq
        hardware_flash
        pico_flash
        lvgl
    )

    if (CMAKE_C_COMPILER_ID STREQUAL "GNU")
        target_compile_options(${target} PRIVATE
            -Wno-error=null-dereference
            -Wno-error=conversion
            -Wno-error=sign-conversion
            -Wno-error=sign-compare
        )
    endif()

    # Warnings for this project's own sources only (src/, src/boards/): never LVGL, the SDK,
    # lwIP, TinyUSB, JPEGDEC or FatFs, which are not clean under them. The three -Werror= ones
    # are the mistakes that matter: a widget kind with no case in a dispatch switch, a missing
    # return, a call to an undeclared C function.
    get_target_property(canary_target_sources ${target} SOURCES)
    set(canary_own_sources "")
    foreach(src IN LISTS canary_target_sources)
        if (src MATCHES "^src/")
            list(APPEND canary_own_sources ${src})
        endif()
    endforeach()
    set(canary_own_options -Wall -Wextra -Wno-missing-field-initializers -Werror=switch -Werror=return-type
        $<$<COMPILE_LANGUAGE:C>:-Werror=implicit-function-declaration> -Wdouble-promotion)
    if (CANARY_WERROR)
        list(APPEND canary_own_options -Werror)
    endif()
    set_source_files_properties(${canary_own_sources} PROPERTIES COMPILE_OPTIONS "${canary_own_options}")

    # Runs the hot code from SRAM instead of through the 16 KB XIP flash
    # cache: ld/default_text_excludes.incl.in lists which objects, and why.
    pico_add_linker_script_override_path(${target} ${CMAKE_BINARY_DIR}/ld FILES default_text_excludes.incl)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS ${CMAKE_BINARY_DIR}/ld/default_text_excludes.incl)

    pico_add_extra_outputs(${target})
endfunction()

# The one firmware image of this build directory, for the board chosen above. Its output name is
# canary.elf/.uf2 for the default board and canary-<id> for the others.
add_executable(canary ${CANARY_COMMON_SOURCES} ${CANARY_BOARD_SOURCES})
set_target_properties(canary PROPERTIES OUTPUT_NAME ${CANARY_OUTPUT_NAME})
target_include_directories(canary PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/boards/${CANARY_BOARD})
foreach(dir IN LISTS CANARY_BOARD_INCLUDE_DIRS)
    target_include_directories(canary PRIVATE ${CMAKE_CURRENT_LIST_DIR}/${dir})
endforeach()
if (CANARY_BOARD_LIBRARIES)
    target_link_libraries(canary PRIVATE ${CANARY_BOARD_LIBRARIES})
endif()
if (CANARY_BOARD_DEFINITIONS)
    target_compile_definitions(canary PRIVATE ${CANARY_BOARD_DEFINITIONS})
endif()
foreach(pio IN LISTS CANARY_BOARD_PIO_HEADERS)
    pico_generate_pio_header(canary ${CMAKE_CURRENT_LIST_DIR}/${pio})
endforeach()
# The SDK's board header may declare less flash than the board has (pico2 says 4 MiB), and
# flash_range_erase()/flash_range_program() hard-assert against that size. The board's own
# BoardInfo.flash_bytes is checked against this in its board .cpp.
pico_override_flash_size(canary ${CANARY_BOARD_FLASH_BYTES})
if (COMMAND canary_board_configure)
    canary_board_configure(canary)
endif()
canary_configure_target(canary)
# The JPEG decoder and the board's display driver also stay at -O3. Appended after
# canary_configure_target(), which sets this property for the warning flags.
set_property(SOURCE src/camera/camera_jpeg.c ${CANARY_BOARD_O3_SOURCES} APPEND PROPERTY COMPILE_OPTIONS -O3)
