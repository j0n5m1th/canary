#pragma once

// The UDP phone-home that learns the Systemcore's own wlan0/eth0 addresses (systemcore_diag_phonehome.cpp,
// flash-resident).

// Boot (and a test's fresh world): no addresses known, the first query due at once.
void systemcore_diag_phonehome_init();

// One poll, from the Hub client's cold poll (every 100 ms): sends the query when one is due.
void systemcore_diag_phonehome_poll();

// Whether the phone-home reply of the open Systemcore session brought each address.
bool systemcore_diag_phonehome_have_wlan0_ip();
bool systemcore_diag_phonehome_have_eth0_ip();
