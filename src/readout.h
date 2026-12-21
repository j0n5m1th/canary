#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// A short list of labelled readings, as the Systemcore readout widgets draw it (fault counters, the IMU's
// attitude, a network interface's throughput, per-bus CAN frame rates, ...). Each row is a label on the
// left and a value on the right, and the level says how the value is colored. The widget shows as many
// rows as its card has height for, in order, so a provider puts the most important ones first.
// At src/ root on purpose: the producer (systemcore_diag) and the renderer (widgets) are siblings that
// must not know each other -- pages/page.h only hands the rows across.

#define READOUT_MAX_ROWS 8
#define READOUT_LABEL_MAX 11  // including the NUL
#define READOUT_VALUE_MAX 17  // including the NUL

typedef enum {
  READOUT_NORMAL = 0,   // the plain value color
  READOUT_GOOD = 1,     // the accent color: healthy / active
  READOUT_WARN = 2,     // amber: worth a look (a history, a degraded rate)
  READOUT_FAULT = 3,    // red: a fault now, a dead link
  READOUT_PENDING = 4,  // gray: no reading yet
} readout_level_t;

typedef struct {
  char label[READOUT_LABEL_MAX];
  char value[READOUT_VALUE_MAX];
  uint8_t level;  // One of readout_level_t.
} readout_row_t;

typedef struct {
  uint8_t count;  // Rows in use, 0..READOUT_MAX_ROWS.
  readout_row_t row[READOUT_MAX_ROWS];
} readout_t;

// Fills *out and returns true; false means "nothing at all yet" (the widget shows its pending look).
typedef bool (*readout_provider_t)(readout_t *out);

#ifdef __cplusplus
}
#endif
