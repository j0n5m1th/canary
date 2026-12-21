#pragma once

#include "systemcore_control/systemcore_control_session.h"

// lwIP raw-TCP transport for the Systemcore control requests (restart robot code, reboot) on TCP port
// 1740: a separate one-shot connection per request, and the ONLY thing in this firmware that opens one.
// Port 1740 is the Driver Station's channel and the Systemcore keeps one slot for it, so a connection
// from here replaces a real Driver Station's. That is why a request is made only on an explicit, held
// confirmation, and why the System menu refuses it while a Driver Station is attached
// (system_menu_state.h). The protocol and the timing are the pure, host-tested
// systemcore_control_session.h; this socket glue is tested against a fake lwIP in
// tests/netglue/test_systemcore_control_client.cpp.
//
// Flash-resident (a request is a once-in-a-while, touch-driven event).

// Whether a real Systemcore is there: its diagnostics hub (port 6810, the same host) is connected. A dev
// PC or a WPILib simulation has no hub, so the actions are unavailable; being NT4-connected is not
// enough. Nothing is sent to port 1740 to find out.
bool systemcore_control_available();

// Starts one request against the Systemcore this board's NT4 client is connected to. kOk once the request
// is on its way; otherwise the reason it was refused on the spot, returned by the call itself rather than
// left for the getter: not a Command this client can frame, a request already running, none known yet,
// one of the backstops (the robot enabled, a Driver Station attached), or no pcb. The immediate reasons
// are recorded as a failed exchange too, so the menu's poll reports them like any other; a failure that
// arrives while the exchange runs is what systemcore_control_failure() is for.
systemcore_control::Failure systemcore_control_request(systemcore_control::Command command);

// Once per main-loop iteration; one branch while idle.
void systemcore_control_poll();

systemcore_control::State systemcore_control_state();
// The failure of the last exchange, for the menu's poll of a running request; kOk when there is none.
systemcore_control::Failure systemcore_control_failure();

// Forgets a finished result (the menu calls it once it has shown it).
void systemcore_control_clear();
