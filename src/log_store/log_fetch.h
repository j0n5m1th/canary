#pragma once

#include <cstdint>

#include "log_store/log_fetch_session.h"

// lwIP raw-TCP transport that fetches the Systemcore's support bundle into the log store: a generate
// request, status polls, then one streamed download written straight to flash as it arrives. The protocol
// and timing are the pure, host-tested log_fetch_session.h; this glue is tested against a fake lwIP in
// tests/netglue/test_log_fetch.cpp. Flash-resident cold code (a fetch is a touch-driven or once-a-match event).

// Starts a fetch against the Systemcore the Alerts client is pointed at. kOk once it is running;
// otherwise the reason it cannot start, returned by the call itself: no address, one already running, a
// camera view up, the robot enabled or the store off. It first waits for this Canary's turn
// (log_turn.h, Phase::kTurn), so a service that does not answer shows up as a later failure. log_fetch_failure() keeps reporting the failure of a fetch that ran and ended, for the menu's
// poll of the running one (with log_fetch_phase()/percent()).
log_fetch::Failure log_fetch_start();

// Whether what is on screen must not be disturbed by a fetch (the live camera page draws outside
// LVGL). page_manager knows that; log_store must not reach into pages/. Registered once at boot by
// boot_ui_and_clients() (src/boot_sequence.cpp); with no probe registered the camera is never busy.
void log_fetch_set_camera_busy_probe(bool (*probe)(void));

// Once per main-loop iteration; one branch while idle.
void log_fetch_poll();

log_fetch::Phase log_fetch_phase();
// The failure of the last fetch, for the menu's poll; kOk when there is none.
log_fetch::Failure log_fetch_failure();
bool log_fetch_running();
uint32_t log_fetch_percent();

// Forgets a finished result (the menu or log_triggers.cpp calls it once it has taken it).
void log_fetch_clear();
