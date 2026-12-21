#pragma once

#include "lwip/arch.h"

#ifdef __cplusplus
extern "C" {
#endif

// As in lwIP, `addr` holds the four bytes in network order (first octet in the lowest memory byte).
typedef struct ip4_addr {
  u32_t addr;
} ip4_addr_t;

#define IP4ADDR_STRLEN_MAX 16
#define IPADDR_ANY ((u32_t)0x00000000UL)
#define ip4_addr_get_u32(ipaddr) ((ipaddr)->addr)
#define ip4_addr_set_u32(ipaddr, val) ((ipaddr)->addr = (val))
#define ip4_addr_isany_val(addr1) ((addr1).addr == IPADDR_ANY)

// Dotted quad only. Returns 1 on success, 0 on a malformed string (as lwIP does).
int ip4addr_aton(const char *cp, ip4_addr_t *addr);
char *ip4addr_ntoa_r(const ip4_addr_t *addr, char *buf, int buflen);

#ifdef __cplusplus
}
#endif
