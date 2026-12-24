#pragma once

// The NT4 topic a controlling app writes true to in order to remotely
// reboot this board into USB BOOTSEL mode (see bootsel_trigger.cpp,
// which subscribes to it, and docs/nt4-api.md's "Remote BOOTSEL entry"
// section). Input only: this client does not publish it. A true value left
// behind by whatever set it (a retained publish, a dashboard checkbox left
// on, a trigger script that crashed before un-publishing) is ignored when
// it is already there as a connection opens (see bootsel_trigger_policy.h),
// so it can't send the very next boot straight back into BOOTSEL.
// This Board's /Canary/Devices/<id>/BootselMode asks it alone.
#define NT4_BOOTSEL_MODE_TOPIC "/Canary/BootselMode"

// Lets a controlling NT4 client remotely reboot this board into the
// RP2350's USB BOOTSEL mode (the ROM mass-storage UF2 bootloader), so
// firmware iteration doesn't require physically holding the BOOTSEL
// button -- see docs/nt4-api.md's entry for NT4_BOOTSEL_MODE_TOPIC for the
// full wire contract, including the reboot-loop caveat, and
// scripts/trigger-bootsel.py for the client side.
//
// This is unrelated to the earlier in-firmware USB reset attempt
// documented in the canary-scripts skill ("BOOTSEL entry is manual
// only"): that attempt added a new vendor USB interface so a *running*
// board could be reset over the same already-enumerated USB connection,
// and got stuck on Windows caching the RNDIS driver binding to the old
// descriptor set. reset_usb_boot() sidesteps that entirely -- it drops
// straight into the ROM bootloader, which re-enumerates from scratch
// with the RP2350's own stock USB mass-storage descriptor (different
// VID/PID than this firmware's RNDIS device), so there's no cached
// binding to collide with.

#include "nt4/networktables_ws.h"

// Subscribes to NT4_BOOTSEL_MODE_TOPIC. Call once at startup, after
// nt4_start() -- a permanent subscription
// (see nt4_subscriptions.h's NT4_MAX_SUBSCRIPTIONS comment for the budget
// this reserves). Nothing on the board publishes this topic: it is read only,
// and a `true` already present when a connection opens is ignored (see
// bootsel_trigger_policy.h).
void bootsel_trigger_init();

// Reboots the board into USB BOOTSEL mode. Never returns on success
// (reset_usb_boot() drops straight into the ROM bootloader). Disarms the hang
// watchdog first so BOOTSEL mode is not reset out of a few seconds later.
//
// The single reboot path shared by both triggers: the NT4 topic
// (bootsel_trigger_poll, below) and the System menu's Update firmware row,
// held to the end (src/system_menu/system_menu.cpp). Returns false, without
// rebooting, when the Robot-contact lock (robot_contact/robot_contact.h)
// refuses: a board the robot is running must not drop off USB under it.
// Callers gate too; this is the choke point that makes forgetting one there
// fail safe.
bool bootsel_trigger_enter();

// Call once per main-loop iteration, after nt4_poll(). If
// NT4_BOOTSEL_MODE_TOPIC reads true (and was not already true when the
// connection opened) and the Robot-contact lock allows it, reboots into
// BOOTSEL mode right here -- reset_usb_boot() never returns, so the rest of
// that main loop iteration (and everything after it) simply never runs that
// one time. A true that arrives while the gate refuses waits: the poll fires
// when the lock lifts, if the request is still standing.
void bootsel_trigger_poll();
