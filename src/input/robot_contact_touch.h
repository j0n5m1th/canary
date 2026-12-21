#pragma once

#include <cstdint>

// What the Robot-contact lock does to the touchscreen (ADR 0007): while the robot is enabled, or
// cannot be told apart from enabled, the board ignores touch entirely, so nobody touching the board
// beside an enabled robot can act on it. Called once per main-loop iteration, before the board is
// polled for a gesture.
//
//  - On the edge into the lock: resets and disables every LVGL input device (widget taps).
//  - On the edge out: re-enables input and hides the border.
//  - While locked and the robot is known to be enabled (so NT4 is connected): shows the pulsing accent
//    border (widgets/lv_robot_enabled_border.h). Not while the robot is merely unknown (the grace
//    after connecting) or NT4 is down (the splash): touch is off then, but the border claims more.
//  - While locked, once the robot is known to be enabled: closes the System menu and leaves the
//    diagnostics page (both are left by touch).
//  - While locked, every iteration: steps the border's pulse (every few ms).
//
// Gestures (swipe, long press) come from the board driver, not LVGL: app_loop_ui_step() drops them
// while robot_contact_touch_blocked(). Page changes over NT4 are not touch and still work.
void robot_contact_touch_poll(uint32_t now_ms);

// True while touch input is being ignored.
bool robot_contact_touch_blocked();

// True while the pulsing border is up (for tests).
bool robot_contact_touch_border_shown();
