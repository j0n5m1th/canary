#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The five CAN buses' health and utilization, as the `can` widget draws it and
// systemcore_diag parses it. At src/ root on purpose: the producer
// (systemcore_diag) and the renderer (widgets) are siblings that must not know
// each other -- pages/page.h only hands the snapshot across.

#define CAN_STATUS_BUS_COUNT 5

typedef enum {
  CAN_BUS_HEALTH_UNKNOWN = 0,
  CAN_BUS_HEALTHY = 1,
  CAN_BUS_UNHEALTHY = 2,
} can_bus_health_t;

typedef struct {
  uint8_t health;  // One of can_bus_health_t.
  bool utilization_known;
  uint16_t utilization_hundredths_percent;  // 0..10000 represents 0.00..100.00%.
  bool can_fd_known;
  bool can_fd;
} can_bus_status_t;

typedef struct {
  can_bus_status_t buses[CAN_STATUS_BUS_COUNT];
} can_status_t;

typedef bool (*can_status_provider_t)(can_status_t *out);

#ifdef __cplusplus
}
#endif
