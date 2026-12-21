#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lwip/def.h"
#include "lwip/ip4_addr.h"

// A static initializer for an ip4_addr_t.
#define INIT_IP4(a, b, c, d) {PP_HTONL(LWIP_MAKEU32(a, b, c, d))}

// The addresses the board takes in turn until one reaches an NT4 server (usb_netif.cpp rotates
// through them; the "Connecting" page lists them, see connection_status.cpp). Candidates are
// tried in order at boot, and cycled through indefinitely until one reaches an open NT4
// connection. A Systemcore statically assigns 172.27.0.1 to its "usb0" interface and 172.26.0.1
// to "usb1", with no negotiation, so a board that lands on one of those names uses the matching
// Systemcore candidate. On current Systemcore images usb0 and usb1 are the Systemcore's own gadget
// interfaces, the board lands on "usb2", and it uses the last candidate: the board runs its own
// DHCP server (board 192.168.7.1, peer 192.168.7.2), the same as on a generic dev host.
struct NetworkCandidate {
  ip4_addr_t self_ip;
  ip4_addr_t server_ip;
  const char *label;
};

// Const data in flash, defined in network_candidates.cpp.
extern const NetworkCandidate kNetworkCandidates[];
extern const size_t kNetworkCandidateCount;

// Where usb_netif.cpp's rotation through them stands (it owns that state).
struct NetworkProbeState {
  bool locked;   // a connection has been up: this candidate is the one, no more rotating
  size_t index;  // the candidate in use
  int64_t microseconds_left;  // until the next one is tried (negative once due)
  uint32_t attempts;          // candidates tried since boot
};
void canary_network_state(NetworkProbeState *out);

// The board's current IPv4 address on the USB network interface, as dotted text (usb_netif.cpp owns the netif).
void canary_netif_ip_text(char *out, size_t out_size);
