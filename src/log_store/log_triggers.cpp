#include "log_store/log_triggers.h"

#include "bootsel/bootsel_trigger_policy.h"
#include "debug_log.h"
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

// Development builds only, like /Canary/BootselMode: /Canary/LogSave and /Canary/LogExport (booleans) press
// the System menu's two rows from a script, so the feature can be exercised on a board nobody is touching.
// A release image does not read them (it does not even subscribe to the /Canary/ prefix).
void dev_trigger_poll(uint32_t t) {
#if !CANARY_RELEASE
  static nt4_topic_ref_t s_save_ref;
  static nt4_topic_ref_t s_export_ref;
  static bootsel_trigger::Policy s_save_policy;
  static bootsel_trigger::Policy s_export_policy;
  bool value = false;
  bool have = nt4_get_bool_ref(&s_save_ref, kDevLogSaveTopic, &value);
  if (s_save_policy.update(nt4_is_connected(), have, value, t) && !log_fetch_running()) {
    log_fetch_clear();
    const Failure started = log_fetch_start();  // the reason is the call's own, not the getter's
    if (started != Failure::kOk) {
      debug_log_linef("[LogFetch] /Canary/LogSave refused: %s", log_fetch::failure_text(started));
    }
  }
  have = nt4_get_bool_ref(&s_export_ref, kDevLogExportTopic, &value);
  if (s_export_policy.update(nt4_is_connected(), have, value, t) && !log_fetch_running()) {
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
