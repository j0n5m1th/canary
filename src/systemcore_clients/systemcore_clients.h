#pragma once

// The Systemcore clients, listed once (systemcore_clients.def): the Hub client (with its
// phone-home, alerts and package-alert publisher) and the HTTP status clients (hwmon, Wi-Fi AP,
// radio, package check). boot_sequence.cpp calls init() and the main loop (src/main.cpp) calls
// poll(), and both expand that one list, so a client added to the .def is initialised and polled,
// and one left out of it is neither: there is no second list to forget. The order is the poll
// order.
//
// What a Systemcore client reads belongs to the Systemcore session it was read in
// (systemcore_session.h); each client holds its readings in a Stamp and starts over in its init(),
// so the list is also the complete set of what init() resets. No client has a link-lost callback.
//
// Not a registry: the list is an X-macro expanded at compile time into direct calls, so poll()
// inlined into the SRAM-resident main loop is five calls with no table read, and no object joins
// the SRAM list. tests/scripts/test_systemcore_clients_listed.py fails when a client that owns an
// HttpPoller is not in the list.

#include "pkg_version/pkg_version_client.h"
#include "radio/radio_client.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/wifi_ap_client.h"

namespace systemcore_clients {

// Once at boot, after lwIP is up (and again in a test's fresh world).
inline void init() {
#define SYSTEMCORE_CLIENT(name) name##_init();
#include "systemcore_clients/systemcore_clients.def"
#undef SYSTEMCORE_CLIENT
}

// Once per main-loop pass.
inline void poll() {
#define SYSTEMCORE_CLIENT(name) name##_poll();
#include "systemcore_clients/systemcore_clients.def"
#undef SYSTEMCORE_CLIENT
}

}  // namespace systemcore_clients
