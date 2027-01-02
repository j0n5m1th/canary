// Which Canary this is, when there are several on one robot (docs/adr/0020). Everything here is
// derived from the RP2350's factory-programmed unique id, so it is the same after every boot and
// reflash and does not depend on which USB port the Board is in. Nothing is stored (ADR 0003).
//
// Derived from that id:
//   - the device ID, six upper-case hex characters: how the Robot program addresses one Board
//     (/Canary/Devices/<id>/...), and what the screen shows;
//   - the USB network adapter's MAC address, so two Boards never present the same one;
//   - the address block of the USB link's own subnet, a /29 in 172.28.0.0/15, so a host with
//     several Boards plugged in can route to each.
//
// Pure C, no Pico SDK: boot_sequence.cpp reads the unique id and hands it in. A build that never
// calls device_identity_init() (host tests, the previews) is device "000000".
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DEVICE_ID_LEN 6
#define DEVICE_RAW_ID_BYTES 8
#define DEVICE_MAC_BYTES 6

// Every topic that belongs to one Board is under DEVICE_TOPIC_ROOT "<id>/".
#define DEVICE_TOPIC_ROOT "/Canary/Devices/"

// The prefixes a Board asks the server to announce, names only (nt4_watch_devices()): every Board's
// topics, and the common status ones a lone Board publishes and later withdraws. The server sends no
// unannounce for a topic a client only published, and then leaves a later topic unannounced to it.
#define DEVICE_WATCHED_PREFIXES {DEVICE_TOPIC_ROOT, "/Canary/Status/"}

typedef enum {
  DEVICE_TOPIC_PREFIX = 0,  // "/Canary/Devices/<id>/", the one subscription covering the inputs
  DEVICE_TOPIC_ACTIVE_PAGE,
  DEVICE_TOPIC_ACCENT_COLOR,
  DEVICE_TOPIC_RENDER_ORIENTATION,
  DEVICE_TOPIC_PAGES_PREFIX,  // ".../Pages/"
  DEVICE_TOPIC_BOOTSEL_MODE,
  DEVICE_TOPIC_LOG_SAVE,
  DEVICE_TOPIC_LOG_EXPORT,
  DEVICE_TOPIC_STATUS_INFO,
  DEVICE_TOPIC_STATUS_CURRENT_PAGE,
  DEVICE_TOPIC_STATUS_PAGE_KEYS,
  DEVICE_TOPIC_STATUS_PAGES,
  DEVICE_TOPIC_STATUS_DEBUG_LOG,
  DEVICE_TOPIC_STATUS_SAVE_WAITING,  // log_store/log_turn.h
  DEVICE_TOPIC_STATUS_SAVING,
  DEVICE_TOPIC_COUNT
} device_topic_t;

// The full topic names, indexed by device_topic_t; the pointers never change, the id characters in
// them are filled in by device_identity_init(). Read through device_topic().
extern const char *const g_device_topics[DEVICE_TOPIC_COUNT];

// Inline: read from the main loop's per-iteration path, which must not call into flash for it.
static inline const char *device_topic(device_topic_t topic) {
  return g_device_topics[topic];
}

// Derives everything from the RP2350's unique id. Call once at boot, before USB starts and before
// any topic is subscribed or published.
void device_identity_init(const uint8_t raw_id[DEVICE_RAW_ID_BYTES]);

// The device ID, NUL-terminated ("000000" before device_identity_init()).
const char *device_id(void);

// The MAC address the host's end of the USB link gets: locally administered, unicast, and even (the
// Board's own end is the same with the lowest bit flipped).
void device_mac(uint8_t out[DEVICE_MAC_BYTES]);

// The first address of this Board's /29, as four octets. The Board takes .1 of the block and its
// DHCP server leases .2 to .4.
void device_link_subnet(uint8_t out[4]);

#ifdef __cplusplus
}
#endif
