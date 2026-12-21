#pragma once

#include "../fake_flash.h"

// The build tells the log store the flash size it was compiled for (PICO_FLASH_SIZE_BYTES).
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES FAKE_FLASH_BYTES
#endif

#ifdef __cplusplus
extern "C" {
#endif

void flash_range_erase(uint32_t flash_offs, size_t count);
void flash_range_program(uint32_t flash_offs, const uint8_t *data, size_t count);
void flash_do_cmd(const uint8_t *txbuf, uint8_t *rxbuf, size_t count);

#ifdef __cplusplus
}
#endif
