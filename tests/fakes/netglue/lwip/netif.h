#pragma once

#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NETIF_MAX_HWADDR_LEN 6U
#define NETIF_FLAG_UP 0x01U
#define NETIF_FLAG_BROADCAST 0x02U
#define NETIF_FLAG_LINK_UP 0x04U
#define NETIF_FLAG_ETHARP 0x08U

struct netif;
typedef err_t (*netif_input_fn)(struct pbuf *p, struct netif *inp);
typedef err_t (*netif_output_fn)(struct netif *netif, struct pbuf *p, const ip4_addr_t *ipaddr);
typedef err_t (*netif_linkoutput_fn)(struct netif *netif, struct pbuf *p);
typedef err_t (*netif_init_fn)(struct netif *netif);

// The fields the glue reads or sets. A test fills the address ones in directly; the functions below
// are not defined by the fake library (a test that needs them defines them, see test_usb_netif.cpp).
struct netif {
  ip4_addr_t ip_addr;
  ip4_addr_t netmask;
  ip4_addr_t gw;
  netif_input_fn input;
  netif_output_fn output;
  netif_linkoutput_fn linkoutput;
  void *state;
  u16_t mtu;
  u8_t hwaddr[NETIF_MAX_HWADDR_LEN];
  u8_t hwaddr_len;
  u8_t flags;
  char name[2];
};

#define netif_ip4_addr(netif) (&(netif)->ip_addr)
#define netif_ip4_gw(netif) (&(netif)->gw)

struct netif *netif_add(struct netif *netif, const ip4_addr_t *ipaddr, const ip4_addr_t *netmask,
                        const ip4_addr_t *gw, void *state, netif_init_fn init,
                        netif_input_fn input);
void netif_set_addr(struct netif *netif, const ip4_addr_t *ipaddr, const ip4_addr_t *netmask,
                    const ip4_addr_t *gw);
void netif_set_default(struct netif *netif);
void netif_set_up(struct netif *netif);
void netif_set_link_up(struct netif *netif);

#ifdef __cplusplus
}
#endif
