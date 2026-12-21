#pragma once

// The seam inside the NT4 client between the transport (networktables_ws.c: the lwIP connection, the retry
// state machine, receive buffering, SRAM-resident) and the publishers (nt4_publishers.c: flash). Not part of
// the NT4 API the rest of the firmware uses (networktables_ws.h, nt4_publish.h).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lwip/err.h"
#include "pico/time.h"

// What the publishers use of the transport.
bool nt4_transport_open(void);  // the session is open: values and declarations may go out
err_t nt4_transport_send_bytes(const void *data, size_t len);
err_t nt4_transport_send_ws_text(const char *payload);
uint64_t nt4_transport_timestamp_us(
    void);  // the clock-synced timestamp every published value carries

// What the transport asks of the publishers. nt4_poll() calls nt4_publishers_poll() only while this is set (it
// runs every main-loop pass, from SRAM; the poll is in flash).
extern bool g_nt4_publishers_busy;
void nt4_publishers_session_reset(void);
void nt4_publishers_session_opened(void);
void nt4_publishers_poll(absolute_time_t now);
bool nt4_publishers_debug_log(const char *message);
