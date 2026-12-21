#pragma once

// The NT4 session id for the client tests that stub the link as a bool: a new id each time the link is seen
// coming up (nt4_is_connected() is called every pass, so the drop in between is always seen), 0 while it
// is down. Include once per test executable, inside no namespace; the test's nt4_is_connected() calls
// nt4_stub_observe(up) and its nt4_session_id() returns nt4_stub_session(up).

#include <stdint.h>

static uint32_t s_stub_session;
static bool s_stub_was_up;

static inline void nt4_stub_observe(bool up) {
  if (up && !s_stub_was_up) {
    ++s_stub_session;
  }
  s_stub_was_up = up;
}

static inline uint32_t nt4_stub_session(bool up) {
  nt4_stub_observe(up);
  return up ? s_stub_session : 0;
}
