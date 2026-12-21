#include "uptime_ms.h"
#include "system_menu/system_menu.h"

#include <cstdio>

#include "pico/time.h"

#include "board/board.h"
#include "bootsel/bootsel_trigger.h"
#include "debug_log.h"
#include "diagnostics/diagnostics.h"
#include "log_store/log_export.h"
#include "log_store/log_fetch.h"
#include "log_store/log_sink.h"
#include "robot_contact/robot_contact.h"
#include "input/hold_decision.h"
#include "input/robot_contact_touch.h"
#include "pages/page_manager.h"
#include "widgets/page_modal.h"
#include "system_menu/system_menu_state.h"
#include "systemcore_control/systemcore_control_client.h"
#include "widgets/lv_hold_ring.h"
#include "system_menu/lv_system_menu.h"

namespace {

using system_menu::Item;
using system_menu::kItemCount;

LVSystemMenu *s_menu = nullptr;
PageModalHold s_modal;  // the navigation gate, held while the menu is open
LVHoldRing *s_ring = nullptr;
// This press was found not to open the menu (hold_opens_menu_now()): no ring, and the
// router will find the same for the long press.
bool s_ring_blocked = false;

system_menu::PendingAction s_action;
uint32_t s_next_refresh_ms = 0;
constexpr uint32_t kRefreshPeriodMs = 100;

void ring_clear() {
  if (s_ring != nullptr) {
    delete s_ring;
    s_ring = nullptr;
  }
}

// The ring under a finger that has rested long enough to be noticed.
void ring_poll() {
  const BoardHold hold = canary_board_hold();
  if (!hold.active || robot_contact_touch_blocked()) {
    s_ring_blocked = false;
    ring_clear();
    return;
  }
  if (hold.held_ms < kHoldFeedbackStartMs || s_menu != nullptr || s_ring_blocked ||
      page_modal_is_open()) {
    return;
  }
  if (s_ring == nullptr) {
    // Decided once per press, by the same decision as the long press that follows.
    if (!hold_opens_menu_now()) {
      s_ring_blocked = true;
      return;
    }
    s_ring = new LVHoldRing(hold.x, hold.y);
    if (s_ring == nullptr) {
      return;
    }
  }
  s_ring->set_percent((hold.held_ms - kHoldFeedbackStartMs) * 100 /
                      (kLongPressMs - kHoldFeedbackStartMs));
}

// What each row says and whether it can be used, from the robot and the Systemcore right now.
void build_model(LVSystemMenuModel *model) {
  const robot_contact::RobotState robot = robot_contact::state();
  const bool answering = systemcore_control_available();
  system_menu::Logs logs;
  logs.store_enabled = log_sink_enabled();
  logs.saved = log_sink_count();
  logs.camera_open = page_manager_active_page_keeps_display_awake();
  static char saved_text[32];
  std::snprintf(saved_text, sizeof(saved_text), "%u saved - hold to export",
                static_cast<unsigned>(logs.saved));
  for (size_t i = 0; i < kItemCount; ++i) {
    const Item item = static_cast<Item>(i);
    LVSystemMenuRow &row = model->rows[i];
    const system_menu::Reason reason =
        system_menu::availability_reason(item, answering, robot, robot_contact::locked(), logs);
    row.enabled = reason == system_menu::Reason::kNone;
    row.status = reason == system_menu::Reason::kNone ? nullptr : system_menu::reason_text(reason);
    if (reason == system_menu::Reason::kNone && item == Item::kExportLogs) {
      row.status = saved_text;
    }
    row.busy = false;
    if (s_action.active() && system_menu::needs_hold(item)) {
      // One action at a time: the others rest until it has finished, and its row tells the story.
      row.enabled = false;
      row.status = nullptr;
      if (item == s_action.item()) {
        row.status = s_action.status();
        row.busy = s_action.busy();
      }
    }
  }
  static char firmware[64];
  char version[48];
  if (diagnostics_provide_firmware_version(version, sizeof(version))) {
    std::snprintf(firmware, sizeof(firmware), "Running firmware %.46s", version);
  } else {
    firmware[0] = '\0';
  }
  model->firmware = firmware;
  model->inset_px = PAGE_MANAGER_SAFE_AREA_INSET_PX;
}

// The action has taken a client's finished result: clear that client (the only place this happens).
void release(system_menu::Taken taken) {
  if (taken == system_menu::Taken::kControl) {
    systemcore_control_clear();
  } else if (taken == system_menu::Taken::kFetch) {
    log_fetch_clear();
  }
}

void on_item(void *, Item item) {
  // The robot may have been enabled since the row was last drawn (the menu refreshes every 100 ms): a
  // hold that commits on a disabled row does nothing. A display-side lock read like the availability
  // check above -- the choke points (bootsel_trigger_enter(), log_export_enter()) are the fire-time
  // check for the two resets, and the clients' own gates enforce contact for the Systemcore requests
  // and the saved-log fetch. The Driver Station check below is the one gate kept here.
  if (item != Item::kDiagnostics && robot_contact::locked()) {
    debug_log_linef("[SystemMenu] %s refused: the robot is enabled", system_menu::item_label(item));
    s_next_refresh_ms = 0;
    return;
  }
  // Same for a Driver Station that attached since the row was drawn: the robot actions use port 1740,
  // the Driver Station's own channel, and a connection from here would replace its.
  if (system_menu::uses_port_1740(item)) {
    const robot_contact::RobotState robot = robot_contact::state();
    if (system_menu::refuses_for_driver_station(item, robot)) {
      debug_log_linef("[SystemMenu] %s refused: a Driver Station is attached",
                      system_menu::item_label(item));
      s_next_refresh_ms = 0;
      return;
    }
  }
  switch (item) {
    case Item::kDiagnostics:
      system_menu_close();  // deletes the menu whose callback this is: nothing of it is touched again
      page_manager_show_diagnostics();
      return;
    case Item::kRestartRobotCode:
    case Item::kRebootSystemcore:
      // The start says on the spot whether it took the command (a refusal ends the action right
      // here); a failure that arrives later is the poll's to report.
      release(s_action.start_request(
          item, uptime_ms(),
          systemcore_control_request(item == Item::kRestartRobotCode
                                         ? systemcore_control::Command::kRestartRobotCode
                                         : systemcore_control::Command::kReboot)));
      break;
    case Item::kSaveLogs:
      log_fetch_clear();
      // A fetch already running is reported, not silently joined.
      release(s_action.start_save(uptime_ms(), log_fetch_start()));
      break;
    case Item::kExportLogs:
      s_action.start_export(uptime_ms());
      break;
    case Item::kUpdateFirmware:
      s_action.start_bootsel(uptime_ms());
      break;
  }
  debug_log_linef("[SystemMenu] %s confirmed", system_menu::item_label(item));
  s_next_refresh_ms = 0;  // show the new state at once
  if (s_menu != nullptr) {
    LVSystemMenuModel model;
    build_model(&model);
    s_menu->update(model);
  }
}

void on_close(void *) {
  system_menu_close();
}

}  // namespace

void system_menu_open() {
  if (s_menu != nullptr) {
    return;
  }
  ring_clear();
  s_ring_blocked = false;
  s_action.dismiss_result();  // never reopen onto the last request's finished result
  log_sink_refresh();         // a card inserted since boot (a no-op while one is mounted)
  LVSystemMenuModel model;
  build_model(&model);
  const LVSystemMenuListener listener = {on_item, on_close, nullptr};
  s_menu = new LVSystemMenu(listener, model);
  if (s_menu == nullptr) {
    return;  // the LVGL pool is exhausted: no menu rather than a half-built one
  }
  s_modal.acquire();
  debug_log_linef("[SystemMenu] opened");
}

void system_menu_close() {
  if (s_menu == nullptr) {
    return;
  }
  LVSystemMenu *menu = s_menu;
  s_menu = nullptr;  // before the delete: nothing can reach a half-dead menu
  delete menu;
  s_modal.release();
  s_action.dismiss_result();  // its result was shown (or the menu was closed over it): start clean
  debug_log_linef("[SystemMenu] closed");
}

bool system_menu_is_open() {
  return s_menu != nullptr;
}

bool system_menu_try_consume_gesture(BoardGesture gesture) {
  if (s_menu != nullptr && gesture == BoardGesture::kSwipeRight) {
    system_menu_close();
    return true;
  }
  return false;
}

void system_menu_poll(uint32_t now_ms) {
  ring_poll();
  if (s_menu == nullptr && !s_action.active()) {
    return;
  }
  if (static_cast<int32_t>(now_ms - s_next_refresh_ms) < 0) {
    return;
  }
  s_next_refresh_ms = now_ms + kRefreshPeriodMs;

  system_menu::ClientReport report;
  report.control = systemcore_control_state();
  report.control_failure = systemcore_control_failure();
  report.fetch = log_fetch_phase();
  report.fetch_failure = log_fetch_failure();
  report.fetch_percent = log_fetch_percent();
  const system_menu::Tick tick = s_action.tick(now_ms, report);
  release(tick.taken);
  // The robot may have been enabled during the "Restarting..." frame: the choke points
  // (bootsel_trigger_enter(), log_export_enter()) refuse then, and the action says why.
  const bool refused = (tick.fire == system_menu::Fire::kBootsel && !bootsel_trigger_enter()) ||
                       (tick.fire == system_menu::Fire::kExport && !log_export_enter());
  if (refused) {
    s_action.fire_refused(now_ms, robot_contact::may_contact_robot());
  }
  if (s_menu == nullptr) {
    return;
  }
  if (s_action.close_due(now_ms) || (!s_action.active() && s_menu->idle_expired())) {
    system_menu_close();
    return;
  }
  LVSystemMenuModel model;
  build_model(&model);
  s_menu->update(model);
}
