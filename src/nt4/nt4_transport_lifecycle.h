#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum { NT4_IDLE = 0, NT4_CONNECTING, NT4_WAIT_HTTP, NT4_OPEN, NT4_RETRY } nt4_state_t;

// The read and upgrade timeouts are the WebSocket session's (ws_session/ws_session.h).
enum { NT4_TRANSPORT_RETRY_MS = 2000 };

static inline bool nt4_transport_retry_due(int64_t time_until_retry_us) {
  return time_until_retry_us <= 0;
}

static inline nt4_state_t nt4_transport_connect_attempt_failed(void) {
  return NT4_RETRY;
}
