#pragma once

// The Robot-contact lock (ADR 0007; CONTEXT.md): the one module that owns whether the Board may
// touch the Robot. It owns the state (the Robot's decoded ControlWord and the lock), the derivation
// of both from the ControlWord and the NT4 connection (robot_contact.cpp, polled once per main-loop
// iteration), and the gate everything else asks. This header is the interface and is deliberately
// free of NetworkTables (ADR 0009: no root-level reach into nt4/ or display_power/); only the
// implementation file reads NT4.
//
// While the lock is set -- the Robot is enabled, or cannot be told apart from enabled
// (robot_contact_lock.h) -- the Board takes no touch and starts nothing new toward the Robot or the
// Systemcore: no HTTP or UDP request, no control request, no dev trigger that reboots or exports. An
// Exchange already running is let finish, so ask may_contact_robot() before STARTING one, not part-way
// through polling it (the saved-log fetch is the one place that also asks mid-exchange: it must stop
// the moment the Robot becomes enabled).
//
// Enforcement: central where a choke point exists (src/network/http_poller.cpp covers the radio,
// hwmon, wifi_ap and package-version clients), one call to this module everywhere else (the Hub's
// phone-home and package alerts, log fetch and export, the BOOTSEL trigger, the control client, the
// System menu, the widget tap gate, the touch drop). tests/scripts/test_robot_contact_gate.py scans
// src/ and fails when a file that opens a connection to the Systemcore neither asks the gate nor is
// on its exempt list (the connections that only carry traffic the protocol already owes: the main NT4
// connection, the Hub's subscribes and time pings, the camera's MJPEG GETs, the publish path). NT4
// values are never held back by the lock.
//
// The read is one inline load of a plain variable: the HTTP poller and the main loop ask every pass
// and run from SRAM.

#include "robot_contact/robot_state.h"

namespace robot_contact {

// The topic the Robot state is decoded from.
inline constexpr char kControlWordTopic[] = "/DriverStation/ControlWord";

namespace detail {
// Written only by robot_contact_poll() (host tests set them directly to stage a situation). The
// lock starts set: before the first poll the Robot's state is unknown, and the rule is that an
// unknown state holds the lock (the first poll lifts it for a Robot that is plainly not there).
inline bool g_locked = true;
inline RobotState g_state;
}  // namespace detail

// The Robot-contact lock is set: touch is off, nothing new starts.
inline bool locked() {
  return detail::g_locked;
}

// The gate for starting any contact with the Robot or Systemcore beyond what the protocol already owes.
inline bool may_contact_robot() {
  return !detail::g_locked;
}

// The Robot's state as the last poll decoded it (unknown before the first poll, and while NT4 is
// down). The System menu and the Enabled indicator read it.
inline const RobotState &state() {
  return detail::g_state;
}

// A Driver Station is attached and says so. Port 1740 is its one slot (ADR 0006).
constexpr bool driver_station_attached(const RobotState &robot) {
  return robot.known && robot.ds_attached;
}

// May the Board open a connection to port 1740 (the Systemcore control request)? Not while locked, and
// not while a Driver Station is attached: a connection would replace its. The System menu's rows
// refuse for the same reason through driver_station_attached().
inline bool may_use_port_1740() {
  return may_contact_robot() && !driver_station_attached(state());
}

}  // namespace robot_contact

// Subscribes to the ControlWord topic: a PERMANENT subscription, one of the five in
// nt4/nt4_subscriptions.h's budget (never released). The FMS page subscribes the same topic; the set
// is refcounted, so they share one slot. Call once at boot, after NT4 is initialized.
void robot_contact_init();

// Call every main-loop iteration; it re-derives at most every 250 ms (at once when the ControlWord
// changes or the connection changes). While NT4 is not connected the Robot is reported as unknown (a
// topic's last value survives a disconnect and is stale).
void robot_contact_poll();
