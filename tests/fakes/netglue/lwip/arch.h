#pragma once

// Test-only stand-in for lwIP's basic types (see fake_lwip.h for the whole harness).

#include <stdint.h>

typedef uint8_t u8_t;
typedef int8_t s8_t;
typedef uint16_t u16_t;
typedef int16_t s16_t;
typedef uint32_t u32_t;

// lwIP's assert; the fake does not check it.
#define LWIP_ASSERT(message, assertion) ((void)(assertion))
