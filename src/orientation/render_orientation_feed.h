#pragma once

// Render orientation override: "dynamic" | "landscape" | "portrait" |
// "landscape-flipped" | "portrait-flipped", read by render_orientation_feed.
#define NT4_RENDER_ORIENTATION_TOPIC "/Canary/RenderOrientation"

// Feeds the board the render orientation from NT4's /Canary/RenderOrientation
// topic ("dynamic" | "landscape" | "portrait" | "landscape-flipped" |
// "portrait-flipped"; anything else, or no value, is "dynamic"). The pure
// parsing is in drivers/common/render_orientation.h; this file is only the NT4
// plumbing, in the same shape as accent/accent_color_feed.{h,cpp}.
//
// The value is deliberately NOT guarded on the connection: like the accent
// color, the last value stays in effect across a disconnect, so the screen
// does not turn when the robot reboots.
//
// Flash-resident glue (not in ld/default_text_excludes.incl): it reads only
// when the value changes.

// Subscribes to the common topic and takes a reference on this board's own prefix, whose
// RenderOrientation overrides it (canary_nt4/device_setting.h). Call once at boot, after NT4 is
// initialized.
void render_orientation_feed_init();

// Call every main-loop iteration; it reads only when a value changes (using
// nt4_value_generation_ref()) and tells the board only when the resolved
// orientation changes.
void render_orientation_feed_poll();

// Test-only: restores the feed's state for re-running tests.
void render_orientation_feed_reset_for_test();
