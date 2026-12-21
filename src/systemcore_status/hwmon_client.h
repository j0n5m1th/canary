#pragma once

#include <stddef.h>
#include <stdint.h>

#include "channel_status.h"

// The Systemcore's HTTP status faces: the two clients of this package GET pages of the Systemcore's own
// HTTP services for the page widgets that ask for them, host-tested against the fake lwIP in
// tests/netglue/. This package sits beside src/systemcore_diag (the hub's port-6810 WebSocket client), not
// in it: its Providers read the diag client's subsystem readings (the USB and I2C fault flags, the WiFi
// address), and the diag Providers do not include this package. The radio status client is not here
// either -- it reads a different device (src/radio).

// A small HTTP client for two pages of the Systemcore's own "hwmon" service (port 4802 on the NT4
// server's address): /api/usb (the USB hub's ports) and /api/i2c (the I2C buses). It only runs while a
// widget has asked for the data in the last few seconds (hwmon_client_want()), so a board that is not on
// a page showing them sends nothing; while wanted it fetches one of the two every couple of seconds.
// The responses are scanned as they arrive (hwmon_parse.h), so no body buffer is kept.

// Lifecycle, in firmware: initialised and polled through systemcore_clients.h (one list for the Hub client
// and every HTTP status client; the Hub client does not drive them). The poll is gated on the main NT4 link
// and the Robot-contact lock.
void hwmon_client_init();
void hwmon_client_poll();

// Called by the providers below: keeps the client fetching for the next few seconds.
void hwmon_client_want();

// ChannelStatusProviders (see pages/page.h) for the Factory page and the usb_status / i2c_status presets:
// the overall fault flag from the hub's IOFaults word (systemcore_diag_provide_usb_ok() / _i2c_ok()), and
// what each channel is doing from the readings below. Each read wants the client. False until the board
// has heard anything.
bool hwmon_provide_usb_status(channel_status_t *out);
bool hwmon_provide_i2c_status(channel_status_t *out);

// The latest readings; false until a fetch succeeded or once the last one is too old to trust.
// The USB hub's port count and a bit per port (set = a device attached).
bool hwmon_usb_ports(uint8_t *port_count, uint8_t *occupied_mask);
// Each I2C bus's device count, up to max_buses; *bus_count is how many buses were reported.
bool hwmon_i2c_buses(uint8_t *bus_count, uint8_t *device_counts, size_t max_buses);
