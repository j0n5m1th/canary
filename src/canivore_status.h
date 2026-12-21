#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "can_status.h"

#ifdef __cplusplus
extern "C" {
#endif

// One CANivore's snapshot for the `canivore` widget (widgets/lv_canivore_status.h): the same health and
// utilization the CAN widget shows per bus, for the single CANivore a page names.
// At src/ root on purpose, like can_status.h: systemcore_diag produces it, widgets render it, and the
// two must not know each other.
typedef struct {
  uint8_t health;  // One of can_bus_health_t (CAN_BUS_HEALTH_UNKNOWN: nothing heard yet).
  bool utilization_known;
  uint16_t utilization_hundredths_percent;  // 0..10000 represents 0.00..100.00%.
  bool fps_known;
  uint16_t frames_per_second;  // Frames on the bus, receive plus transmit.
} canivore_status_t;

// Fills *out for the CANivore called `name` (the CANbus name the page's label gives; see
// systemcore_diag_provide_canivore_status). False until the board has heard anything for it.
typedef bool (*canivore_status_provider_t)(const char *name, canivore_status_t *out);

#ifdef __cplusplus
}
#endif
