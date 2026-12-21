#pragma once

#include "lwip/ip4_addr.h"

// IPv4-only build, as in firmware (LWIP_IPV6 0): ip_addr_t is ip4_addr_t.
typedef ip4_addr_t ip_addr_t;
#define ip_2_ip4(ipaddr) (ipaddr)
