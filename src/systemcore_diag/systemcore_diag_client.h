#pragma once

// lwIP transport for the "Overview"/"System" pages' local (non-NT4-topic)
// data: a second, independent NT4-over-WebSocket client against the
// Systemcore's internal hub (port 6810), plus a UDP "LLPhoneHome" query
// (port 5808) for the Systemcore's own wlan0/eth0 addresses. See
// systemcore_diag_protocol.h for the pure decode/format logic this calls
// into.
//
// Untested here (like networktables_ws.c/camera_stream.cpp):
// this is the lwIP raw-API glue. The protocol logic it calls is covered by
// tests/systemcore_diag/test_systemcore_diag_protocol.c.

#include <cstddef>

#include "can_status.h"
#include "canivore_status.h"
#include "channel_status.h"
#include "readout.h"

// Call once at boot, after lwIP is up (same timing as the main NT4 client's
// own start).
void systemcore_diag_client_init();

// Call once per main-loop iteration. A no-op (does nothing, provider
// functions below just return false) until the main NT4 connection is up --
// this client needs nt4_server_ip(), the same host the internal hub and the
// phone-home responder live on. The HTTP status clients (src/systemcore_status/, radio,
// pkg_version) are not driven from here: systemcore_clients.h polls them beside it.
void systemcore_diag_client_poll();

// The page builder package's version-mismatch alert (pkg_version/pkg_version.h): what pkg_version_client.cpp
// found. Active means a package of a different version is installed on the Systemcore; level is the alert
// level (1 medium, 2 low) and text the message. The alert goes into this board's alerts table at once and is
// published on the hub as a standard alert (/Netcomm/Alerts/Canary/<level>/page-builder-version/...) while the
// hub connection is open. Inactive removes both.
void systemcore_diag_set_package_alert(bool active, int level, const char *text);

// Whether the hub connection is open right now. A Systemcore that answers here is a real one: a dev PC or a
// WPILib simulation has no hub on port 6810. The System menu's robot actions need it.
bool systemcore_diag_hub_open();

// LocalKeyValueProvider-compatible text functions (see pages/page.h) for
// the "Overview" and "System" pages -- each formats the last received value
// or returns false if it is not available yet.
// Typed values read straight from the hub's own topics ("/sys/battery", "/Netcomm/Status/HasUserCode"):
// false until the hub has delivered one. LocalDoubleProvider / LocalBoolProvider for the battery bar
// (the Overview page, the `battery` custom-page preset) and the "Code Running" box (Pre-Match, the
// `code_running` preset). They are not mirrored into any NT4 topic.
bool systemcore_diag_provide_battery_volts(double *volts);
bool systemcore_diag_provide_code_running(bool *running);
// True while the subsystem reports no fault (the hub's /sys/faults/data); false until the hub has
// delivered one. LocalBoolProviders for the Factory page and the usb_ok / rsl_ok / io_ok / i2c_ok presets.
bool systemcore_diag_provide_usb_ok(bool *ok);
bool systemcore_diag_provide_rsl_ok(bool *ok);
bool systemcore_diag_provide_io_ok(bool *ok);
bool systemcore_diag_provide_i2c_ok(bool *ok);
bool systemcore_diag_provide_display_ok(bool *ok);
// Overall fault flag plus what each SmartIO pin is doing (channel_status.h): a ChannelStatusProvider for
// the Factory page and the io_status preset. False until the board has heard anything for the group. (The
// USB and I2C ones read the Systemcore's hwmon service and live in systemcore_status/hwmon_client.h.)
bool systemcore_diag_provide_io_status(channel_status_t *out);
bool systemcore_diag_provide_imu_ok(bool *ok);

// --- Hub readouts: the custom-page presets that read more of the internal hub ---------------------------
// Each call asks for the hub topics it reads (on demand: they are subscribed only while some widget keeps
// asking, see hub_demand.h), so the first reading arrives a moment after a page with the widget opens and
// these return false until it does. They are not mirrored into any NT4 topic.
// Brownout: true while neither /sys/brownout nor the IOFaults brownout flag reports one.
bool systemcore_diag_provide_brownout_ok(bool *ok);
bool systemcore_diag_provide_rail_3v3(char *out, size_t out_size);  // "0.00 A"
// The IO link to the RT subsystem: the update rates (/sys/iofreq / iorxfreq), and whether both are near
// their nominal values.
bool systemcore_diag_provide_io_link_ok(bool *ok);
bool systemcore_diag_provide_io_rate(char *out, size_t out_size);  // "998 / 497 Hz"
bool systemcore_diag_provide_fault_counts(readout_t *out);
bool systemcore_diag_provide_imu_attitude(readout_t *out);
bool systemcore_diag_provide_imu_motion(readout_t *out);
bool systemcore_diag_provide_net_wlan0(readout_t *out);
bool systemcore_diag_provide_net_eth0(readout_t *out);
bool systemcore_diag_provide_can_fps(readout_t *out);
// The `canivore` widget's snapshot of the CANivore a page names (see systemcore_diag_canivore_pick() for how
// the name is resolved), with an estimated utilization (canivore_estimate.h). Unhealthy for a few seconds
// after the interface's error or drop counters last rose. False until the hub has sent a reading.
bool systemcore_diag_provide_canivore_status(const char *name, canivore_status_t *out);
bool systemcore_diag_provide_code_ready(bool *ready);
bool systemcore_diag_provide_watchdog_active(bool *active);
bool systemcore_diag_provide_robot_info(readout_t *out);
// The robot console: the last console line, the latest error or warning, the last program crash.
bool systemcore_diag_provide_console_line(char *out, size_t out_size);
bool systemcore_diag_provide_console_error(char *out, size_t out_size);
bool systemcore_diag_provide_crash_info(char *out, size_t out_size);
bool systemcore_diag_provide_mc_banks(readout_t *out);

bool systemcore_diag_provide_team(char *out, size_t out_size);
bool systemcore_diag_provide_wifi_ip(char *out, size_t out_size);
bool systemcore_diag_provide_eth_ip(char *out, size_t out_size);
bool systemcore_diag_provide_canfd_active(char *out, size_t out_size);
bool systemcore_diag_provide_can_health(char *out, size_t out_size);
// Typed snapshot for the Overview CAN widget; false until per-bus CAN-FD
// mode or at least one valid per-bus health value has arrived.
bool systemcore_diag_provide_can_status(can_status_t *out);
bool systemcore_diag_provide_cpu_percent(char *out, size_t out_size);
bool systemcore_diag_provide_temp_celsius(char *out, size_t out_size);
bool systemcore_diag_provide_storage_avail(char *out, size_t out_size);
bool systemcore_diag_provide_ram_avail(char *out, size_t out_size);
bool systemcore_diag_provide_emmc_status(char *out, size_t out_size);
bool systemcore_diag_provide_faults(char *out, size_t out_size);
bool systemcore_diag_provide_osver(char *out, size_t out_size);
