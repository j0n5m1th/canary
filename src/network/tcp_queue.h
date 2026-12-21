#pragma once

// The one way the firmware queues a request on a live lwIP pcb: one tcp_write() with
// TCP_WRITE_FLAG_COPY, then tcp_output() to push it out. Every client that sends a request goes
// through it (http_get, camera_stream, log_fetch, the Systemcore hub and control clients, the NT4
// glue), so the classification of a failing tcp_output() is decided once instead of five ways.
//
// A tcp_output() error is not a failed request. tcp_write() has already copied the bytes into the
// pcb's send queue: the data is queued, and lwIP's own timers send what an early flush could not
// (the Systemcore control client relies on the same fact for its close: tcp_close() flushes the
// queue too). So the transient ERR_MEM and ERR_RTE are reported as ERR_OK: a caller that treated
// them as failures would close a good connection over a request that goes out a moment later, and
// one that retried them would put the message on the wire twice (test_nt4_ws_tx's
// test_subscribe_with_output_err_mem_goes_out_once pins the retry half).
//
// A failing tcp_write() is the caller's problem, so its error is returned verbatim, never folded:
// ERR_MEM from the write stage is the send buffer being full -- nothing was queued, so a retry
// later is correct and required (both WebSocket clients read exactly this for the
// session's owed-send retry, ws_session.h). A hard tcp_output() error (anything but ERR_MEM/ERR_RTE) is returned too:
// it says the pcb itself is in trouble, and closing it is the right reaction.
//
// The pcb-NULL check stays in the caller: each sender holds its own pcb pointer and knows what a
// connection it no longer has means for it (the NT4 glue checks s_pcb itself, the hub client
// answers ERR_CONN).

#include <stddef.h>

#include "lwip/err.h"
#include "lwip/tcp.h"

#ifdef __cplusplus
extern "C" {
#endif

// Queues `len` bytes of `data` on `pcb` and flushes. Returns ERR_OK when the data is queued, the
// queued-but-not-flushed case (transient tcp_output()) included; the tcp_write() error verbatim
// when the write itself fails; any other tcp_output() error; ERR_VAL for data == NULL, len == 0 or
// len > 0xffff (tcp_write()'s length argument is a u16_t, so an oversized len must be refused, not
// silently truncated).
err_t tcp_queue_request(struct tcp_pcb *pcb, const void *data, size_t len);

#ifdef __cplusplus
}
#endif
