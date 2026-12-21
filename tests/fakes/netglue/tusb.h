#pragma once

// Test-only stand-in for the few TinyUSB calls the network glue makes (see fake_tusb.h).

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The RNDIS frame size the firmware's tusb_config.h sets (1514: a full Ethernet frame, no FCS).
#define CFG_TUD_NET_MTU 1514

bool tud_ready(void);
void tud_task(void);
bool tud_network_can_xmit(uint16_t size);
void tud_network_xmit(void *ref, uint16_t arg);
void tud_network_recv_renew(void);

// What the application provides to TinyUSB's network class (usb_netif.cpp defines them).
extern uint8_t tud_network_mac_address[6];
bool tud_network_recv_cb(const uint8_t *src, uint16_t size);
uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg);
void tud_network_init_cb(void);

#ifdef __cplusplus
}
#endif
