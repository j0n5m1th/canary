# tests/ws_session/ mirrors src/ws_session/: the pure WebSocket wire format. The session itself
# (ws_session.c) needs lwIP's pbuf and is tests/netglue/test_ws_session.c.
canary_add_test(test_ws_frame SOURCES test_ws_frame.c LIBS ws_frame_core)
# /W4 finding in this test's own source: C4310 truncating constant casts.
if (MSVC)
  target_compile_options(test_ws_frame PRIVATE /wd4310)
endif()
