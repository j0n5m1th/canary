# libFuzzer harnesses for the code that parses bytes from the network.
# Included from tests/CMakeLists.txt only when CANARY_FUZZ is ON, which needs Clang. Each harness is
# one LLVMFuzzerTestOneInput() calling the entry point the unit tests call; no hardware headers.
# Build and run them with scripts/run-fuzz.py, or by hand:
#   cmake --preset host-fuzz && cmake --build --preset host-fuzz && tests/build-fuzz/fuzz_page_def corpus/

if (NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "CANARY_FUZZ needs Clang (found ${CMAKE_C_COMPILER_ID}); libFuzzer is part of "
                      "Clang's runtime. Use -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++, "
                      "or run the fuzz job in CI.")
endif()

# The parent's link_libraries(theme_canary) would drag LVGL into every harness.
set_property(DIRECTORY PROPERTY LINK_LIBRARIES "")

set(FUZZ_SANITIZERS -fsanitize=fuzzer,address,undefined)
set(FUZZ_COMPILE_FLAGS ${FUZZ_SANITIZERS} -fno-sanitize-recover=undefined -fno-omit-frame-pointer
    -g -O1)

# The sources under test are compiled again here with coverage instrumentation, not linked from
# nt4_core / alerts_core, which the unit-test build compiles without it.
add_library(fuzz_nt4_core STATIC
  ${NT4_SRC_DIR}/nt4_msgpack.c
  ${TOP_SRC_DIR}/ws_session/ws_frame.c
  ${NT4_SRC_DIR}/nt4_handshake.c
  ${NT4_SRC_DIR}/nt4_topics.c
  ${NT4_SRC_DIR}/nt4_subscriptions.c
  ${NT4_SRC_DIR}/nt4_announce.c
  ${NT4_SRC_DIR}/nt4_binary_frame.c
  ${NT4_SRC_DIR}/nt4_clock_sync.c
  ${NT4_SRC_DIR}/nt4_router.c
  ${TOP_SRC_DIR}/identity/device_identity.c
  ${TOP_SRC_DIR}/debug_log.c
)
target_include_directories(fuzz_nt4_core PUBLIC ${NT4_SRC_DIR} ${TOP_SRC_DIR})
# Same definitions as nt4_core, so the topic table is the one the unit tests exercise.
target_compile_definitions(fuzz_nt4_core PUBLIC DEBUG_LOG_VERBOSE=0 NT4_TOPIC_AGE_TRACKING=1)

add_library(fuzz_alerts_core STATIC
  ${ALERTS_SRC_DIR}/alerts_protocol.c
  ${ALERTS_SRC_DIR}/alerts_hub.c
  ${ALERTS_SRC_DIR}/alerts_table.c
)
target_include_directories(fuzz_alerts_core PUBLIC ${ALERTS_SRC_DIR} ${TOP_SRC_DIR})

foreach(lib fuzz_nt4_core fuzz_alerts_core)
  target_compile_options(${lib} PRIVATE ${FUZZ_COMPILE_FLAGS} -w)
endforeach()

# fuzz_add(<name> <sources...> [LIBS <libs...>] [INCLUDES <dirs...>])
function(fuzz_add name)
  cmake_parse_arguments(F "" "" "LIBS;INCLUDES" ${ARGN})
  add_executable(${name} ${CMAKE_CURRENT_LIST_DIR}/${name}.c ${F_UNPARSED_ARGUMENTS})
  target_include_directories(${name} PRIVATE ${F_INCLUDES})
  target_link_libraries(${name} PRIVATE ${F_LIBS})
  target_compile_options(${name} PRIVATE ${FUZZ_COMPILE_FLAGS})
  target_link_options(${name} PRIVATE ${FUZZ_SANITIZERS})
  list(APPEND CANARY_FUZZ_TARGETS ${name})
  set(CANARY_FUZZ_TARGETS ${CANARY_FUZZ_TARGETS} PARENT_SCOPE)
endfunction()

set(PAGES_SRC_DIR ${TOP_SRC_DIR}/pages)
set(RADIO_SRC_DIR ${TOP_SRC_DIR}/radio)
set(SYSTEMCORE_DIAG_SRC_DIR ${TOP_SRC_DIR}/systemcore_diag)
# ${jpegdec_SOURCE_DIR} comes from canary_fetch_jpegdec() (cmake/pins.cmake) in the parent CMakeLists.txt.

fuzz_add(fuzz_nt4_ws_frame LIBS fuzz_nt4_core)
fuzz_add(fuzz_nt4_binary_frame LIBS fuzz_nt4_core)
fuzz_add(fuzz_nt4_announce LIBS fuzz_nt4_core)
fuzz_add(fuzz_page_def ${PAGES_SRC_DIR}/page_def_json.c INCLUDES ${PAGES_SRC_DIR})
fuzz_add(fuzz_mjpeg ${TOP_SRC_DIR}/camera/mjpeg_stream.c ${TOP_SRC_DIR}/camera/camera_jpeg.c
         INCLUDES ${TOP_SRC_DIR} ${jpegdec_SOURCE_DIR}/src)
fuzz_add(fuzz_hub_radio ${SYSTEMCORE_DIAG_SRC_DIR}/systemcore_diag_protocol.c
         ${SYSTEMCORE_DIAG_SRC_DIR}/systemcore_diag_protocol_announce.c
         ${SYSTEMCORE_DIAG_SRC_DIR}/systemcore_diag_protocol_values.c
         ${RADIO_SRC_DIR}/radio_status_parser.c
         LIBS fuzz_alerts_core INCLUDES ${SYSTEMCORE_DIAG_SRC_DIR} ${RADIO_SRC_DIR})

# The whole NT4 receive path on the fake lwIP (netglue_fakes, defined by tests/netglue/ before this
# directory is added): networktables_ws.c is compiled here with coverage instrumentation. Its request send
# is tcp_queue_request() (src/network/tcp_queue.c), linked in as the unit tests do.
fuzz_add(fuzz_nt4_stream ${NT4_SRC_DIR}/networktables_ws.c ${TOP_SRC_DIR}/ws_session/ws_session.c ${TOP_SRC_DIR}/ws_session/ws_session_owed.c ${NT4_SRC_DIR}/nt4_publishers.c
         ${TOP_SRC_DIR}/network/tcp_queue.c
         LIBS fuzz_nt4_core netglue_fakes INCLUDES ${CMAKE_CURRENT_LIST_DIR}/../netglue)

# camera_jpeg.c compiles JPEGDEC's jpeg.inl inside it: third-party warnings are not ours to fix.
set_source_files_properties(${TOP_SRC_DIR}/camera/camera_jpeg.c PROPERTIES COMPILE_OPTIONS "-w")

add_custom_target(fuzz_all DEPENDS ${CANARY_FUZZ_TARGETS})
