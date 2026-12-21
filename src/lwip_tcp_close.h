#pragma once

#include <stdbool.h>

#include "lwip/tcp.h"

#ifdef __cplusplus
extern "C" {
#endif

// Detaches every callback from `pcb` (so lwIP cannot call back into a client
// that is done with it), then closes it, falling back to tcp_abort() when
// tcp_close() fails, which would otherwise leak the pcb. Clearing a callback
// the client never set is harmless. Returns true if it had to abort: a
// callback that did so must return ERR_ABRT to lwIP.
static inline bool lwip_tcp_detach_and_close(struct tcp_pcb *pcb) {
  tcp_arg(pcb, NULL);
  tcp_recv(pcb, NULL);
  tcp_err(pcb, NULL);
  tcp_sent(pcb, NULL);
  tcp_poll(pcb, NULL, 0);
  if (tcp_close(pcb) == ERR_OK) {
    return false;
  }
  tcp_abort(pcb);
  return true;
}

// A client's own pcb pointer, released: closes *pcb (nothing to do for NULL) as above and sets it
// to NULL. Every client's close_pcb() is this call. Returns true if it had to abort.
static inline bool lwip_tcp_release(struct tcp_pcb **pcb) {
  if (*pcb == NULL) {
    return false;
  }
  const bool aborted = lwip_tcp_detach_and_close(*pcb);
  *pcb = NULL;
  return aborted;
}

// What an lwIP callback returns after its client may have closed the pcb: ERR_ABRT if that close
// had to abort it (lwIP must not touch the freed pcb), else ERR_OK.
static inline err_t lwip_tcp_callback_result(bool aborted) {
  return aborted ? ERR_ABRT : ERR_OK;
}

#ifdef __cplusplus
}
#endif
