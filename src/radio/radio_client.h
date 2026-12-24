#pragma once

// lwIP HTTP client that polls the FRC radio's own status endpoint
// (`GET http://10.TE.AM.1/status`, plain JSON, no auth) at ~1 Hz and
// exposes the fields the "Radio" page displays. This is the firmware-side
// replacement for the shelved Python bridge: with the Systemcore firewall now
// forwarding from this board's USB subnet to the radio's segment, and the
// netif gateway pointed at the Systemcore (see
// apply_network_candidate in network/usb_netif.cpp), the board can reach the radio directly with
// its own lwIP TCP stack -- the same stack the MJPEG camera client uses.
//
// The lwIP raw-API transport is tested against a fake lwIP (tests/netglue/test_radio_client.cpp), and
// the poll, retry and timeout rules it shares with the other HTTP clients are src/network/http_poller.cpp's
// (tests/netglue/test_http_poller.cpp). The JSON handling it feeds is pure and host-tested
// (src/radio/radio_status_parser.c).
//
// The bandwidth value reaches NT4BandwidthView through a LocalDoubleProvider
// (radio_provide_bandwidth_mbps), not a topic. Every other field is surfaced through a LocalKeyValueProvider
// (the page's widgets are kLocalKeyValue, so none of them costs an NT4
// subscription slot -- which matters because the radio's data is exactly
// what's useful when the robot's own NT4 topics may be sparse).

#include <cstddef>

// Call once at boot, after lwIP is up (same timing as the main NT4 /
// systemcore_diag clients).
void radio_client_init();

// Call once per main-loop iteration. A no-op until the main NT4 connection
// is up AND the Systemcore's eth0 address has been learned over phone-home
// (that address is the only source of the team number, from which the
// radio's 10.TE.AM.1 address is derived). While active, issues one HTTP
// GET every ~1 s, parses the response, updates the trip-time /
// reachability state and the bandwidth. On demand: it polls only while a widget has
// read a radio_provide_* function in the last few seconds (no Radio page up, no requests).
void radio_client_poll();

// LocalKeyValueProvider-compatible functions (see pages/page.h) for the
// "Radio" page's WidgetDescriptor table. Each always answers: with no current
// reading (the radio did not answer the last request, or has not yet in this
// session) radio_provide_reachable says "No" and the rest say "--".
bool radio_provide_reachable(char *out, size_t out_size);
bool radio_provide_status(char *out, size_t out_size);
bool radio_provide_version(char *out, size_t out_size);
bool radio_provide_band(char *out, size_t out_size);
bool radio_provide_ssid(char *out, size_t out_size);
bool radio_provide_signal(char *out, size_t out_size);
bool radio_provide_snr(char *out, size_t out_size);
bool radio_provide_trip(char *out, size_t out_size);
// The active band's bandwidthUsedMbps (LocalDoubleProvider, for the Radio page's bar); false until a fetch has one.
bool radio_provide_bandwidth_mbps(double *mbps);
