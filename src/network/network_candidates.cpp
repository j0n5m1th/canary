// The network candidates (see network_candidates.h): const data only, so they stay in flash.

#include "network_candidates.h"

const NetworkCandidate kNetworkCandidates[] = {
    {INIT_IP4(172, 27, 0, 2), INIT_IP4(172, 27, 0, 1), "systemcore-usb0"},
    {INIT_IP4(172, 26, 0, 2), INIT_IP4(172, 26, 0, 1), "systemcore-usb1"},
    {INIT_IP4(192, 168, 7, 1), INIT_IP4(192, 168, 7, 2), "dev-host-dhcp"},
};

const size_t kNetworkCandidateCount = sizeof(kNetworkCandidates) / sizeof(kNetworkCandidates[0]);
