#pragma once

// The simulated board for the behavioral tests (tests/behavior/test_user_flows.cpp): everything
// between a fingertip and a page, running on the host.
//
// REAL: the FT3168 touch driver (src/drivers/amoled164/ft3168_touch.cpp: its LVGL pointer indev, its
// gesture tracker and its fault handling), the gesture router (src/input/gesture_router.cpp: the same
// function src/main.cpp calls), the System menu, the diagnostics page's exit, the page manager, every
// built-in page and widget on a real LVGL display, the page loader and camera discovery, the NT4
// announce / binary-frame decoders and the topic table, and the alerts table.
//
// FAKE: the I2C bus under the touch driver (a register file holding one finger), the lwIP transport
// (tests/fakes/fake_nt4_real_table.cpp), the panel (a flush that does nothing) and the Systemcore
// control client.
//
// TIME. Nothing here reads a wall clock. The only clock is g_drive_clock_us, which moves only when a
// test runs the board: run_ms() advances it one millisecond per main-loop iteration (the LVGL tick,
// every poll-rate limiter, the touch tracker and the page transition all read it). So a test is
// deterministic and takes no real time however long it pretends to wait, and a slow CI machine
// cannot make a 700 ms long press take 900 ms. The flip side: a test that wants to wait for something
// asks for it with run_until() (a bounded wait on a condition) rather than guessing a sleep, and a
// number that is a TIME REQUIREMENT of the product (the long press fires at 700 ms) is asserted at
// its boundary on purpose.
//
// ONE WORLD PER PROCESS. The page manager, the menu and the topic table keep file-scope state, as in
// the firmware, so a test case boots the world once and each case runs in its own process (the
// CTest entry runs them one by one: tests/behavior/run_cases.cmake).

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "board/board_info.h"
#include "lvgl.h"

namespace sim {

constexpr int32_t kWidth = canary_board_info().default_width;
constexpr int32_t kHeight = canary_board_info().default_height;

// Boots the board: LVGL, the display, the touch driver, the page manager showing the Connecting
// splash, the page loader and camera discovery. Not connected to any NT4 server yet.
void boot();

// ---- time -------------------------------------------------------------------------------------

// Runs `ms` main-loop iterations, one millisecond each, in the firmware's order.
void run_ms(uint32_t ms);

// Runs one millisecond at a time until `done()` is true; returns whether it became true within
// `max_ms` (the clock has moved by however long it took, see now_ms()).
bool run_until(const std::function<bool()> &done, uint32_t max_ms);

// Milliseconds since the board booted on the simulated clock.
uint32_t now_ms();

// How many frames LVGL has rendered and handed to the (fake) panel so far.
uint32_t frames_flushed();

// ---- the robot / NT4 side -----------------------------------------------------------------------

// The NT4 session comes up (the Systemcore answering) and the connection is declared connected.
void connect();
void disconnect();

// The robot program (or another NT4 client) writes /Canary/ActivePage (every board).
void robot_selects_page(const char *key);

// The robot program publishes /Canary/ExcludedPages (at most 15 names).
void robot_excludes_pages(const std::vector<std::string> &keys);

// The robot publishes a custom page: announces /Canary/Pages/<key> and sends the JSON document.
void robot_publishes_page(const char *key, const std::string &json);

// The robot program publishes /DriverStation/ControlWord with this 64-bit word (an enabled robot with a
// Driver Station attached is robot_state's kEnabled | kDs bits: 1 << 58 and 1 << 61).
void robot_publishes_control_word(uint64_t word);

// A CameraServer camera comes up: announces /CameraPublisher/<name>/streams with one mjpg: entry.
void robot_publishes_camera(const char *name);

// The Alerts channel reports `count` active alerts (alerts_table).
void set_active_alerts(int count);

// ---- what is on screen ----------------------------------------------------------------------

const char *active_page();     // page_manager_active_page_key()
std::string requested_page();  // the page request in force: every page change goes through it

// The first label anywhere on the screen or the top layer whose text is exactly `text` (nullptr if
// none). Tests find what to touch by what the user reads, not by internal state.
lv_obj_t *find_label(const char *text);
bool on_screen(const char *text);

// The center of an object in display coordinates.
void center_of(lv_obj_t *obj, int32_t *x, int32_t *y);

// A hash of what the panel is showing: the last frame LVGL rendered. Two screens that look different
// hash differently, so a test can assert that a page change was DRAWN, not just that the page manager
// says so. Call render() first: LVGL redraws on its own 33 ms refresh timer, a moment after the page
// manager has changed page.
uint32_t screen_hash();
// Runs the board 1.7 s: LVGL draws what is pending and the page indicator (shown 1.5 s after a page
// change) fades out.
void render();

// Whether any page-transition animation is still running.
bool animating();

// Lets the page on screen finish: runs until the active page is the one asked for and its slide
// has ended (or `max_ms` passes).
bool settle(uint32_t max_ms = 1000);

// ---- the finger -----------------------------------------------------------------------------------

enum class Swipe { kLeft, kRight, kUp, kDown };

// Finger down at (x, y), held `hold_ms`, then up. A tap is a short hold.
void tap(int32_t x, int32_t y, uint32_t hold_ms = 80);

// A deliberate swipe across the middle of the screen: the finger moves `distance_px` in `dir` over
// `duration_ms` in 10 ms steps (the touch controller's read period), then lifts. The default is a
// firm drag, comfortably past the gesture thresholds.
void swipe(Swipe dir, int32_t distance_px = 140, uint32_t duration_ms = 200);

// The same from a chosen starting point.
void swipe_from(int32_t x, int32_t y, Swipe dir, int32_t distance_px = 140,
                uint32_t duration_ms = 200);

// Finger down and then still, for `hold_ms`, WITHOUT lifting (the long press arms while it is down).
void press_and_hold(int32_t x, int32_t y, uint32_t hold_ms);
void lift();

}  // namespace sim
