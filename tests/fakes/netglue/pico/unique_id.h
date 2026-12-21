#pragma once

#include <stdio.h>

#define PICO_UNIQUE_BOARD_ID_SIZE_BYTES 8

// A fixed id, so tests can assert what the glue sends.
static inline void pico_get_unique_board_id_string(char *id_out, unsigned len) {
  snprintf(id_out, len, "%s", "E66138A3C1B2D4F5");
}
