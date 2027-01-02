#include "app_loop_ui.h"

#include "canary_nt4/nt4_solo.h"
#include "uptime_ms.h"
#include "lvgl.h"

#include "boot_trace.h"

// This file's number in a release image's boot-trace codes (see boot_trace.h).
#define BOOT_TRACE_FILE_ID 5

#include "accent/accent_color_feed.h"
#include "board/board.h"
#include "bootsel/bootsel_trigger.h"
#include "camera/camera_pages.h"
#include "diagnostics/loop_profile.h"
#include "display_power/display_power_feed.h"
#include "robot_contact/robot_contact.h"
#include "input/gesture_router.h"
#include "input/robot_contact_touch.h"
#include "log_store/log_fetch.h"
#include "log_store/log_triggers.h"
#include "orientation/render_orientation_feed.h"
#include "pages/diagnostics_exit.h"
#include "pages/excluded_pages_feed.h"
#include "pages/page_loader.h"
#include "pages/page_manager.h"
#include "system_menu/system_menu.h"
#include "systemcore_control/systemcore_control_client.h"
#if CANARY_CAMERA_BENCH
#include "camera/camera_bench.h"
#endif

// The USB-Ethernet glue's candidate rotation, called every iteration. Declared here instead of
// through network/usb_netif.h because that header needs the lwIP headers, which no host build
// (including the behavior sim, which links a no-op seam) has.
void usb_netif_poll_rotation(void);

uint32_t app_loop_ui_step(uint32_t now_ms) {
  boot_trace_mark("loop: page_loader_poll");
  page_loader_poll(now_ms);
  camera_pages_poll();
  LOOP_PROFILE_MARK(kProfCustomPages);
  boot_trace_mark("loop: bootsel_poll");
  bootsel_trigger_poll();
  nt4_solo_poll(now_ms);
  LOOP_PROFILE_MARK(kProfBootsel);
  boot_trace_mark("loop: accent_poll");
  accent_color_feed_poll();
  render_orientation_feed_poll();
  excluded_pages_feed_poll();
  boot_trace_mark("loop: board_poll");

  // While the Robot-contact lock holds the touchscreen is off (ADR 0007): the edge handling and the
  // border's pulse, then the sampled gesture is dropped.
  robot_contact_touch_poll(now_ms);
  // Touch/IMU sampling (kNone on a board with neither); swipes are routed by
  // gesture_router_dispatch().
  const BoardGesture gesture = canary_board_poll();
  gesture_router_dispatch(robot_contact_touch_blocked() ? BoardGesture::kNone : gesture, now_ms);
  // The System menu (and the ring that fills toward it), the Systemcore request it may have
  // started, and the diagnostics page's X.
  systemcore_control_poll();
  log_triggers_poll();
  log_fetch_poll();
  system_menu_poll(now_ms);
  diagnostics_exit_poll();

  usb_netif_poll_rotation();

  LOOP_PROFILE_MARK(kProfBoardAndNav);
  boot_trace_mark("loop: page_manager_poll");
  page_manager_poll();
  LOOP_PROFILE_MARK(kProfPageManager);
#if CANARY_CAMERA_BENCH
  camera_bench_poll();
#endif

  // The Robot-contact lock and the Robot state come first: robot_contact_poll() derives both from
  // the ControlWord. Then the screen inputs (policy: display_power/display_power_policy.h): the feed
  // hands on the Robot state, turns a page change into activity that wakes the screen, and hands on
  // the camera view's held-on flag.
  robot_contact_poll();
  display_power_feed_poll();

  LOOP_PROFILE_MARK(kProfDisplayPower);
  boot_trace_mark("loop: lv_timer_handler");
  const uint32_t lvgl_start_ms = uptime_ms();
  lv_timer_handler();
  LOOP_PROFILE_MARK(kProfLvgl);
  return lvgl_start_ms;
}
