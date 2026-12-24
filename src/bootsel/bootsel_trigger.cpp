#include "uptime_ms.h"
#include "bootsel_trigger.h"

#include "bootsel_trigger_policy.h"
#include "identity/device_identity.h"
#include "robot_contact/robot_contact.h"
#include "release_build.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/time.h"

// The network trigger (/Canary/BootselMode, or /Canary/Devices/<id>/BootselMode for one board) is a
// developer feature and has no authentication, so any NT4 client could otherwise take a deployed
// board dark. A release build (CANARY_RELEASE) does not read the topic at all; the on-screen
// long-press confirmation (bootsel_trigger_enter) is unaffected.
void bootsel_trigger_init() {
#if !CANARY_RELEASE
  // The common topic reboots every board; this board's own, only it
  nt4_subscribe_permanent(NT4_BOOTSEL_MODE_TOPIC);
  nt4_subscribe_permanent(device_topic(DEVICE_TOPIC_PREFIX));
#endif
}

// Reboots the board into USB BOOTSEL mode. Never returns on success.
//
// Disarms the hang watchdog (src/boot_trace.h) before handing control to
// the ROM bootloader. Nothing in BOOTSEL mode feeds it, so leaving it
// armed would reset the board out of BOOTSEL a few seconds later --
// repeatedly, and right in the middle of whatever flash write was in
// progress.
//
// Called from two places: the NT4 topic path (bootsel_trigger_poll, below)
// and the System menu's Update firmware row, held to the end (src/system_menu/
// system_menu.cpp). Both share this one reboot path, and the robot-contact
// gate here is its choke point: whoever adds a third trigger inherits it.
bool bootsel_trigger_enter() {
  // A board the robot is running must not vanish off USB under it; returning
  // false leaves the caller's UI to report the refusal.
  if (!robot_contact::may_contact_robot()) {
    return false;
  }
  watchdog_disable();
  reset_usb_boot(0, 0);
}

void bootsel_trigger_poll() {
#if !CANARY_RELEASE
  // Read every main-loop iteration, so through cached topic references
  // rather than a by-name lookup each time (see nt4_topic_ref_t).
  static nt4_topic_ref_t s_common_ref;
  static nt4_topic_ref_t s_device_ref;
  static bootsel_trigger::Policy s_common_policy;
  static bootsel_trigger::Policy s_device_policy;
  // Each policy always sees its value (its stale-true guard must follow the connection), but the
  // board dropping off the USB bus under an enabled robot is what the Robot-contact lock is there to
  // prevent: the reboot waits for the lock to lift (a request still standing then is honored).
  const uint32_t now = uptime_ms();
  bool common = false;
  bool device = false;
  const bool have_common = nt4_get_bool_ref(&s_common_ref, NT4_BOOTSEL_MODE_TOPIC, &common);
  const bool have_device =
      nt4_get_bool_ref(&s_device_ref, device_topic(DEVICE_TOPIC_BOOTSEL_MODE), &device);
  const bool ask_common = s_common_policy.update(nt4_is_connected(), have_common, common, now);
  const bool ask_device = s_device_policy.update(nt4_is_connected(), have_device, device, now);
  if (!(ask_common || ask_device) || !robot_contact::may_contact_robot()) {
    return;
  }
  bootsel_trigger_enter();
#endif
}
