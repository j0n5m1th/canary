#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// A hardware group the Systemcore reports as one overall fault flag plus several channels (the SmartIO
// pins, the USB hub's ports, the I2C buses), as the IO / USB / I2C status widgets draw it. The overall
// flag and each channel's state are independent: the Systemcore reports a fault for the group as a whole,
// never per channel, and per-channel activity comes from a different source than the fault flag.
// At src/ root on purpose: the producer (systemcore_diag) and the renderer (widgets) are siblings that
// must not know each other -- pages/page.h only hands the snapshot across.

#define CHANNEL_STATUS_MAX 8

typedef enum {
  CHANNEL_FAULT_UNKNOWN = 0,
  CHANNEL_FAULT_NONE = 1,
  CHANNEL_FAULT_PRESENT = 2,
  CHANNEL_FAULT_NOT_REPORTED =
      3,  // the group has no fault information: the widget shows no fault word
} channel_fault_t;

typedef enum {
  CHANNEL_UNKNOWN = 0,  // no reading yet
  CHANNEL_IDLE = 1,     // present / configured, nothing happening (an empty USB port, an idle pin)
  CHANNEL_ACTIVE = 2,   // in use (a device on the port, a pin with a value or rate)
} channel_state_t;

typedef struct {
  uint8_t fault;  // One of channel_fault_t.
  uint8_t count;  // Channels in use, 0..CHANNEL_STATUS_MAX; the widget draws this many.
  uint8_t state[CHANNEL_STATUS_MAX];  // One of channel_state_t each.
} channel_status_t;

// Fills *out and returns true; false means "nothing at all yet" (the widget shows its pending look).
typedef bool (*channel_status_provider_t)(channel_status_t *out);

#ifdef __cplusplus
}
#endif
