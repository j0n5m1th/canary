#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lwip/def.h"
#include "lwip/ip4_addr.h"

// An initializer for an ip4_addr_t. The cast keeps run-time octets from being a narrowing
// conversion where PP_HTONL() is wider than 32 bits (the host tests on 64-bit Linux).
#define INIT_IP4(a, b, c, d) {static_cast<u32_t>(PP_HTONL(LWIP_MAKEU32(a, b, c, d)))}

// The addresses the board takes in turn until one reaches an NT4 server (usb_netif.cpp rotates
// through them; the "Connecting" page lists them, see connection_status.cpp). Candidates are
// tried in order at boot, and cycled through until one reaches an open NT4 connection; the cycling
// resumes if that one is lost for too long (network_rotation.h).
//
// All use a /29 netmask (NETWORK_LINK_NETMASK), which holds each pair of addresses below, so the
// mask the Board's DHCP server hands out is the same whichever candidate is up when it is asked.
// The DHCP candidate's subnet is this Board's own (identity/device_identity.h), so several Boards
// on one host do not collide. A Systemcore statically assigns 172.27.0.1 to its "usb0" interface
// and 172.26.0.1 to "usb1", with no negotiation, so a board that lands on one of those names uses
// the matching Systemcore candidate. Otherwise the image renames the adapter "ethadaptN" and takes
// an address from the DHCP server the board runs (board .1 and peer .2 of its /29), the same as on
// a generic dev host: the last candidate. With several boards which of these happens can differ
// from boot to boot (docs/adr/0020).
struct NetworkCandidate {
  ip4_addr_t self_ip;
  ip4_addr_t server_ip;
  const char *label;
};

#define NETWORK_LINK_NETMASK INIT_IP4(255, 255, 255, 248)

// Defined in network_candidates.cpp.
extern NetworkCandidate g_network_candidates[];
extern const size_t kNetworkCandidateCount;

// Puts the DHCP candidate on this Board's subnet (the first address of its /29, as four octets).
// Call once at boot, before the netif is added.
void network_candidates_set_link_subnet(const uint8_t subnet[4]);

// Where usb_netif.cpp's rotation through them stands (it owns that state).
struct NetworkProbeState {
  bool locked;                // connected, or only just dropped: no rotating
  bool has_connected;         // a connection has been up since boot
  size_t index;               // the candidate in use
  int64_t microseconds_left;  // until the next one is tried (negative once due)
  uint32_t attempts;          // candidates tried since boot
};
void canary_network_state(NetworkProbeState *out);

// The board's current IPv4 address on the USB network interface, as dotted text (usb_netif.cpp owns the netif).
void canary_netif_ip_text(char *out, size_t out_size);
