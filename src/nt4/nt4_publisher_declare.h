#pragma once

// Which publisher declarations are still owed on the current connection. A send that lwIP could not
// queue (ERR_MEM) stays owed and is tried again; one that cannot ever succeed counts as done, so it
// is not retried forever. Pure logic: networktables_ws.c supplies the send.

#include <stdbool.h>
#include <stdint.h>

typedef enum { NT4_PUB_SENT, NT4_PUB_RETRY, NT4_PUB_FAILED } nt4_pub_result_t;

// The declaration needs no further attempt: it went out, or it never will.
static inline bool nt4_pub_settled(nt4_pub_result_t result) {
  return result != NT4_PUB_RETRY;
}

static inline bool nt4_pub_complete(uint32_t done, unsigned count) {
  return done == (1u << count) - 1u;
}

typedef nt4_pub_result_t (*nt4_pub_send_fn)(unsigned index);

// Sends every declaration in [0, count) whose bit in *done is clear, setting the bit of each that
// settled. Returns true when one must be retried.
static inline bool nt4_pub_declare(uint32_t *done, unsigned count, nt4_pub_send_fn send) {
  bool retry = false;
  for (unsigned i = 0; i < count; ++i) {
    if ((*done & (1u << i)) != 0) {
      continue;
    }
    if (nt4_pub_settled(send(i))) {
      *done |= 1u << i;
    } else {
      retry = true;
    }
  }
  return retry;
}
