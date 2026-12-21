#pragma once

#include <cstddef>
#include <cstdint>

// Value providers for the "diagnostics" standard page's local (non-NT4)
// widgets: USB IP, NT4 link status/diagnostics, network-candidate
// state, firmware version and uptime. All of them are in the cold translation unit
// src/diagnostics/diagnostics_device.cpp; the USB IP and network-candidate ones read the
// networking state in network/usb_netif.cpp through canary_netif_ip_text() / canary_network_state() (network/network_candidates.h).
// Declared here so
// pages/page_registry.cpp can wire them into the "diagnostics" page's
// WidgetDescriptor table as plain function pointers (see
// WidgetDescriptor::provider and WidgetType::kLocalKeyValue in
// pages/page.h). Each matches LocalKeyValueProvider's signature.

bool diagnostics_provide_usb_ip(char *out, size_t out_size);
bool diagnostics_provide_nt4_status(char *out, size_t out_size);
bool diagnostics_provide_nt4_diagnostics(char *out, size_t out_size);
bool diagnostics_provide_network_diag(char *out, size_t out_size);

// systemcore_diag_alerts_status() (src/systemcore_diag/systemcore_diag_alerts.h), exposed on the
// "diagnostics" page the same way diagnostics_provide_nt4_status() exposes
// nt4_status() -- so the state of the Systemcore alerts feed (the diagnostics hub's
// /Netcomm/Alerts/ topics; "Idle"/"Connecting"/"Connected"/"Retrying") is visible even when the
// "Alerts" page itself was never reached (e.g. it hangs on activation).
bool diagnostics_provide_alerts_status(char *out, size_t out_size);

// Direct passthroughs to src/board/board.h's own diagnostics functions --
// declared here (rather than having page_registry.cpp include board.h
// directly) so this file stays the one place page_registry.cpp looks for
// every "diagnostics" page provider, board-specific or not. Boards with no
// IMU/touchscreen (e.g. the 1.47" LCD board) always return false; the
// widget just shows nothing, matching every other provider's convention
// for "no value available yet".
bool diagnostics_provide_orientation(char *out, size_t out_size);
bool diagnostics_provide_touch_status(char *out, size_t out_size);

// Device identity / health rows for the "diagnostics" page. Both live in a cold
// (flash-resident) translation unit, diagnostics_device.cpp.
// "Firmware": the version, build kind and git revision, e.g. "v0.1.0 (a1b2c3d)"
// (src/firmware_version.h). "Uptime": time since power-up, "3d 4h", "2h 05m",
// "7m 12s", "41s".
bool diagnostics_provide_firmware_version(char *out, size_t out_size);
bool diagnostics_provide_uptime(char *out, size_t out_size);

// The "Connecting" page's widget is wired in diagnostics_splash.h; its data
// model is the widget's own (widgets/lv_connection_splash_format.h).
