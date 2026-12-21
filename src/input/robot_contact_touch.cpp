#include "input/robot_contact_touch.h"

#include "robot_contact/robot_contact.h"
#include "lvgl.h"
#include "pages/page_manager.h"
#include "system_menu/system_menu.h"
#include "widgets/lv_robot_enabled_border.h"
#include "widgets/page_safe_area.h"

namespace {

// How often, while locked, the robot's state is looked at to decide whether to leave the menu and
// diagnostics: the same cadence the lock itself is re-evaluated at (robot_contact/robot_contact.cpp).
constexpr uint32_t kDiagnosticsCheckMs = 250;

// How often the border's pulse is stepped while locked.
constexpr uint32_t kPulseStepMs = 20;

bool s_blocked = false;
LVRobotEnabledBorder *s_border = nullptr;

void set_all_indevs_enabled(bool enabled) {
  for (lv_indev_t *indev = lv_indev_get_next(nullptr); indev != nullptr;
       indev = lv_indev_get_next(indev)) {
    if (!enabled) {
      // lv_indev_enable() leaves a press in flight as it is: a finger down when the lock engages
      // would otherwise keep its pressed object, and its release would never arrive.
      lv_indev_reset(indev, nullptr);
    }
    lv_indev_enable(indev, enabled);
  }
}

// Shows or hides the border (created on first use). A no-op when it is already so.
void show_border(bool show, uint32_t now_ms) {
  if (show && s_border == nullptr) {
    s_border = new LVRobotEnabledBorder(
        lv_layer_top(), lv_robot_enabled_border::corner_radius_for_bezel(kPageBezelClearancePx));
  }
  if (s_border != nullptr) {
    s_border->set_active(show, now_ms);
  }
}

// The edge into or out of the lock: rare, so it is kept out of the per-iteration path. The border
// is not shown here: it is only for a robot known to be enabled (see robot_contact_touch_poll()).
void apply_edge(bool locked, uint32_t now_ms) {
  s_blocked = locked;
  set_all_indevs_enabled(!locked);
  if (!locked) {
    show_border(false, now_ms);
  }
}

// The System menu and the diagnostics page are left by touch (a swipe, the X), which is now off. Once
// the robot is known to be enabled they would stay up for the whole match, so they are closed. Not
// for a robot that is merely not known yet (a reconnect's grace): that passes, and they are still
// there, so a person using the menu at a bench is not thrown out when NT4 connects.
void leave_touch_screens_for_an_enabled_robot(uint32_t now_ms) {
  // Plain statics, not PollRateLimiter objects: those cost 48 B of SRAM here (guard variables).
  static uint32_t s_checked_ms = 0;
  if (now_ms - s_checked_ms < kDiagnosticsCheckMs) {
    return;
  }
  s_checked_ms = now_ms;
  if (!robot_contact::state().enabled) {
    return;
  }
  if (system_menu_is_open()) {
    system_menu_close();
  }
  page_manager_leave_diagnostics();  // a no-op unless the diagnostics page is open
}

}  // namespace

void robot_contact_touch_poll(uint32_t now_ms) {
  const bool locked = robot_contact::locked();
  if (locked != s_blocked) {
    apply_edge(locked, now_ms);
  }
  if (!s_blocked) {
    return;  // the common case, every iteration: one compare
  }
  leave_touch_screens_for_an_enabled_robot(now_ms);
  // Touch is off whenever the lock holds, but the border says "the robot is enabled": it shows only
  // while a connected robot is known to be enabled, not on the splash after a drop, nor while the
  // robot's state is still unknown.
  show_border(robot_contact::state().enabled, now_ms);
  // The pulse is stepped, not smooth, so it needs a look every few ms, not every loop pass.
  static uint32_t s_pulsed_ms = 0;
  if (s_border != nullptr && now_ms - s_pulsed_ms >= kPulseStepMs) {
    s_pulsed_ms = now_ms;
    s_border->poll(now_ms);
  }
}

bool robot_contact_touch_blocked() {
  return s_blocked;
}

bool robot_contact_touch_border_shown() {
  return s_border != nullptr && s_border->active();
}
