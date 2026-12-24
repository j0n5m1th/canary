#include "log_store/log_triggers.h"

#include "bootsel/bootsel_trigger_policy.h"
#include "debug_log.h"
#include "identity/device_identity.h"
#include "log_store/log_auto_capture.h"
#include "log_store/log_export.h"
#include "log_store/log_fetch.h"
#include "nt4/networktables_ws.h"
#include "release_build.h"
#include "robot_contact/robot_contact.h"
#include "systemcore_control/systemcore_control_client.h"
#include "uptime_ms.h"

namespace {

using log_fetch::Failure;
using log_fetch::Phase;

// After an FMS match: one bundle, saved by the board on its own (log_auto_capture.h).
log_store::AutoCapture s_auto;
bool s_auto_running = false;
uint32_t s_auto_checked_ms = 0;
constexpr uint32_t kCheckEveryMs = 250;

// The development-only trigger topics (see dev_trigger_poll()).
constexpr const char kDevLogSaveTopic[] = "/Canary/LogSave";
constexpr const char kDevLogExportTopic[] = "/Canary/LogExport";
constexpr const char kDevMatchTopic[] = "/Canary/DevMatch";

#if !CANARY_RELEASE
// One trigger topic and the common one that asks every board the same.
struct DevTrigger {
  nt4_topic_ref_t common_ref;
  nt4_topic_ref_t device_ref;
  bootsel_trigger::Policy common_policy;
  bootsel_trigger::Policy device_policy;
  // The policies answer for as long as a topic reads true; a press is the change to true, or a
  // topic left there would save again each time the last save ended.
  bool common_asked = false;
  bool device_asked = false;

  bool fired(const char *common_name, device_topic_t device_name, uint32_t t) {
    bool common = false;
    bool device = false;
    const bool have_common = nt4_get_bool_ref(&common_ref, common_name, &common);
    const bool have_device = nt4_get_bool_ref(&device_ref, device_topic(device_name), &device);
    // Both policies see every poll, whichever fires.
    const bool ask_common = common_policy.update(nt4_is_connected(), have_common, common, t);
    const bool ask_device = device_policy.update(nt4_is_connected(), have_device, device, t);
    const bool pressed = (ask_common && !common_asked) || (ask_device && !device_asked);
    common_asked = ask_common;
    device_asked = ask_device;
    return pressed;
  }
};
#endif

// Development builds only, like /Canary/BootselMode: /Canary/LogSave and /Canary/LogExport (booleans) press
// the System menu's two rows from a script, so the feature can be exercised on a board nobody is touching.
// The same names under /Canary/Devices/<id>/ ask one board only.
// A release image does not read them (it does not even subscribe to them).
void dev_trigger_poll(uint32_t t) {
#if !CANARY_RELEASE
  static bool s_subscribed = false;
  if (!s_subscribed) {
    s_subscribed = true;
    nt4_subscribe_permanent(kDevLogSaveTopic);
    nt4_subscribe_permanent(kDevLogExportTopic);
    nt4_subscribe_permanent(kDevMatchTopic);
    nt4_subscribe_permanent(device_topic(DEVICE_TOPIC_PREFIX));
  }
  static DevTrigger s_save;
  static DevTrigger s_export;
  if (s_save.fired(kDevLogSaveTopic, DEVICE_TOPIC_LOG_SAVE, t) && !log_fetch_running()) {
    log_fetch_clear();
    const Failure started = log_fetch_start();  // the reason is the call's own, not the getter's
    if (started != Failure::kOk) {
      debug_log_linef("[LogFetch] /Canary/LogSave refused: %s", log_fetch::failure_text(started));
    }
  }
  if (s_export.fired(kDevLogExportTopic, DEVICE_TOPIC_LOG_EXPORT, t) && !log_fetch_running()) {
    // Same gate as the System menu's row (src/system_menu/system_menu.cpp) and the remote BOOTSEL
    // trigger (src/bootsel/bootsel_trigger.cpp): export drops the board off the network, so it
    // must never start while the robot is enabled.
    if (!robot_contact::may_contact_robot()) {
      debug_log_linef("[LogFetch] /Canary/LogExport refused: the robot is enabled");
    } else if (!log_export_enter()) {
      // The gate just passed, so the only refusal log_export_enter() can report is its own:
      // the marker write (see log_export.h).
      debug_log_linef("[LogFetch] /Canary/LogExport refused: the marker could not be written");
    }
  }
#else
  (void)t;
#endif
}

}  // namespace

void log_triggers_poll() {
  const uint32_t t = uptime_ms();
  if (t - s_auto_checked_ms < kCheckEveryMs) {
    return;
  }
  s_auto_checked_ms = t;
  dev_trigger_poll(t);
  if (s_auto_running && !log_fetch_running()) {
    s_auto_running = false;
    s_auto.on_result(log_fetch_phase() == Phase::kDone, t);
  }
  robot_contact::RobotState robot = robot_contact::state();
#if !CANARY_RELEASE
  // Development builds only: /Canary/DevMatch (int) stands in for the robot's ControlWord so the after-match
  // save can be exercised without a field. 1 = an FMS match is running (enabled), 2 = FMS attached and
  // disabled (the match is over), 0 or absent = the real ControlWord.
  static nt4_topic_ref_t s_dev_match_ref;
  int64_t dev_match = 0;
  if (nt4_get_int_ref(&s_dev_match_ref, kDevMatchTopic, &dev_match) && dev_match > 0) {
    robot.known = true;
    robot.fms_attached = true;
    robot.enabled = dev_match == 1;
  }
#endif
  if (s_auto.update(robot.known, robot.enabled, robot.fms_attached, systemcore_control_available(),
                    log_fetch_running(), t)) {
    debug_log_linef("[LogFetch] match over: saving the support bundle");
    s_auto_running = true;
    log_fetch_clear();
    const Failure started = log_fetch_start();  // the reason is the call's own, not the getter's
    if (started != Failure::kOk) {
      // A fetch refused on the spot never runs: the auto-capture ends now, not one poll later.
      s_auto_running = false;
      s_auto.on_result(false, t);
      debug_log_linef("[LogFetch] after-match save refused: %s", log_fetch::failure_text(started));
    }
  }
}
