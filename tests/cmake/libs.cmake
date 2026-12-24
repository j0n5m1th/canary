# The libraries more than one test directory links. Included by tests/CMakeLists.txt after
# canary_test.cmake and before any tests.cmake.

# Source groups the tests below combine.
set(CONTROL_WORD ${SRC}/wpilib/control_word.c)
set(FAKE_NT4 ${FAKES}/fake_networktables_ws.c ${SRC}/nt4/nt4_subscriptions.c
    ${SRC}/identity/device_identity.c)  # every get is "no value yet"
set(DIAG_FAKES ${FAKES}/fake_diagnostics.cpp ${FAKES}/fake_systemcore_diag_client.cpp
    ${FAKES}/fake_radio_client.cpp)

# --- ws_frame_core: the WebSocket wire format (src/ws_session/ws_frame.c), pure buffer in/out -------
canary_add_library(ws_frame_core
  SOURCES ${SRC}/ws_session/ws_frame.c
  PUBLIC_INCLUDES ${SRC}/ws_session ${SRC})

# --- nt4_core: the portable NT4 protocol modules and the log sink every one of them calls ---------
# DEBUG_LOG_VERBOSE=0: the tests drive module state across many cases and would drown in trace
# output. NT4_TOPIC_AGE_TRACKING=1 keeps the timestamp tests on; nt4_topics_age_tracking_off below
# is the same table as the firmware builds it. tests/fuzz/CMakeLists.txt repeats this source list.
canary_add_library(nt4_core
  SOURCES ${NT4_SRC_DIR}/nt4_msgpack.c ${NT4_SRC_DIR}/nt4_handshake.c
          ${NT4_SRC_DIR}/nt4_topics.c ${NT4_SRC_DIR}/nt4_subscriptions.c ${NT4_SRC_DIR}/nt4_announce.c
          ${NT4_SRC_DIR}/nt4_binary_frame.c ${NT4_SRC_DIR}/nt4_clock_sync.c ${NT4_SRC_DIR}/nt4_router.c
          ${SRC}/identity/device_identity.c
          ${SRC}/debug_log.c
  LIBS ws_frame_core
  PUBLIC_INCLUDES ${NT4_SRC_DIR} ${SRC}
  PUBLIC_DEFINES DEBUG_LOG_VERBOSE=0 NT4_TOPIC_AGE_TRACKING=1
  MSVC_DEFINES _CRT_SECURE_NO_WARNINGS)  # every strncpy call is bounded and terminated by hand

canary_add_library(nt4_topics_age_tracking_off
  SOURCES ${NT4_SRC_DIR}/nt4_topics.c ${SRC}/debug_log.c
  PUBLIC_INCLUDES ${NT4_SRC_DIR} ${SRC}
  PUBLIC_DEFINES DEBUG_LOG_VERBOSE=0 NT4_TOPIC_AGE_TRACKING=0
  MSVC_DEFINES _CRT_SECURE_NO_WARNINGS)

# The sources include their own headers as "alerts/alerts_protocol.h", hence src/ as well.
# tests/fuzz/CMakeLists.txt repeats this source list.
canary_add_library(alerts_core
  SOURCES ${ALERTS_SRC_DIR}/alerts_protocol.c ${ALERTS_SRC_DIR}/alerts_hub.c ${ALERTS_SRC_DIR}/alerts_table.c
  PUBLIC_INCLUDES ${ALERTS_SRC_DIR} ${SRC}
  MSVC_DISABLE 4996)

# --- The real page code: page manager, registry, every widget, against the host fakes -------------
# The source list is the one the golden-image renderer and the page builder build
# (tools/lv_preview/real_page_sources.cmake). What each variant leaves out is supplied by the
# test, the shared nt4_core, or theme_canary instead.
set(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)
set(SRC_DIR ${SRC})
set(FAKES_DIR ${FAKES})
include(${REPO_ROOT}/tools/lv_preview/real_page_sources.cmake)
set(PAGE_SOURCES ${CANARY_REAL_PAGE_SOURCES})
# page_loader and page_def_json are linked only by the tests that load pages; the swerve widget is
# #included by one test and built as a source by the others; the theme is theme_canary.
list(REMOVE_ITEM PAGE_SOURCES ${SRC}/pages/page_loader.cpp ${SRC}/pages/page_def_json.c
     ${SRC}/nt4_widgets/nt4_swerve_chassis.cpp ${SRC}/widgets/lv_theme_canary.cpp)
set(PAGE_FAKE_NT4_SOURCES ${SRC}/debug_log.c ${SRC}/nt4/nt4_router.c ${SRC}/nt4/nt4_subscriptions.c
    ${SRC}/nt4/nt4_clock_sync.c ${FAKES}/fake_networktables_ws.c
    ${SRC}/identity/device_identity.c)
set(PAGE_LIB_MSVC_DISABLE 4996 4244)  # strncpy; LVGL's lv_color16_to_color() with a runtime theme color

# canary_pages: the page code with fake_networktables_ws.c, where every NT4 read is "no value yet"
# and the clock is tests/fakes/pico/time.h.
set(sources ${PAGE_SOURCES})
list(REMOVE_ITEM sources ${SRC}/nt4/nt4_router.c)
canary_add_library(canary_pages
  SOURCES ${sources} ${SRC}/nt4_widgets/nt4_swerve_chassis.cpp
  PUBLIC_INCLUDES ${FAKES} ${SRC}
  MSVC_DISABLE ${PAGE_LIB_MSVC_DISABLE})

# canary_pages_compact: canary_pages built for the compact display profile (320x172, no blit), for
# the layout tests that run at that size. Link it only from a test with the same PROFILE.
set(COMPACT_PROFILE ${TESTS_DIR}/fakes/boards/compact_board)
canary_add_library(canary_pages_compact
  SOURCES ${sources} ${SRC}/nt4_widgets/nt4_swerve_chassis.cpp
  PUBLIC_INCLUDES ${FAKES} ${SRC}
  PROFILE ${COMPACT_PROFILE}
  MSVC_DISABLE ${PAGE_LIB_MSVC_DISABLE})

# canary_pages_drive: the same code on the REAL topic table (nt4_core) through
# fake_nt4_real_table.cpp, with a hand-driven clock (tests/fakes/drive_clock/pico/time.h, found
# before tests/fakes/pico/). For the tests that replay a drive or a user's finger.
set(sources ${PAGE_SOURCES})
list(REMOVE_ITEM sources ${PAGE_FAKE_NT4_SOURCES})
canary_add_library(canary_pages_drive
  SOURCES ${sources} ${SRC}/display_power/display_power_feed.cpp ${SRC}/robot_contact/robot_contact.cpp ${FAKES}/fake_nt4_real_table.cpp
  PUBLIC_INCLUDES ${FAKES}/drive_clock ${FAKES} ${TESTS_DIR} ${SRC} ${SRC}/nt4_widgets
  LIBS nt4_core
  MSVC_DISABLE ${PAGE_LIB_MSVC_DISABLE})
