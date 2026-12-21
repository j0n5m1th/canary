#pragma once

#include "lwip/err.h"
#include "lwip/netif.h"

#ifdef __cplusplus
extern "C" {
#endif
err_t etharp_output(struct netif *netif, struct pbuf *q, const ip4_addr_t *ipaddr);
#ifdef __cplusplus
}
#endif
