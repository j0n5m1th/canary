#pragma once

// Shared LVGL styles for Canary's palette -- see docs/internals/style-guide.md for
// the reasoning behind each role.
//
// These are real LVGL "styles" (lv_style_t, attached via
// lv_obj_add_style()), not per-object local style properties: one style
// object is shared across every widget that uses it, so the whole
// dashboard's look stays in sync from one place -- change a color here
// and every widget using that style picks it up automatically, with
// nothing else to hunt down or keep in sync by hand.
//
// Each style is built lazily on first use (via build_styles()), so
// there's no separate "call this once at startup" step to remember --
// just call the accessor function and add the style it returns.

#include "lvgl.h"
#include "accent_color.h"

namespace lv_theme_canary {

// Plain POD struct holding all shared theme styles, built once by
// build_styles(): no per-style guard variables or per-call initialization.
struct Styles {
  lv_style_t screen;
  lv_style_t key;
  lv_style_t value;
  lv_style_t value_true;
  lv_style_t value_false;
  lv_style_t value_warning;
  lv_style_t selected;
  lv_style_t flash;
  lv_style_t unconfirmed;
  lv_style_t accent_dark_fill;
  lv_style_t selected_border;
  lv_style_t flash_border;
  lv_style_t accent_fill;
  lv_style_t divider_fill;
  lv_style_t warning_fill;
  lv_style_t danger_fill;
  lv_style_t text_secondary;
  lv_style_t bar_track;
  lv_style_t knob;
  lv_style_t arc_track;
  lv_style_t accent_arc;
  lv_style_t card;
  lv_style_t led;
};

// Global styles struct and flag
extern Styles g_styles;
extern bool g_styles_built;

// Build all styles once on first use
void build_styles();

// Lazy-initialize on first call to any accessor
inline Styles &styles() {
  if (!g_styles_built)
    build_styles();
  return g_styles;
}

// ----------------------------------------------------------------------
// Raw palette. Prefer the shared styles below when styling an lv_obj;
// these exist for the rarer case of needing a bare color value.
// Accent colors read from shared mutable state (can be customized via NT4).
// ----------------------------------------------------------------------

// Shared accent color state: base and its derived lighter/darker variants.
struct AccentState {
  uint32_t base;
  uint32_t dark;
  uint32_t light;
  uint32_t generation = 0;  // Incremented each time apply_accent() or set_accent() is called
};

// Get the mutable accent state; initializes to the defaults on first call.
inline AccentState &accent_state() {
  static AccentState s = {accent_color::kDefaultBase, accent_color::kDefaultDark,
                          accent_color::kDefaultLight};
  return s;
}

inline lv_color_t background() {
  return lv_color_hex(0x1b1b1d);
}
inline lv_color_t surface() {
  return lv_color_hex(0x242526);
}
inline lv_color_t text_primary() {
  return lv_color_hex(0xe3e3e3);
}
inline lv_color_t text_secondary() {
  return lv_color_hex(0x999999);
}
inline lv_color_t accent() {
  return lv_color_hex(accent_state().base);
}
inline lv_color_t accent_dark() {
  return lv_color_hex(accent_state().dark);
}
inline lv_color_t accent_light() {
  return lv_color_hex(accent_state().light);
}
inline lv_color_t danger() {
  return lv_color_hex(0xfa383e);
}
// Fixed "true / healthy" green for boolean states. Deliberately NOT the accent:
// the accent is customizable (and defaults to yellow), so a true value must not
// follow it -- otherwise true and the accent look the same.
inline lv_color_t success() {
  return lv_color_hex(0x22c55e);
}
inline lv_color_t warning() {
  return lv_color_hex(0xffba00);
}
inline lv_color_t info() {
  return lv_color_hex(0x54c7ec);
}
inline lv_color_t divider() {
  return lv_color_hex(0x444950);
}

// Typography. The theme's text size roles, centralized so a font change is one
// edit: "normal text" (Montserrat 20, key_style's size), "prominent text"
// (Montserrat 24, value_style's size), and "small text" (Montserrat 16) for
// supporting copy.
inline const lv_font_t *font_normal() {
  return &lv_font_montserrat_20;
}
inline const lv_font_t *font_prominent() {
  return &lv_font_montserrat_24;
}
inline const lv_font_t *font_small() {
  return &lv_font_montserrat_16;
}

// Set the accent color and its derived variants.
// If rgb equals kDefaultBase, restores the exact default dark/light constants;
// otherwise derives them with darker()/lighter().
inline void set_accent(uint32_t rgb) {
  auto &state = accent_state();
  state.base = rgb;
  if (rgb == accent_color::kDefaultBase) {
    state.dark = accent_color::kDefaultDark;
    state.light = accent_color::kDefaultLight;
  } else {
    state.dark = accent_color::darker(rgb);
    state.light = accent_color::lighter(rgb);
  }
  state.generation++;
}

// Check if the accent is currently at its default value.
inline bool accent_is_default() {
  return accent_state().base == accent_color::kDefaultBase;
}

// Get the current generation counter. Widgets whose color cannot be a style
// (an lv_led's color, a color resolved from a value) compare generation()
// with the value they last applied and re-resolve when it moved.
inline uint32_t generation() {
  return accent_state().generation;
}

// Not part of the site's palette itself -- reuses text_secondary() for
// "this exists but isn't the point," the same relationship it has to
// text_primary() for text. Named separately so call sites read as
// "the pending/no-data color" rather than an unexplained reuse of a
// text color on a non-text element.
inline lv_color_t pending() {
  return text_secondary();
}

// FRC alliance colors, for LVField's robot-square outline (see
// widgets/lv_field.h) -- not derived from an NT4-published hex string like
// NT4ColorView, so they're named constants here rather than a raw
// lv_color_hex() call at each site. alliance_red() intentionally reuses
// danger()'s exact value: the same 0xfa383e red already used ad hoc for
// "Alliance" swatches elsewhere (see tools/lv_preview/main.cpp), not a
// second constant that happens to share a number. alliance_blue() has no
// existing theme role to double up on, so it's its own value -- also
// already used ad hoc the same way (0x3d7dfa, tools/lv_preview/main.cpp's
// "page_match" scene).
inline lv_color_t alliance_red() {
  return danger();
}
inline lv_color_t alliance_blue() {
  return lv_color_hex(0x3d7dfa);
}

// ----------------------------------------------------------------------
// Shared styles. Attach with lv_obj_add_style(obj, &style, selector).
// ----------------------------------------------------------------------

// Screen/root background.
inline lv_style_t &screen_style() {
  return styles().screen;
}

// LVKeyValue's key label: metadata describing the value, not the point
// of the row -- the quieter of the theme's two text tones. Montserrat 20
// ("normal text" -- see lv_conf.h) rather than the LVGL default
// (Montserrat 14): at this panel's ~326 PPI (matching a modern Apple
// Watch/Wear OS display almost exactly -- see docs/internals/style-guide.md's
// "Typography" section), 14px text renders as ~1.1mm, well under every
// wearable HIG's body-text floor. Every widget shares this one style
// object, so this single change resizes every label on the dashboard.
//
// Bumped a second time, from Montserrat 16, after on-device testing on
// the real AMOLED164: 16/20 was a real improvement over the original
// 14px default but still read smaller than it needed to on hardware, and
// there was still row-height budget to spend on the AMOLED164's roomier
// pages -- see docs/internals/style-guide.md's "Typography" section for the
// updated physical-size numbers. Getting here also required reflowing
// the two row-dense pages that didn't have headroom to spare at this
// size (diagnostics, Swerve's Pose/Speeds rows) -- see
// pages/page_registry.cpp's kDiagnosticsWidgets/kSwerveWidgets.
inline lv_style_t &key_style() {
  return styles().key;
}

// LVKeyValue's value label, default/neutral state (string, int, double).
// Montserrat 24 ("prominent text") -- one size class up from
// key_style()'s label text, matching the label/value size relationship
// watchOS and Wear OS type scales use (the data itself reads larger than
// its caption). See key_style()'s comment for the PPI reasoning and the
// on-device-testing history behind this size.
inline lv_style_t &value_style() {
  return styles().value;
}

// Overlaid on top of value_style() when a boolean value is true/false --
// the site's one signature accent for "good/active", its error red for
// "off/inactive". These layer on top of (rather than replace)
// value_style(), so removing one falls back to the plain value_style()
// look instead of an unstyled label.
inline lv_style_t &value_true_style() {
  return styles().value_true;
}

// The selected option state: selectable picker row, button group button when selected.
// bg_color accent_dark(), bg_opa LV_OPA_COVER, text_color text_primary().
// NOTE: No border_color set here (kept only for accent_dark_fill_style() and
// the button group's dedicated border styles); the selectable's rows draw a bottom
// border from its own local row style and the button group handles borders separately.
inline lv_style_t &selected_style() {
  return styles().selected;
}

// The ~120 ms tap flash on a selectable or button group.
// bg_color accent(), bg_opa LV_OPA_COVER, text_color background().
// NOTE: No border_color set here; the selectable and button group handle borders
// separately as with selected_style().
inline lv_style_t &flash_style() {
  return styles().flash;
}

// The unconfirmed state: our own choice sent but not yet confirmed by the server.
// bg_color surface(), bg_opa LV_OPA_COVER, text_color warning().
inline lv_style_t &unconfirmed_style() {
  return styles().unconfirmed;
}

// The command button running state background only.
// bg_color accent_dark(), bg_opa LV_OPA_COVER.
inline lv_style_t &accent_dark_fill_style() {
  return styles().accent_dark_fill;
}

// The button group's selected button border color only (the full selected look is
// from selected_style() layered with this border).
inline lv_style_t &selected_border_style() {
  return styles().selected_border;
}

// The button group's flashed button border color only (the full flash look is
// from flash_style() layered with this border).
inline lv_style_t &flash_border_style() {
  return styles().flash_border;
}

// Accent-colored fill (background): bg_color accent(), bg_opa LV_OPA_COVER.
// Used for indicators, bars, and other elements that change color with the accent.
// Accent-dependent; updated by refresh_accent_styles().
inline lv_style_t &accent_fill_style() {
  return styles().accent_fill;
}

// Divider-colored fill (background): bg_color divider(), bg_opa LV_OPA_COVER.
// Used for inactive/background states of indicators.
inline lv_style_t &divider_fill_style() {
  return styles().divider_fill;
}

// Warning-colored fill (background): bg_color warning(), bg_opa LV_OPA_COVER.
// Used for warning threshold indicators.
inline lv_style_t &warning_fill_style() {
  return styles().warning_fill;
}

// Danger-colored fill (background): bg_color danger(), bg_opa LV_OPA_COVER.
// Used for danger threshold indicators.
inline lv_style_t &danger_fill_style() {
  return styles().danger_fill;
}

// Refresh the text color of value_true_style() and all accent-dependent role
// styles when the accent color changes. Called by apply_accent() to update
// every accent-dependent style in one place.
inline lv_color_t text_on_accent_dark() {
  return accent_color::is_light(accent_state().dark) ? background() : text_primary();
}

inline void refresh_accent_styles() {
  lv_style_set_text_color(&value_true_style(), accent());
  lv_style_set_bg_color(&selected_style(), accent_dark());
  lv_style_set_text_color(&selected_style(), text_on_accent_dark());
  lv_style_set_bg_color(&flash_style(), accent());
  lv_style_set_text_color(&flash_style(), background());
  lv_style_set_bg_color(&accent_dark_fill_style(), accent_dark());
  lv_style_set_text_color(&accent_dark_fill_style(), text_on_accent_dark());
  lv_style_set_border_color(&selected_border_style(), accent_dark());
  lv_style_set_border_color(&flash_border_style(), accent());
  lv_style_set_bg_color(&accent_fill_style(), accent());
  lv_style_set_arc_color(&styles().accent_arc, accent());
}

// Apply a new accent color and refresh all accent-dependent styles in one place.
// A widget never copies a theme color onto its own object; it attaches a theme
// style (with a state selector if the look depends on state) and apply_accent()
// updates every accent-dependent style in one place, then reports the change to
// LVGL so objects using these styles are marked dirty and re-rendered.
inline void apply_accent(uint32_t rgb) {
  set_accent(rgb);
  refresh_accent_styles();
  lv_obj_report_style_change(NULL);
}

inline lv_style_t &value_false_style() {
  return styles().value_false;
}

// Text secondary color for "metadata" text (quiet, supporting role).
// Constant color, never changes with accent.
inline lv_style_t &text_secondary_style() {
  return styles().text_secondary;
}

// A third overlay alongside value_true_style()/value_false_style(), for a
// value with a "caution" state in between two others rather than a plain
// true/false split -- e.g. LVMatchTime's "match time is getting short but
// not critical yet" band. Same layering contract: attach on top of
// value_style(), remove it (rather than swap in a fourth style) to fall
// back to the plain neutral look.
inline lv_style_t &value_warning_style() {
  return styles().value_warning;
}

// The "empty"/background portion of an lv_bar (LV_PART_MAIN) -- a flat
// divider-colored track behind whatever's filled in over it via a direct
// lv_obj_set_style_bg_color(..., LV_PART_INDICATOR) call (the same
// direct-setter pattern led_style() pairs with lv_led_set_color(): a
// style object for what never changes, a direct call for what does,
// since the indicator's color here depends on the widget's current
// value/thresholds, not just its identity). Used by LVBarGauge.
inline lv_style_t &bar_track_style() {
  return styles().bar_track;
}

// The grab handle of an lv_slider (LV_PART_KNOB) and the thumb of an lv_switch: a
// flat text_primary-colored fill that stands out against both the divider track and
// the accent fill. Constant (never changes with the accent). Used by LVBarGauge in its
// interactive (slider) mode and by LVToggleSwitch.
inline lv_style_t &knob_style() {
  return styles().knob;
}

// The "empty"/background arc of an lv_arc (LV_PART_MAIN) -- divider-
// colored, same role as bar_track_style() but for lv_arc's arc_color/
// arc_width style properties instead of a bar's bg_color. Used by
// LVRadialGauge.
inline lv_style_t &arc_track_style() {
  return styles().arc_track;
}

// The accent-colored indicator arc of an lv_spinner / lv_arc (LV_PART_INDICATOR), used by the
// "Connecting" splash's spinner. Same width as arc_track_style() so the two line up.
inline lv_style_t &accent_arc_style() {
  return styles().accent_arc;
}

// A raised panel background, wrapping every Tier 1 widget (LVBarGauge,
// LVRadialGauge, LVMatchTime, LVColorView) in the same surface-colored
// card -- the site's "surface" role (navbar/sidebar panels) repurposed
// here for "a distinct, self-contained element," giving this whole
// batch of widgets a consistent look and a clear visual boundary versus
// the plain (unboxed) rows LVKeyValue/LVBooleanBox still use.
inline lv_style_t &card_style() {
  return styles().card;
}

// A flat, square lv_led: lv_led's own draw logic only recolors whatever
// shape/border/shadow/gradient its style describes (see lv_led.c), so
// the "glowing ball" look of LVGL's default LED theme -- circular
// radius, a border, an outer glow, a two-tone gradient -- has to be
// removed here rather than through lv_led's own API, which only ever
// sets colors. Used by any LED-style indicator that should render as a
// solid, sharp-edged square instead.
inline lv_style_t &led_style() {
  return styles().led;
}

}  // namespace lv_theme_canary
