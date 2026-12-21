#pragma once

#include "lwip/arch.h"

// Byte-order helpers (the fake never relies on the host's order).
#define lwip_htons(x) ((u16_t)((((x) & 0xffU) << 8) | (((x) >> 8) & 0xffU)))
#define lwip_ntohs(x) lwip_htons(x)

// Address literals (lwip/def.h): the four octets as a host-order word, and its network-order form
// as ip4_addr_t stores it. Constant expressions, as network_candidates.h's INIT_IP4 needs.
#define LWIP_MAKEU32(a, b, c, d)                                                            \
  (((u32_t)((a) & 0xff) << 24) | ((u32_t)((b) & 0xff) << 16) | ((u32_t)((c) & 0xff) << 8) | \
   (u32_t)((d) & 0xff))
#define PP_HTONL(x)                                                           \
  ((((u32_t)(x) & 0x000000ffUL) << 24) | (((u32_t)(x) & 0x0000ff00UL) << 8) | \
   (((u32_t)(x) & 0x00ff0000UL) >> 8) | (((u32_t)(x) & 0xff000000UL) >> 24))
