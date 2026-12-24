// The network candidates (see network_candidates.h).

#include "network_candidates.h"

NetworkCandidate g_network_candidates[] = {
    {INIT_IP4(172, 27, 0, 2), INIT_IP4(172, 27, 0, 1), "systemcore-usb0"},
    {INIT_IP4(172, 26, 0, 2), INIT_IP4(172, 26, 0, 1), "systemcore-usb1"},
    // The addresses of device "000000"; network_candidates_set_link_subnet() sets the real ones.
    {INIT_IP4(172, 28, 0, 1), INIT_IP4(172, 28, 0, 2), "dev-host-dhcp"},
};

const size_t kNetworkCandidateCount =
    sizeof(g_network_candidates) / sizeof(g_network_candidates[0]);

void network_candidates_set_link_subnet(const uint8_t subnet[4]) {
  NetworkCandidate &dhcp = g_network_candidates[kNetworkCandidateCount - 1];
  dhcp.self_ip = INIT_IP4(subnet[0], subnet[1], subnet[2], subnet[3] + 1u);
  dhcp.server_ip = INIT_IP4(subnet[0], subnet[1], subnet[2], subnet[3] + 2u);
}
