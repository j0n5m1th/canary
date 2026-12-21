# tests/nt4/ mirrors src/nt4/, one test file per module (the lwIP glue is tests/netglue/).
foreach(t test_msgpack test_handshake test_topics test_subscriptions test_announce
          test_binary_frame test_option_list test_clock_sync test_transport_lifecycle
          test_publisher_declare test_router)
  canary_add_test(${t} SOURCES ${t}.c LIBS nt4_core)
endforeach()
# /W4 findings in these tests' own sources (they were built at MSVC's default level before the
# shared warnings target): C4127 constant conditions, C4310 truncating constant casts.
if (MSVC)
  target_compile_options(test_option_list PRIVATE /wd4127)
  target_compile_options(test_msgpack PRIVATE /wd4310)
endif()

# The topic table with diagnostic tracking off, as the firmware builds it: both timestamp getters
# and the source-timestamp setter's no-op, without changing the enabled suite above.
canary_add_test(test_topic_age_tracking_off SOURCES test_topic_age_tracking_off.c
                LIBS nt4_topics_age_tracking_off)

# A runtime benchmark of the announce-burst parse, not a ctest test (build with --config Release).
canary_add_test(bench_nt4_announce SOURCES bench_nt4_announce.c LIBS nt4_core BENCH)
