#pragma once

// Test-only control surface for fake_nt4_real_table.cpp: networktables_ws.h
// served from the REAL topic table (src/nt4/nt4_topics.c) and the REAL
// refcounted subscription set, for test_scripted_drive. Only the lwIP transport
// is faked; every nt4_get_*() reads what the real binary-frame/announce
// processors stored. Never linked into the firmware.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The hand-driven clock behind tests/fakes/drive_clock/pico/time.h (C++ linkage, as there).
extern uint64_t g_drive_clock_us;

#ifdef __cplusplus
extern "C" {
#endif

// What nt4_is_connected()/nt4_status() report.
void drive_fake_set_connected(bool connected);

// Whether this board is the only one: the real client writes the common ActivePage only then
// (nt4_set_active_page()). True unless a test says otherwise.
void drive_fake_set_alone(bool alone);

// Distinct topic names in the (real) subscription set.
size_t drive_fake_subscription_count(void);
bool drive_fake_is_subscribed(const char *topic);

// How many subscribe calls were refused because the real set was full.
int drive_fake_subscribe_rejected_count(void);

#ifdef __cplusplus
}
#endif
