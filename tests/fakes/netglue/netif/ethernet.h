#pragma once

#include "lwip/err.h"
#include "lwip/netif.h"

#ifdef __cplusplus
extern "C" {
#endif
err_t ethernet_input(struct pbuf *p, struct netif *netif);
#ifdef __cplusplus
}
#endif
