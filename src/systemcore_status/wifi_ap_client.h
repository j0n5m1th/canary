#pragma once

#include <stddef.h>

// The Systemcore's HTTP status faces: the two clients of this package GET pages of the Systemcore's own
// HTTP services for the page widgets that ask for them, host-tested against the fake lwIP in
// tests/netglue/. This package sits beside src/systemcore_diag (the hub's port-6810 WebSocket client), not
// in it: its Providers read the diag client's subsystem readings (the USB and I2C fault flags, the WiFi
// address), and the diag Providers do not include this package. The radio status client is not here
// either -- it reads a different device (src/radio).

// A small HTTP client for one page of the Systemcore's diagnostics service (port 4800 on the NT4 server's
// address): GET /api/wifi, the access point settings its web dashboard shows, from which the board reads the
// AP's SSID suffix and password (parsed by wifi_ap_parse.h). Like hwmon_client it only runs while a widget
// has asked for the data in the last few seconds (wifi_ap_client_want()), so a board that is not showing it
// sends nothing. The settings rarely change, so once read they are kept (and re-read every 30 s while
// wanted); they are dropped when the NT4 connection is, since the next server may be a different Systemcore.

// Lifecycle, in firmware: initialised and polled through systemcore_clients.h, exactly as for hwmon_client
// above.
void wifi_ap_client_init();
void wifi_ap_client_poll();

// Called by the provider below: keeps the client fetching for the next few seconds.
void wifi_ap_client_want();

// The Factory page's WiFi row (a LocalKeyValueProvider, see pages/page.h): the WiFi IP plus the Systemcore's
// own AP's SSID suffix and password (shown in plain text on its display and dashboard, so anyone with the
// board in hand may read it), each as soon as it is known. Each read wants the client.
bool wifi_ap_provide_summary(char *out, size_t out_size);

// The latest reading; false until a fetch succeeded.
bool wifi_ap_client_get(char *suffix, size_t suffix_size, char *password, size_t password_size);
