// The shared request send; the contract, and why a transient tcp_output() error means "queued, not
// failed", is in tcp_queue.h.
//
// Cold code by intent: this TU must stay off the SRAM lists (ld/ and src/boards/ text_excludes). The
// one SRAM-resident caller, src/nt4/networktables_ws.c, reaches it with an ordinary cross-TU call
// into flash, which keeps the shared classification out of SRAM .text.
#include "network/tcp_queue.h"

#include <stddef.h>

#include "lwip/err.h"
#include "lwip/tcp.h"

err_t tcp_queue_request(struct tcp_pcb *pcb, const void *data, size_t len) {
  if (data == NULL || len == 0 || len > 0xffffu) {
    return ERR_VAL;
  }
  const err_t written = tcp_write(pcb, data, (u16_t)len, TCP_WRITE_FLAG_COPY);
  if (written != ERR_OK) {
    // Verbatim: the write stage decides back-pressure (ERR_MEM) from real failure, and the caller
    // acts on which it was.
    return written;
  }
  const err_t out = tcp_output(pcb);
  if (out == ERR_MEM || out == ERR_RTE) {
    return ERR_OK;  // queued, not flushed: lwIP's timers send it (tcp_queue.h)
  }
  return out;
}
