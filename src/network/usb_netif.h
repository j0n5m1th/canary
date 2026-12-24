#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lwip/ip4_addr.h"
#include "lwip/netif.h"

// The USB Ethernet link between TinyUSB's RNDIS driver and lwIP: the netif, the receive and
// transmit frame queues, and the rotation through the network candidates. The main loop
// (src/main.cpp) calls transmit_queued_frames() and service_traffic() every iteration; TinyUSB
// calls the tud_network_*_cb() functions defined in usb_netif.cpp.
// No host tests; it needs TinyUSB and lwIP.

// Brings lwIP up and adds the USB netif (on the first network candidate's addresses).
void init_lwip(void);

// The one netif, for the DHCP/DNS servers and the debug log's UDP socket.
struct netif *canary_usb_netif(void);

void print_netif_addrs(const char *tag, const struct netif *netif);

// The DNS server's resolver: answers only "tiny.usb", with the netif's own address.
bool dns_query_proc(const char *name, ip4_addr_t *addr);

// Applies candidate `index` to the netif and (re)starts the NT4 client against its server.
void apply_network_candidate(size_t index);

// One step of the rotation through the candidates: locks on a connection, else advances when due
// (network_rotation.h).
void usb_netif_poll_rotation(void);

// Hands queued outgoing frames to TinyUSB while its transmit buffer is free. Main-loop context
// only, never from inside a TinyUSB callback.
void transmit_queued_frames(void);

// Feeds received frames to lwIP and runs its timers. Every main-loop iteration.
void service_traffic(void);

// Call in place of tud_task(), everywhere. Pumps the device stack once, refuses a re-entrant call,
// and tells the boot trace (the gap since the previous call, and the watchdog feed).
void canary_usb_task(void);

// True when no outgoing frame is waiting for the USB IN endpoint.
bool usb_netif_transmit_idle(void);
