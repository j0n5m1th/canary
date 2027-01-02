#pragma once

// Accent color: a hex string like "#ff6600", read by accent_color_feed.
#define NT4_ACCENT_COLOR_TOPIC "/Canary/AccentColor"

// Feeds the theme the accent color value from NT4's /Canary/AccentColor
// topic. The topic value is a hex string like "#ff6600" (valid) or anything
// else (defaults to the built-in green). The pure parsing is in
// widgets/accent_color.h; this file is only the NT4 plumbing, in the same
// shape as display_power_feed.{h,cpp}.
//
// Flash-resident glue (not in ld/default_text_excludes.incl): it runs a few
// times a second at most.

// Subscribes to the AccentColor topic and this board's own prefix, whose AccentColor overrides it
// (canary_nt4/device_setting.h). Both are PERMANENT subscriptions in nt4/nt4_subscriptions.h's
// budget
// (never released). Call once at boot, after NT4 is initialized.
void accent_color_feed_init();

// Call every main-loop iteration; it reads only when a value changes
// (using nt4_value_generation_ref()) and passes the color to the theme.
void accent_color_feed_poll();

// Test-only: restores the feed's state for re-running tests.
void accent_color_feed_reset_for_test();
