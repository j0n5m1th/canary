#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "robot_contact/robot_contact.h"
#include "drivers/common/touch_gesture.h"
#include "log_store/log_fetch_session.h"
#include "systemcore_control/systemcore_control_session.h"

// The pure logic of the System menu: what its rows are, when a robot action is available, how long a
// row must be held to confirm, and when the menu starts listening to touches. No LVGL, no NT4, no clock
// of its own (every time is passed in), so all of it is host-tested
// (tests/system_menu/test_system_menu_state.cpp). The LVGL presentation is system_menu/lv_system_menu.*,
// the glue that owns the one instance is system_menu/system_menu.*.
//
// One entry point for every system-wide action: a long press opens a scrolling list, and each action
// is confirmed by pressing and holding its own row. Backing out is always one step and never performs
// the action.

namespace system_menu {

enum class Item : uint8_t {
  kDiagnostics,
  kRestartRobotCode,
  kRebootSystemcore,
  kSaveLogs,
  kExportLogs,
  kUpdateFirmware,
};

constexpr size_t kItemCount = 6;

// A row acts on a tap (diagnostics: harmless) or only on a hold (everything that restarts something).
constexpr bool needs_hold(Item item) {
  return item != Item::kDiagnostics;
}

// A row that talks to the Systemcore (and so needs one answering, and a robot that is not running).
constexpr bool needs_systemcore(Item item) {
  return item == Item::kRestartRobotCode || item == Item::kRebootSystemcore ||
         item == Item::kSaveLogs;
}

// A row that must not run with FMS attached (it takes the robot away from the field). Saving logs is
// fine then: it only reads from a robot that is disabled, and that is exactly after a match.
constexpr bool blocked_by_fms(Item item) {
  return item == Item::kRestartRobotCode || item == Item::kRebootSystemcore;
}

// A row that opens the Driver Station's port 1740: its ONE slot on the Systemcore, so these stand
// down while a Driver Station is attached. Save logs is NOT one of them: it fetches over HTTP 4808,
// and the Driver Station has no support-bundle save to collide with. (Same set as blocked_by_fms,
// different reason: keep the predicates separate so widening either one is a decision, not an
// accident of the shared helper.)
constexpr bool uses_port_1740(Item item) {
  return item == Item::kRestartRobotCode || item == Item::kRebootSystemcore;
}

// The Driver Station refusal, in this ONE shape: both the drawn check in availability_reason
// below and the fire-time gate in src/system_menu/system_menu.cpp call it, so a row rendered
// enabled is never silently refused on its hold. "A Driver Station is attached" is the Robot-contact
// module's answer (robot_contact::driver_station_attached(), the same one the control client's
// robot_contact::may_use_port_1740() gives).
constexpr bool refuses_for_driver_station(Item item, const robot_contact::RobotState &robot) {
  return uses_port_1740(item) && robot_contact::driver_station_attached(robot);
}

// What the saved-logs rows need to know about the log store and the display.
struct Logs {
  bool store_enabled = true;  // the flash has a log region
  size_t saved = 1;           // records in it
  bool camera_open = false;   // a camera view owns core 1 and the panel
};

// ---- timing ---------------------------------------------------------------------------------------

// A finger on a hold row highlights the row at once. The fill starts after kFillStartMs of holding
// still, so a tap or the start of a scroll never flashes it, and the action commits at kConfirmMs.
constexpr uint32_t kFillStartMs = 250;
constexpr uint32_t kConfirmMs = 1500;
// Moving past this cancels a hold (the start of a scroll, a wandering finger).
constexpr int32_t kHoldSlopPx = kTapMaxMovementPx;
// The menu ignores touches until the finger that opened it has lifted and this long has passed since
// it opened (the Selectable picker's settle guard is the same 450 ms).
constexpr uint32_t kSettleMs = 450;
// With no touch for this long the menu closes (to the page it opened over, unchanged).
constexpr uint32_t kIdleCloseMs = 20000;
// How long "Requested" is shown before the menu closes, and a failure before the rows come back.
constexpr uint32_t kResultShowMs = 1500;
constexpr uint32_t kFailureShowMs = 3000;
// A tap on a hold row shows its hint in the warning color for this long.
constexpr uint32_t kHintFlashMs = 800;
// Between "Rebooting..." appearing and the board actually resetting into BOOTSEL (one frame).
constexpr uint32_t kBootselDelayMs = 200;

// ---- availability ---------------------------------------------------------------------------------

enum class Reason : uint8_t {
  kNone,
  kNotConnected,  // no Systemcore answering on port 1740
  kRobotEnabled,
  kFmsAttached,
  kDriverStationAttached,  // port 1740 is the Driver Station's: a connection from here would replace its
  kRobotStateUnclear,  // the Robot-contact lock is on without a known enabled robot (see robot_contact_lock.h)
  kNoLogRoom,    // this board's flash has no log region
  kNoSavedLogs,  // nothing to export yet
  kCameraOpen,   // a camera view is up
};

// Why a row cannot be used right now (kNone: it can).
//
//   - Diagnostics only shows a page: always available.
//   - While the board is contact-locked (the robot is enabled, or cannot yet be told apart from an
//     enabled one: robot_contact/robot_contact_lock.h) nothing that acts is available. That includes
//     Update firmware: the board dropping off the USB bus in the middle of a match is not something an
//     enabled robot should see.
//   - The robot actions need a Systemcore answering on port 1740 (a dev PC or a WPILib simulation has
//     nothing there; being NT4-connected is not enough), a robot that is not enabled, and no FMS.
//   - The two port-1740 rows (Restart Robot Code, Reboot Systemcore) are also refused while a Driver
//     Station is attached (the ControlWord says so): port 1740 is the Driver Station's channel with
//     ONE slot on the Systemcore, and a connection from here replaces the Driver Station's. The
//     Driver Station has the same two buttons.
//   - An UNKNOWN robot state (the ControlWord cannot be read: NT4 is down) does not block them unless
//     the Robot-contact lock holds. That is exactly when robot code has crashed or is not running, which is what
//     "Restart Robot Code" is for, and a robot with no program running cannot be enabled by it.
inline Reason availability_reason(Item item, bool systemcore_answering,
                                  const robot_contact::RobotState &robot, bool contact_locked,
                                  const Logs &logs = Logs()) {
  if (item == Item::kDiagnostics) {
    return Reason::kNone;
  }
  const bool robot_enabled = robot.known && robot.enabled;
  if (needs_systemcore(item)) {
    if (!systemcore_answering) {
      return Reason::kNotConnected;
    }
    if (blocked_by_fms(item) && robot.known && robot.fms_attached) {
      return Reason::kFmsAttached;
    }
  }
  if (item == Item::kSaveLogs || item == Item::kExportLogs) {
    if (!logs.store_enabled) {
      return Reason::kNoLogRoom;
    }
    if (item == Item::kExportLogs && logs.saved == 0) {
      return Reason::kNoSavedLogs;
    }
    if (item == Item::kSaveLogs && logs.camera_open) {
      return Reason::kCameraOpen;
    }
  }
  if (robot_enabled) {
    return Reason::kRobotEnabled;
  }
  if (refuses_for_driver_station(item, robot)) {
    return Reason::kDriverStationAttached;
  }
  return contact_locked ? Reason::kRobotStateUnclear : Reason::kNone;
}

inline const char *reason_text(Reason reason) {
  switch (reason) {
    case Reason::kNotConnected:
      return "Not connected to a Systemcore";
    case Reason::kRobotEnabled:
      return "Robot is enabled";
    case Reason::kFmsAttached:
      return "FMS is attached";
    case Reason::kDriverStationAttached:
      return "Use the Driver Station";
    case Reason::kRobotStateUnclear:
      return "Checking the robot's state";
    case Reason::kNoLogRoom:
      return "No room for logs on this board";
    case Reason::kNoSavedLogs:
      return "No saved logs yet";
    case Reason::kCameraOpen:
      return "Close the camera view first";
    case Reason::kNone:
      break;
  }
  return "";
}

// ---- texts ----------------------------------------------------------------------------------------

inline const char *item_label(Item item) {
  switch (item) {
    case Item::kDiagnostics:
      return "Diagnostics";
    case Item::kRestartRobotCode:
      return "Restart Robot Code";
    case Item::kRebootSystemcore:
      return "Reboot Systemcore";
    case Item::kSaveLogs:
      return "Save logs";
    case Item::kExportLogs:
      return "Export logs";
    case Item::kUpdateFirmware:
      return "Update firmware";
  }
  return "";
}

// The small line under the label while nothing is happening: how to use the row.
inline const char *item_hint(Item item) {
  switch (item) {
    case Item::kDiagnostics:
      return "";
    case Item::kRestartRobotCode:
      return "Hold to restart";
    case Item::kRebootSystemcore:
      return "Hold to reboot";
    case Item::kSaveLogs:
      return "Hold to save the logs";
    case Item::kExportLogs:
      return "Hold - becomes a USB drive";
    case Item::kUpdateFirmware:
      return "Hold - the board goes dark";
  }
  return "";
}

// The line under the label while the finger is held on the row, once the fill has started.
inline const char *item_holding_text(Item item) {
  switch (item) {
    case Item::kRestartRobotCode:
      return "Keep holding to restart";
    case Item::kRebootSystemcore:
      return "Keep holding to reboot";
    case Item::kSaveLogs:
      return "Keep holding to save";
    case Item::kExportLogs:
      return "Keep holding to export";
    case Item::kUpdateFirmware:
      return "Keep holding to flash";
    case Item::kDiagnostics:
      break;
  }
  return "";
}

// What the row says about a failed request.
inline const char *failure_text(systemcore_control::Failure failure) {
  using systemcore_control::Failure;
  switch (failure) {
    case Failure::kNoAddress:
      return "No Systemcore address yet";
    case Failure::kConnectFailed:
      return "Couldn't reach the Systemcore";
    case Failure::kWriteFailed:
      return "Couldn't send the request";
    case Failure::kTimedOut:
      return "The Systemcore didn't answer";
    case Failure::kAlreadyRunning:
      return "Another request is running";
    case Failure::kUnknownCommand:
      return "Unknown command";
    case Failure::kOk:
      break;
  }
  return "";
}

// ---- an action on its way ---------------------------------------------------------------------------

// The lines a row shows for a failure that is not a client's own.
constexpr const char *kTextRobotEnabled = "The robot is enabled";
constexpr const char *kTextBoardWriteFailed = "Couldn't write to the board";
constexpr const char *kTextSaveNotStarted = "Couldn't start";

// What the clients behind the rows say at this tick: the control client (restart / reboot) and the
// log fetch (save). The glue reads them; the defaults say "nothing finished".
struct ClientReport {
  systemcore_control::State control = systemcore_control::State::kConnecting;
  systemcore_control::Failure control_failure = systemcore_control::Failure::kOk;
  log_fetch::Phase fetch = log_fetch::Phase::kDownloading;
  log_fetch::Failure fetch_failure = log_fetch::Failure::kOk;
  uint32_t fetch_percent = 0;
};

// Whose finished result the action has just taken: the glue clears that client, so the next start
// begins from idle and a stale result is never read twice. The ONE signal for that, from a start that
// was refused on the spot and from a tick that saw the end.
enum class Taken : uint8_t { kNothing, kControl, kFetch };

// A reset that has had its frame on screen and is due now; the glue calls the choke point
// (bootsel_trigger_enter(), log_export_enter()), which re-checks the Robot-contact lock itself.
enum class Fire : uint8_t { kNothing, kBootsel, kExport };

struct Tick {
  Taken taken = Taken::kNothing;
  Fire fire = Fire::kNothing;
};

// What happens after a hold row commits, and how it ends. A Systemcore request is sent and its outcome
// shown ("Sending...", then "Requested", after which the menu closes; or why it failed, after which the
// rows come back); a support bundle is fetched ("Saving N%", then "Saved" or why not); or the board is
// about to reset into BOOTSEL or the export mode ("Rebooting..." / "Restarting..." for one frame, then the
// reset). The action owns its phase, its failure text and its expiry (one rule: a shown result goes
// after kResultShowMs, a failure after kFailureShowMs); the glue starts it, feeds tick() what the clients
// report, clears a client when told its result was taken, and acts on Fire. Pure, so the whole
// sequencing is host-tested (tests/system_menu/test_system_menu_state.cpp).
class PendingAction {
public:
  enum class Phase : uint8_t {
    kNone,
    kSending,    // the request is running
    kRequested,  // it went out; shown briefly, then the menu closes
    kFailed,     // it did not; shown briefly, then the rows come back
    kBootsel,    // the reset is a moment away
    kSaving,     // a support bundle is being fetched into the log store
    kSaved,      // it is saved; shown briefly
    kExporting,  // the reset into the mass-storage export mode is a moment away
  };

  // `started` is what the client's start call returned: anything but kOk is a refusal on the spot, which
  // ends the action as a failure right here and hands the client's result back as taken. The exception
  // is kAlreadyRunning: the request in flight belongs to someone else (a /Canary trigger), so this one
  // fails at once but that request's result is left alone, not taken and cleared.
  Taken start_request(Item item, uint32_t now_ms, systemcore_control::Failure started) {
    begin(Phase::kSending, item, now_ms);
    if (started == systemcore_control::Failure::kOk) {
      return Taken::kNothing;
    }
    fail(failure_text(started), now_ms);
    return started == systemcore_control::Failure::kAlreadyRunning ? Taken::kNothing
                                                                   : Taken::kControl;
  }

  Taken start_save(uint32_t now_ms, log_fetch::Failure started) {
    begin(Phase::kSaving, Item::kSaveLogs, now_ms);
    if (started == log_fetch::Failure::kOk) {
      return Taken::kNothing;
    }
    fail(log_fetch::failure_text(started), now_ms);
    return Taken::kFetch;
  }

  void start_bootsel(uint32_t now_ms) {
    begin(Phase::kBootsel, Item::kUpdateFirmware, now_ms);
  }

  void start_export(uint32_t now_ms) {
    begin(Phase::kExporting, Item::kExportLogs, now_ms);
  }

  // Every tick while anything is on its way.
  Tick tick(uint32_t now_ms, const ClientReport &report) {
    Tick out;
    switch (phase_) {
      case Phase::kSending:
        if (report.control == systemcore_control::State::kDone) {
          phase_ = Phase::kRequested;
          since_ms_ = now_ms;
          out.taken = Taken::kControl;
        } else if (report.control == systemcore_control::State::kFailed ||
                   report.control == systemcore_control::State::kIdle) {
          fail(failure_text(report.control_failure == systemcore_control::Failure::kOk
                                ? systemcore_control::Failure::kConnectFailed
                                : report.control_failure),
               now_ms);
          out.taken = Taken::kControl;
        }
        break;
      case Phase::kSaving:
        percent_ = report.fetch_percent;
        waiting_turn_ = report.fetch == log_fetch::Phase::kTurn;
        if (report.fetch == log_fetch::Phase::kDone) {
          phase_ = Phase::kSaved;
          since_ms_ = now_ms;
          out.taken = Taken::kFetch;
        } else if (report.fetch == log_fetch::Phase::kFailed ||
                   report.fetch == log_fetch::Phase::kIdle) {
          fail(report.fetch == log_fetch::Phase::kIdle
                   ? kTextSaveNotStarted
                   : log_fetch::failure_text(report.fetch_failure),
               now_ms);
          out.taken = Taken::kFetch;
        }
        break;
      case Phase::kSaved:
        if (now_ms - since_ms_ >= kResultShowMs) {
          phase_ = Phase::kNone;
        }
        break;
      case Phase::kFailed:
        if (now_ms - since_ms_ >= kFailureShowMs) {
          phase_ = Phase::kNone;
        }
        break;
      case Phase::kBootsel:
        if (now_ms - since_ms_ >= kBootselDelayMs) {
          out.fire = Fire::kBootsel;
        }
        break;
      case Phase::kExporting:
        if (now_ms - since_ms_ >= kBootselDelayMs) {
          out.fire = Fire::kExport;
        }
        break;
      case Phase::kRequested:
      case Phase::kNone:
        break;
    }
    return out;
  }

  // The choke point refused the reset Fire asked for (it returned false). The lock being on is its
  // refusal for BOOTSEL (the only way it fails) and the likelier one for an export; an export that
  // fails with the lock off could not write its marker. Only a reset phase has anything to refuse.
  void fire_refused(uint32_t now_ms, bool may_contact_robot) {
    if (phase_ != Phase::kBootsel && phase_ != Phase::kExporting) {
      return;
    }
    fail(phase_ == Phase::kExporting && may_contact_robot ? kTextBoardWriteFailed
                                                          : kTextRobotEnabled,
         now_ms);
  }

  // A result (a request that went out, or one that failed) that has been shown: it is over. The owner
  // calls this whenever the menu closes or opens, so the next time the menu opens it starts clean:
  // a finished "Requested" left in place would close the menu again at once, and a finished failure
  // would keep the other rows dimmed. A request still running, or the BOOTSEL reset, is not touched.
  void dismiss_result() {
    if (phase_ == Phase::kRequested || phase_ == Phase::kFailed || phase_ == Phase::kSaved) {
      phase_ = Phase::kNone;
    }
  }

  // The request went out and its result has been shown long enough: close the menu.
  bool close_due(uint32_t now_ms) const {
    return phase_ == Phase::kRequested && now_ms - since_ms_ >= kResultShowMs;
  }

  Phase phase() const {
    return phase_;
  }
  Item item() const {
    return item_;
  }
  // Something is on its way (no other hold row may start).
  bool active() const {
    return phase_ != Phase::kNone;
  }
  // The action row's fill stays full while the request runs, shows its result and the reset nears.
  bool busy() const {
    return active() && phase_ != Phase::kFailed;
  }
  // The action row's sub-line, or nullptr when it shows its usual one.
  const char *status() const {
    switch (phase_) {
      case Phase::kSending:
        return "Sending...";
      case Phase::kRequested:
        return "Requested";
      case Phase::kFailed:
        return failure_msg_;
      case Phase::kBootsel:
        return "Rebooting...";
      case Phase::kSaving:
        if (waiting_turn_) {  // another Canary is saving (log_store/log_turn.h)
          return "Waiting turn";
        }
        std::snprintf(text_, sizeof(text_), "Saving %u%%", static_cast<unsigned>(percent_));
        return text_;
      case Phase::kSaved:
        return "Saved";
      case Phase::kExporting:
        return "Restarting...";
      case Phase::kNone:
        break;
    }
    return nullptr;
  }

private:
  void begin(Phase phase, Item item, uint32_t now_ms) {
    phase_ = phase;
    item_ = item;
    since_ms_ = now_ms;
    percent_ = 0;
    waiting_turn_ = false;
    failure_msg_ = nullptr;
  }

  void fail(const char *message, uint32_t now_ms) {
    phase_ = Phase::kFailed;
    failure_msg_ = message;
    since_ms_ = now_ms;
  }

  Phase phase_ = Phase::kNone;
  Item item_ = Item::kRestartRobotCode;
  uint32_t since_ms_ = 0;
  const char *failure_msg_ = nullptr;  // the failed phase's line (static)
  uint32_t percent_ = 0;
  bool waiting_turn_ = false;
  mutable char text_[16] = {};
};

// ---- the hold on a row ------------------------------------------------------------------------------

// One finger held on one hold row. press() on touch-down, move() with each later sample, tick() with
// the clock, release() on lift; the fill and the commit come out of progress() and take_committed().
// Staged so the user always knows what they are pressing: highlighted at touch-down (pressed()), the
// fill starts at kFillStartMs of holding still, the action commits at kConfirmMs, a lift or a move
// past the slop cancels.
class HoldToConfirm {
public:
  enum class Phase : uint8_t {
    kIdle,
    kPressed,    // finger down, fill not started
    kFilling,    // fill running
    kCommitted,  // held to the end; the action was handed out
  };

  void press(uint32_t now_ms, int32_t x, int32_t y) {
    phase_ = Phase::kPressed;
    pressed_ms_ = now_ms;
    x_ = x;
    y_ = y;
    committed_taken_ = false;
    tapped_ = false;
  }

  // A later sample of the same finger.
  void move(int32_t x, int32_t y) {
    if (phase_ != Phase::kPressed && phase_ != Phase::kFilling) {
      return;
    }
    const int32_t dx = x > x_ ? x - x_ : x_ - x;
    const int32_t dy = y > y_ ? y - y_ : y_ - y;
    if (dx >= kHoldSlopPx || dy >= kHoldSlopPx) {
      cancel();
    }
  }

  void tick(uint32_t now_ms) {
    if (phase_ != Phase::kPressed && phase_ != Phase::kFilling) {
      return;
    }
    const uint32_t held = now_ms - pressed_ms_;
    if (held >= kConfirmMs) {
      phase_ = Phase::kCommitted;
    } else if (held >= kFillStartMs) {
      phase_ = Phase::kFilling;
    }
  }

  // The finger lifted. A hold that did not reach the end is cancelled; one released before the fill
  // started was a tap (tapped() says so once, so the row can show its hint).
  void release() {
    if (phase_ == Phase::kPressed) {
      tapped_ = true;
    }
    if (phase_ != Phase::kCommitted) {
      phase_ = Phase::kIdle;
    }
  }

  void cancel() {
    if (phase_ != Phase::kCommitted) {
      phase_ = Phase::kIdle;
    }
  }

  // Forget everything, a committed hold included (the row was disabled, or the menu starts over).
  void reset() {
    phase_ = Phase::kIdle;
    tapped_ = false;
    committed_taken_ = false;
  }

  Phase phase() const {
    return phase_;
  }

  // The row should show the touched look: from touch-down until the hold ends.
  bool pressed() const {
    return phase_ == Phase::kPressed || phase_ == Phase::kFilling || phase_ == Phase::kCommitted;
  }

  // The fill, 0..1000: 0 until kFillStartMs, then rising to 1000 at kConfirmMs.
  uint32_t progress_permille(uint32_t now_ms) const {
    if (phase_ == Phase::kCommitted) {
      return 1000;
    }
    if (phase_ != Phase::kFilling) {
      return 0;
    }
    const uint32_t held = now_ms - pressed_ms_;
    if (held <= kFillStartMs) {
      return 0;
    }
    if (held >= kConfirmMs) {
      return 1000;
    }
    return (held - kFillStartMs) * 1000 / (kConfirmMs - kFillStartMs);
  }

  // True once, when the hold reached the end.
  bool take_committed() {
    if (phase_ == Phase::kCommitted && !committed_taken_) {
      committed_taken_ = true;
      return true;
    }
    return false;
  }

  // True once after a release that came before the fill started.
  bool take_tapped() {
    const bool tapped = tapped_;
    tapped_ = false;
    return tapped;
  }

private:
  Phase phase_ = Phase::kIdle;
  uint32_t pressed_ms_ = 0;
  int32_t x_ = 0;
  int32_t y_ = 0;
  bool committed_taken_ = false;
  bool tapped_ = false;
};

// ---- the touch that opened the menu -----------------------------------------------------------------

// A long press opens the menu while the finger is still down, and where it lands is not under our
// control: the menu must not treat that finger (or one that follows it at once) as a touch on a row.
// It listens only after the opening finger has lifted AND kSettleMs have passed since it opened.
class OpeningTouchGuard {
public:
  void open(uint32_t now_ms) {
    opened_ms_ = now_ms;
    released_ = false;
  }

  // Feed it the finger state regularly (every tick of the menu's timer).
  void sample(bool finger_down) {
    if (!finger_down) {
      released_ = true;
    }
  }

  bool accepting(uint32_t now_ms) const {
    return released_ && now_ms - opened_ms_ >= kSettleMs;
  }

private:
  uint32_t opened_ms_ = 0;
  bool released_ = false;
};

// ---- the idle close ---------------------------------------------------------------------------------

class IdleClose {
public:
  void touch(uint32_t now_ms) {
    last_touch_ms_ = now_ms;
  }
  bool expired(uint32_t now_ms) const {
    return now_ms - last_touch_ms_ >= kIdleCloseMs;
  }

private:
  uint32_t last_touch_ms_ = 0;
};

}  // namespace system_menu
