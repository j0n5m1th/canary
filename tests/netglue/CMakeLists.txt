# Host tests for the lwIP/TinyUSB glue.
#
# tests/fakes/netglue/ is a fake of the lwIP raw API (tcp, udp, pbuf), the Pico SDK time functions
# and the few TinyUSB calls the glue makes, with a scriptable peer (fake_lwip.h) that fails the
# test when a client breaks an lwIP contract. A glue source (e.g. src/nt4/networktables_ws.c) is
# compiled straight into each test executable, so its file statics start zeroed; setUp() re-arms it
# through its public entry point.
#
# Include order matters: tests/fakes/netglue comes before src and tests/fakes itself is never on
# the path, so <pico/time.h> and "lwip/tcp.h" resolve to the C-compatible fakes here, not to the
# C++ widget-test clock in tests/fakes/pico/.
#
#   glue_add_test(<name> SOURCES <files...> [LIBS <targets...>])
# is canary_add_test() (tests/cmake/canary_test.cmake) with the fakes linked and their include path
# first; SOURCES are relative to this directory unless absolute.

find_package(Threads REQUIRED)

add_library(netglue_fakes STATIC
  ${FAKES_NETGLUE_DIR}/fake_lwip.c
  ${FAKES_NETGLUE_DIR}/fake_clock.c
  ${FAKES_NETGLUE_DIR}/fake_tusb.c
  ${FAKES_NETGLUE_DIR}/fake_thread.c
)
# PUBLIC: every consumer sees the fakes first. Matches the firmware's include style for src/.
target_include_directories(netglue_fakes PUBLIC ${FAKES_NETGLUE_DIR})
target_link_libraries(netglue_fakes PUBLIC Threads::Threads)
target_link_libraries(netglue_fakes PRIVATE canary_test_warnings)

# /wd4996: the glue's strncpy. /wd4244:
# src/lwip_tcp_close.h returns an enum constant as err_t (int8_t), which GCC accepts and MSVC flags.
# /wd4310: networktables_ws.c compares a char with (char)0x94. /wd4267: usb_netif.cpp passes a size_t
# length to lwIP's int-taking ip4addr_ntoa_r. The fake itself needs none of them.
function(glue_add_test name)
  cmake_parse_arguments(GLUE "" "" "SOURCES;LIBS" ${ARGN})
  canary_add_test(${name} SOURCES ${GLUE_SOURCES} LIBS netglue_fakes ${GLUE_LIBS}
                  INCLUDES ${FAKES_NETGLUE_DIR} MSVC_DISABLE 4996 4244 4310 4267)
endfunction()

# Every glue source that sends a request calls tcp_queue_request() (src/network/tcp_queue.h), so
# tcp_queue.c compiles into every test that drives one: the http_get clients, the hub and control
# clients, the NT4 glue, log_fetch, and test_tcp_queue itself.
set(TCP_QUEUE ${SRC}/network/tcp_queue.c)

glue_add_test(test_fake_lwip SOURCES test_fake_lwip.c)
glue_add_test(test_fake_lwip_cpp SOURCES test_fake_lwip_cpp.cpp)
glue_add_test(test_tcp_queue SOURCES test_tcp_queue.c ${TCP_QUEUE})
# The WebSocket session (ADR 0017) against a scripted peer and a fake send function.
glue_add_test(test_ws_session
  SOURCES test_ws_session.c ${SRC}/ws_session/ws_session.c ${SRC}/ws_session/ws_session_owed.c ${SRC}/debug_log.c
  LIBS ws_frame_core)
set(NT4_CANARY ${SRC}/nt4/nt4_publishers.c ${SRC}/canary_nt4/nt4_canary_publishers.c)
# The NT4 client with no application code linked: what src/nt4 offers an application.
glue_add_test(test_nt4_publisher_client
  SOURCES test_nt4_publisher_client.c ${SRC}/nt4/networktables_ws.c ${SRC}/ws_session/ws_session.c ${SRC}/ws_session/ws_session_owed.c ${SRC}/nt4/nt4_publishers.c ${TCP_QUEUE}
  LIBS nt4_core)
glue_add_test(test_nt4_ws_lifecycle
  SOURCES test_nt4_ws_lifecycle.c ${SRC}/nt4/networktables_ws.c ${SRC}/ws_session/ws_session.c ${SRC}/ws_session/ws_session_owed.c ${NT4_CANARY} ${TCP_QUEUE}
  LIBS nt4_core)
glue_add_test(test_nt4_ws_rx
  SOURCES test_nt4_ws_rx.c ${SRC}/nt4/networktables_ws.c ${SRC}/ws_session/ws_session.c ${SRC}/ws_session/ws_session_owed.c ${NT4_CANARY} ${TCP_QUEUE}
  LIBS nt4_core)
glue_add_test(test_nt4_ws_tx
  SOURCES test_nt4_ws_tx.c ${SRC}/nt4/networktables_ws.c ${SRC}/ws_session/ws_session.c ${SRC}/ws_session/ws_session_owed.c ${NT4_CANARY} ${TCP_QUEUE}
  LIBS nt4_core)

# The Systemcore hub client (src/systemcore_diag/systemcore_diag_client.cpp), its
# alerts subscription (systemcore_diag_alerts.cpp), package-alert publisher (systemcore_diag_pkg_alert.cpp),
# phone-home (systemcore_diag_phonehome.cpp) and cold diagnostics logger (systemcore_diag_logging.cpp), with
# the real protocol decoder and the two small HTTP status clients and parsers (src/systemcore_status/) the
# readout providers ask (a test polls them itself, as src/main.cpp does); the NT4 link state it asks about
# is stubbed per test.
set(HUB_SRC_DIR ${SRC}/systemcore_diag)
set(STATUS_SRC_DIR ${SRC}/systemcore_status)
set(HUB_CLIENT_SOURCES
  ${HUB_SRC_DIR}/systemcore_diag_client.cpp
  ${HUB_SRC_DIR}/systemcore_diag_alerts.cpp
  ${SRC}/ws_session/ws_session.c ${SRC}/ws_session/ws_session_owed.c
  ${HUB_SRC_DIR}/systemcore_diag_providers.cpp
  ${HUB_SRC_DIR}/systemcore_diag_phonehome.cpp
  ${HUB_SRC_DIR}/systemcore_diag_hub_open.cpp
  ${HUB_SRC_DIR}/systemcore_diag_pkg_alert.cpp
  ${SRC}/identity/device_identity.c
  ${HUB_SRC_DIR}/systemcore_diag_logging.cpp
  ${HUB_SRC_DIR}/systemcore_diag_protocol.c
  ${HUB_SRC_DIR}/systemcore_diag_protocol_announce.c
  ${HUB_SRC_DIR}/systemcore_diag_protocol_values.c
  ${HUB_SRC_DIR}/systemcore_diag_readout.c
  ${STATUS_SRC_DIR}/hwmon_parse.c
  ${STATUS_SRC_DIR}/wifi_ap_parse.c
  ${STATUS_SRC_DIR}/hwmon_client.cpp
  ${STATUS_SRC_DIR}/wifi_ap_client.cpp
  ${SRC}/network/http_get.cpp ${SRC}/network/http_response_head.cpp
  ${SRC}/network/http_poller.cpp ${SRC}/network/http_request.cpp
  ${SRC}/network/tcp_queue.c
  ${SRC}/pkg_version/pkg_version.c)
glue_add_test(test_hub_client
  SOURCES test_hub_client.cpp ${HUB_CLIENT_SOURCES}
  LIBS alerts_core nt4_core)
glue_add_test(test_hub_phonehome
  SOURCES test_hub_phonehome.cpp ${HUB_CLIENT_SOURCES}
  LIBS alerts_core nt4_core)
glue_add_test(test_hub_status_requests
  SOURCES test_hub_status_requests.cpp ${HUB_CLIENT_SOURCES}
  LIBS alerts_core nt4_core)
# What is forgotten when the Systemcore goes away, across the hub client's phone-home and the radio, status and
# package-check clients, driven through systemcore_clients.h as the firmware does (the radio's address comes
# from the phone-home reply).
glue_add_test(test_systemcore_session
  SOURCES test_systemcore_session.cpp ${HUB_CLIENT_SOURCES}
          ${SRC}/radio/radio_client.cpp ${SRC}/radio/radio_status_parser.c
          ${SRC}/pkg_version/pkg_version_client.cpp
  LIBS alerts_core nt4_core)

# The one-shot HTTP clients: each source compiled into its own
# executable, with the real parser it feeds.
glue_add_test(test_wifi_ap_client
  SOURCES test_wifi_ap_client.cpp ${STATUS_SRC_DIR}/wifi_ap_client.cpp ${SRC}/network/http_get.cpp ${SRC}/network/http_response_head.cpp
          ${SRC}/network/http_poller.cpp ${SRC}/network/http_request.cpp
          ${TCP_QUEUE} ${STATUS_SRC_DIR}/wifi_ap_parse.c
  LIBS nt4_core)
glue_add_test(test_hwmon_client
  SOURCES test_hwmon_client.cpp ${STATUS_SRC_DIR}/hwmon_client.cpp ${SRC}/network/http_get.cpp ${SRC}/network/http_response_head.cpp
          ${SRC}/network/http_poller.cpp ${SRC}/network/http_request.cpp
          ${TCP_QUEUE} ${STATUS_SRC_DIR}/hwmon_parse.c
  LIBS nt4_core)
glue_add_test(test_pkg_version_client
  SOURCES test_pkg_version_client.cpp
          ${SRC}/pkg_version/pkg_version_client.cpp ${SRC}/pkg_version/pkg_version.c
          ${SRC}/network/http_get.cpp ${SRC}/network/http_response_head.cpp ${SRC}/network/http_poller.cpp ${SRC}/network/http_request.cpp ${TCP_QUEUE}
  LIBS alerts_core nt4_core)
glue_add_test(test_radio_client
  SOURCES test_radio_client.cpp ${SRC}/radio/radio_client.cpp ${SRC}/network/http_get.cpp ${SRC}/network/http_response_head.cpp
          ${SRC}/network/http_poller.cpp ${SRC}/network/http_request.cpp
          ${TCP_QUEUE} ${SRC}/radio/radio_status_parser.c
  LIBS nt4_core)
glue_add_test(test_systemcore_control_client
  SOURCES test_systemcore_control_client.cpp
          ${SRC}/systemcore_control/systemcore_control_client.cpp ${TCP_QUEUE}
  LIBS alerts_core nt4_core)

# The shared one-shot GET itself, driven directly: the on_done contract its client tests can only
# see through a client's own state.
glue_add_test(test_http_get SOURCES test_http_get.cpp ${SRC}/network/http_get.cpp ${SRC}/network/http_response_head.cpp ${TCP_QUEUE})

# The HTTP poller, driven directly with a small client of its own: the cadence, the NT4 link and the
# Robot-contact lock rules every on-demand HTTP client shares.
glue_add_test(test_http_poller
  SOURCES test_http_poller.cpp ${SRC}/network/http_poller.cpp ${SRC}/network/http_request.cpp ${SRC}/network/http_get.cpp ${SRC}/network/http_response_head.cpp
          ${TCP_QUEUE}
  LIBS nt4_core)

# The saved-log download: log_fetch.cpp with a fake log sink
# (defined in the test: slow, failing, recording) in place of the flash and SD stores.
glue_add_test(test_log_fetch
  SOURCES test_log_fetch.cpp ${SRC}/log_store/log_fetch.cpp ${SRC}/network/http_response_head.cpp ${TCP_QUEUE}
          ${SRC}/debug_log.c
  LIBS lvgl)

# What starts a saved-log fetch on its own (the development topics and the after-match auto-capture):
# log_triggers.cpp with a stubbed fetch, export entry, NT4 and Systemcore control client.
glue_add_test(test_log_triggers
  SOURCES test_log_triggers.cpp ${SRC}/log_store/log_triggers.cpp ${SRC}/debug_log.c
          ${SRC}/identity/device_identity.c
  LIBS lvgl)

# Taking turns to save with the other Boards: log_turn.cpp against a stubbed NT4 client.
glue_add_test(test_log_turn
  SOURCES test_log_turn.cpp ${SRC}/log_store/log_turn.cpp ${SRC}/canary_nt4/nt4_peers.c ${SRC}/identity/device_identity.c)

# Whether this is the only Board: nt4_solo.c against a stubbed NT4 client.
glue_add_test(test_nt4_solo
  SOURCES test_nt4_solo.cpp ${SRC}/canary_nt4/nt4_solo.c ${SRC}/canary_nt4/nt4_peers.c ${SRC}/identity/device_identity.c)

# The USB Ethernet glue: usb_netif.cpp with the fake TinyUSB and a
# test-defined netif/ethernet_input; the rotation logic and the candidate table are the real ones.
glue_add_test(test_usb_netif
  SOURCES test_usb_netif.cpp ${SRC}/network/usb_netif.cpp ${SRC}/network/network_candidates.cpp
          ${SRC}/identity/device_identity.c)

# Which Board this is (several on one robot): the derived identity and the DHCP candidate's subnet.
glue_add_test(test_device_identity
  SOURCES test_device_identity.cpp ${SRC}/network/network_candidates.cpp
          ${SRC}/identity/device_identity.c)

# The UDP log queue: debug_log_udp.cpp with test-defined
# debug_log_set_transport() and usb_netif_transmit_idle().
glue_add_test(test_debug_log_udp
  SOURCES test_debug_log_udp.cpp ${SRC}/debug_log_udp.cpp)

# Per-target CTest LABELS from the // BEHAVIOR: tags of the tests defined here. A CTest property is
# scoped to the directory that defined the test, so tests/behavior_labels.cmake cannot label these;
# scripts/check-behavior-links.py --write-labels generates this file instead. Keep it last.
include(${CMAKE_CURRENT_LIST_DIR}/behavior_labels.cmake OPTIONAL)
