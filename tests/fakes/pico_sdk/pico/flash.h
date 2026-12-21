#pragma once

#include <stdint.h>

#define PICO_OK 0

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*fake_flash_safe_fn)(void *);
int flash_safe_execute(fake_flash_safe_fn func, void *param, uint32_t enter_exit_timeout_ms);

#ifdef __cplusplus
}
#endif
