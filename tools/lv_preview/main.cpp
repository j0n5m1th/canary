// Headless LVGL preview: builds the same dashboard layout src/main.cpp
// creates on the real display, renders one frame into an in-memory
// RGB565 buffer instead of driving real SPI/GPIO, and dumps that buffer
// to a BMP file -- so widget layout/text/color changes can be checked on
// this machine without flashing the RP2350.
//
// This is a dev tool, not part of the firmware or the test suite: see
// scripts/render-preview.py to build and run it.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "lvgl.h"

#include "bmp_writer.h"
#include "board/board_info.h"
#include "lv_bar_gauge.h"
#include "lv_boolean_box.h"
#include "widgets/lv_can_status.h"
#include "widgets/lv_page_indicator.h"
#include "system_menu/lv_system_menu.h"
#include "lv_color_view.h"
#include "lv_field.h"
#include "lv_key_value.h"
#include "lv_match_time.h"
#include "lv_radial_gauge.h"
#include "lv_safe_area_calibration.h"
#include "lv_theme_canary.h"
#include "robot_contact/robot_contact.h"

namespace {

// Matches the Waveshare panel's landscape resolution (its physical panel
// is 172x320 portrait; src/main.cpp renders it rotated 90 degrees). This
// tool renders directly at that already-landscape logical resolution --
// there's no physical panel to rotate into here.
constexpr int32_t kScreenWidth = 320;
constexpr int32_t kScreenHeight = 172;

// Only used by the "tier1_widgets" scene (see render_tier1_widgets()
// below) -- a review gallery of every widget added in the Tier 1
// rollout, not a claim about what fits on one real on-device page at
// once, so it's taller than the real panel rather than trying to cram
// a dozen widget instances into 172px.
constexpr int32_t kGalleryWidth = 320;
// Tall enough to fit every widget in the gallery without the bottom rows
// (currently the Color View swatches) clipping off the canvas, including
// the 3x3/4x4 Radial Gauge examples.
constexpr int32_t kGalleryHeight = 760;

// The recommended custom-page canvas (see docs/nt4-api.md's "Standard widget
// sizes") -- used by the "page_*" sample-page scenes below so they
// render exactly the grid a real custom page built this way would get
// from page_manager.cpp's activate(), not an approximation of it.
constexpr int32_t kPageGridCols = 8;
constexpr int32_t kPageGridRows = 4;

// Builds an 8x4 LV_LAYOUT_GRID on screen, identical in spirit to
// page_manager.cpp's activate() (one LV_GRID_FR(1) track per column/row)
// -- so a widget placed here with its standard col/row span lands
// exactly where it would on the real device.
void init_page_grid(lv_obj_t *screen) {
  static int32_t cols[kPageGridCols + 1];
  static int32_t rows[kPageGridRows + 1];
  for (int32_t i = 0; i < kPageGridCols; ++i) {
    cols[i] = LV_GRID_FR(1);
  }
  cols[kPageGridCols] = LV_GRID_TEMPLATE_LAST;
  for (int32_t i = 0; i < kPageGridRows; ++i) {
    rows[i] = LV_GRID_FR(1);
  }
  rows[kPageGridRows] = LV_GRID_TEMPLATE_LAST;

  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);
  lv_obj_set_grid_dsc_array(screen, cols, rows);
  lv_obj_set_layout(screen, LV_LAYOUT_GRID);

  // Matches page_manager.cpp's activate() exactly -- see its own
  // comment for why these particular values.
  lv_obj_set_style_pad_all(screen, 3, 0);
  lv_obj_set_style_pad_row(screen, 2, 0);
  lv_obj_set_style_pad_column(screen, 4, 0);
}

// Places obj at (col, row) spanning (col_span, row_span), matching
// page_manager.cpp: every widget root fills its complete grid cell.
void place(lv_obj_t *obj, int32_t col, int32_t row, int32_t col_span, int32_t row_span) {
  lv_obj_set_grid_cell(obj, LV_GRID_ALIGN_STRETCH, col, col_span, LV_GRID_ALIGN_STRETCH, row,
                       row_span);
}

// DEBUG-ONLY overlay for the "page_*" sample scenes: draws a 1px line
// at each column/row track boundary directly into the rendered pixel
// buffer, in a color (bright magenta) that never appears anywhere in
// the real theme -- so it always reads as "this is a measurement aid,
// not part of the UI" rather than being mistaken for an actual on-
// device line. Approximates each track as an equal share of the
// screen (matching every "page_*" scene's LV_GRID_FR(1)-per-track
// setup); real LVGL FR-track rounding may differ from this by a pixel
// or two at some boundaries, which doesn't matter for a visual guide.
// Never drawn by the real firmware -- this only ever runs here, in the
// host-only preview tool.
constexpr uint16_t kGridLineColor = 0xF81F;  // RGB565 magenta (255, 0, 255)

void draw_grid_overlay(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                       int32_t cols, int32_t rows) {
  for (int32_t c = 0; c <= cols; ++c) {
    const int32_t x = static_cast<int32_t>(static_cast<int64_t>(c) * width / cols);
    const int32_t clamped_x = x < width ? x : width - 1;
    for (int32_t y = 0; y < height; ++y) {
      framebuffer[static_cast<size_t>(y) * static_cast<size_t>(width) +
                  static_cast<size_t>(clamped_x)] = kGridLineColor;
    }
  }
  for (int32_t r = 0; r <= rows; ++r) {
    const int32_t y = static_cast<int32_t>(static_cast<int64_t>(r) * height / rows);
    const int32_t clamped_y = y < height ? y : height - 1;
    for (int32_t x = 0; x < width; ++x) {
      framebuffer[static_cast<size_t>(clamped_y) * static_cast<size_t>(width) +
                  static_cast<size_t>(x)] = kGridLineColor;
    }
  }
}

// FULL render mode with a single persistent buffer means LVGL draws
// directly into whatever buffer lv_display_set_buffers() was given --
// there's nothing left to copy here, just acknowledge the flush.
void flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *pixel_data) {
  (void)area;
  (void)pixel_data;
  lv_display_flush_ready(display);
}

uint32_t tick_cb() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count());
}

lv_display_t *make_display(int32_t width, int32_t height, std::vector<uint16_t> &framebuffer) {
  framebuffer.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);

  lv_display_t *display = lv_display_create(width, height);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, framebuffer.data(), nullptr,
                         static_cast<uint32_t>(framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);
  return display;
}

// ------------------------------------------------------------------------
// Scene: "dashboard" -- mirrors src/main.cpp's dashboard, one grid
// column, one row per LVKeyValue, populated with representative sample
// values. The original (and default) preview scene.
// ------------------------------------------------------------------------

lv_display_t *render_dashboard(std::vector<uint16_t> &framebuffer) {
  lv_display_t *display = make_display(kScreenWidth, kScreenHeight, framebuffer);

  static int32_t dashboard_columns[] = {LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};

  static int32_t dashboard_rows[] = {LV_GRID_FR(1), LV_GRID_FR(1),        LV_GRID_FR(1),
                                     LV_GRID_FR(1), LV_GRID_FR(1),        LV_GRID_FR(1),
                                     LV_GRID_FR(1), LV_GRID_FR(1),        LV_GRID_FR(1),
                                     LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};

  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);
  lv_obj_set_grid_dsc_array(screen, dashboard_columns, dashboard_rows);
  lv_obj_set_layout(screen, LV_LAYOUT_GRID);
  // Matches page_manager.cpp's activate() exactly.
  lv_obj_set_style_pad_all(screen, 3, 0);
  lv_obj_set_style_pad_row(screen, 2, 0);
  lv_obj_set_style_pad_column(screen, 4, 0);

  static LVKeyValue usb_ip(screen, "RP USB IP", "172.27.0.2");
  static LVKeyValue nt_status(screen, "NT4 Status", "Connected");
  static LVKeyValue nt_diagnostics(screen, "NT4 Diagnostics", "F12 T4 B8 A3 V5 U0 E0 R111");
  static LVKeyValue network_diag(screen, "Network", "systemcore-usb0 locked (#1)");
  static LVKeyValue alliance(screen, "IsRedAlliance", true);
  static LVKeyValue station_number(screen, "StationNumber", 2.0);
  static LVKeyValue game_data(screen, "Game Data", "REKIL");

  // Elastic-style Boolean Box (lv_led), demonstrated in both states side
  // by side with the LVKeyValue text-based boolean row above.
  static LVBooleanBox has_target(screen, "Has Target", true);
  static LVBooleanBox has_target_false(screen, "Has Target", false);

  // NT4BooleanBox itself can't run here (its poll()/subscribe calls need
  // the real NT4 client, which needs lwIP -- unavailable on host), so
  // this approximates its "no data yet" look by painting a plain
  // LVBooleanBox's LED with the same pending() color it uses internally.
  static LVBooleanBox alliance_pending(screen, "IsRedAlliance", false);
  lv_led_set_color(alliance_pending.led(), lv_theme_canary::pending());

  lv_obj_t *rows[] = {usb_ip.object(),          nt_status.object(),        nt_diagnostics.object(),
                      network_diag.object(),    alliance.object(),         station_number.object(),
                      game_data.object(),       alliance_pending.object(), has_target.object(),
                      has_target_false.object()};

  for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
    // Matches page_manager.cpp's activate(): stretch to fill the cell's
    // full column width rather than left-anchoring at natural size, so
    // each row's card_style() background doesn't leave a gap before the
    // next column boundary.
    lv_obj_set_grid_cell(rows[i], LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_CENTER,
                         static_cast<int32_t>(i), 1);
  }

  return display;
}

// ------------------------------------------------------------------------
// Scene: "tier1_widgets" -- a review gallery of every widget added in
// the Tier 1 rollout (LVBarGauge, LVRadialGauge, LVMatchTime,
// LVColorView), each shown in more than one state so the threshold
// coloring is actually visible, not just one static frame per widget.
// Only the LVGL-only classes run here (same limitation as the
// "dashboard" scene above) -- their NT4-bound wrappers need a live NT4
// client, unavailable on host.
// ------------------------------------------------------------------------

lv_display_t *render_tier1_widgets(std::vector<uint16_t> &framebuffer) {
  lv_display_t *display = make_display(kGalleryWidth, kGalleryHeight, framebuffer);

  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_all(screen, 8, 0);
  lv_obj_set_style_pad_row(screen, 12, 0);
  lv_obj_set_style_pad_column(screen, 12, 0);

  // LVBarGauge's header/bar are sized LV_PCT(100) of its own root_ (see
  // lv_bar_gauge.cpp) -- that only resolves to something real once
  // something else stretches root_ to a concrete width first (a real
  // page's grid cell, via page_manager.cpp's activate()). This gallery
  // has no grid at all (plain LV_FLEX_FLOW_ROW_WRAP), so every instance
  // below gets an explicit width for the same reason page_manager.cpp
  // would otherwise provide one -- without it, LV_PCT(100) of an
  // unresolved LV_SIZE_CONTENT root_ computes against zero and the whole
  // card collapses to a sliver.
  constexpr int32_t kBarGaugeGalleryWidth = 240;

  // Voltage View: same widget/range/thresholds NT4VoltageView configures
  // (see nt4_voltage_view.cpp), shown at a healthy and a low-battery
  // value to demonstrate the good/danger threshold coloring.
  static LVBarGauge voltage_good(screen, "Battery", 6.0, 13.0, 2);
  voltage_good.set_thresholds(11.5, 10.0);
  voltage_good.set_value(12.6);
  lv_obj_set_width(voltage_good.object(), kBarGaugeGalleryWidth);

  static LVBarGauge voltage_low(screen, "Battery", 6.0, 13.0, 2);
  voltage_low.set_thresholds(11.5, 10.0);
  voltage_low.set_value(9.4);
  lv_obj_set_width(voltage_low.object(), kBarGaugeGalleryWidth);

  // Number Bar: a generic bar, no threshold coloring.
  static LVBarGauge distance_bar(screen, "Distance (m)", 0.0, 5.0, 2);
  distance_bar.set_value(2.3);
  lv_obj_set_width(distance_bar.object(), kBarGaugeGalleryWidth);

  // Radial Gauge: two different ranges (a heading and an arm angle) to
  // show the range isn't fixed like Voltage View's, at the default 2x2
  // span.
  static LVRadialGauge heading_gauge(screen, "Heading", 0.0, 360.0, 0);
  heading_gauge.set_value(135.0);

  static LVRadialGauge arm_gauge(screen, "Arm Angle", 0.0, 180.0, 0);
  arm_gauge.set_value(42.0);

  // Radial Gauge at its other two supported spans (3x3, 4x4) -- the arc
  // itself actually grows at each size (see
  // lv_radial_gauge::arc_diameter_for_span()), not just the surrounding
  // card.
  static LVRadialGauge elevator_gauge(screen, "Elevator (in)", 0.0, 50.0, 1, /*span=*/3);
  elevator_gauge.set_value(23.4);

  static LVRadialGauge shooter_gauge(screen, "Shooter (RPM)", 0.0, 6000.0, 0, /*span=*/4);
  shooter_gauge.set_value(3200.0);

  // Match Time: all three threshold bands.
  static LVMatchTime match_normal(screen, "Match Time");
  match_normal.set_seconds_remaining(95.0);

  static LVMatchTime match_warning(screen, "Match Time");
  match_warning.set_seconds_remaining(22.0);

  static LVMatchTime match_critical(screen, "Match Time");
  match_critical.set_seconds_remaining(8.0);

  // Color View: an arbitrary hex color (Single Color View) plus the
  // fixed four-state palette (Multi Color View) -- see
  // lv_color_view_format.h's palette_slot_for_state(). Same reasoning as
  // kBarGaugeGalleryWidth above: LVColorView's key label now uses
  // flex-grow to fill whatever space is left after its LED slot (see
  // lv_color_view.cpp), which -- same as LV_PCT(100) -- needs a real
  // stretched width to grow into, not this gallery's unstretched
  // LV_SIZE_CONTENT default (without it, flex-grow has zero free space
  // to distribute and the label renders at zero width, invisible).
  constexpr int32_t kColorViewGalleryWidth = 130;

  static LVColorView color_hex(screen, "Alliance");
  color_hex.set_color(lv_theme_canary::alliance_red());
  lv_obj_set_width(color_hex.object(), kColorViewGalleryWidth);

  static LVColorView color_state0(screen, "State 0");
  color_state0.set_color(lv_theme_canary::accent());
  lv_obj_set_width(color_state0.object(), kColorViewGalleryWidth);

  static LVColorView color_state1(screen, "State 1");
  color_state1.set_color(lv_theme_canary::warning());
  lv_obj_set_width(color_state1.object(), kColorViewGalleryWidth);

  static LVColorView color_state2(screen, "State 2");
  color_state2.set_color(lv_theme_canary::danger());
  lv_obj_set_width(color_state2.object(), kColorViewGalleryWidth);

  static LVColorView color_state3(screen, "State 3");
  color_state3.set_color(lv_theme_canary::info());
  lv_obj_set_width(color_state3.object(), kColorViewGalleryWidth);

  return display;
}

// ------------------------------------------------------------------------
// Scene: "page_drivetrain" -- a sample custom page mixing pose2d, a
// radial gauge, a voltage view, a boolean, a color view, and a plain
// numeric row, all placed by their standard col/row span on the
// recommended 8x4 grid. Rendered at the real 320x172 panel size (not
// the taller gallery canvas above), since the point of this scene is to
// show what actually fits on one real page.
// ------------------------------------------------------------------------

lv_display_t *render_page_drivetrain(std::vector<uint16_t> &framebuffer) {
  lv_display_t *display = make_display(kScreenWidth, kScreenHeight, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  init_page_grid(screen);

  // Pose2d -- NT4Pose2d's own text format (a labeled "x:... y:..." line,
  // then "rot:...°" below it), right-justified via
  // kKeyLeftValueRightMultiline (same placement as the numeric/string
  // rows below, minus their single-line truncation -- see NT4Pose2d's
  // own constructor comment), fixed 4x1.
  static LVKeyValue pose(screen, "Pose", "");
  pose.set_layout(LVKeyValue::Layout::kKeyLeftValueRightMultiline);
  pose.set_value("x:2.14 y:1.05\nrot:47\xC2\xB0");
  place(pose.object(), 0, 0, 4, 1);

  // Radial Gauge, standard 2x2 -- roughly square now that the value
  // reads inside the arc rather than below it.
  static LVRadialGauge heading(screen, "Heading", 0.0, 360.0, 0);
  heading.set_value(227.0);
  place(heading.object(), 4, 0, 2, 2);

  // Voltage View, standard 4x1.
  static LVBarGauge battery(screen, "Battery", 6.0, 13.0, 2);
  battery.set_thresholds(11.5, 10.0);
  battery.set_value(12.1);
  place(battery.object(), 0, 1, 4, 1);

  // Boolean Box, standard 4x1.
  static LVBooleanBox has_target(screen, "Has Target", true);
  place(has_target.object(), 0, 2, 4, 1);

  // Color View driven by a hex string (Single Color View), standard 4x1.
  static LVColorView alliance(screen, "Alliance");
  alliance.set_color(lv_theme_canary::alliance_red());
  place(alliance.object(), 4, 2, 4, 1);

  // Plain numeric row, standard 4x1 -- kKeyLeftValueRight is
  // NT4NumericKeyValue's standard layout now (not an opt-in): the key
  // stays left-justified and the value is right-justified against the
  // row's far edge, truncating with "..." if it's ever unexpectedly long.
  static LVKeyValue odom_hz(screen, "OdomHz", 249.8, 1);
  odom_hz.set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
  place(odom_hz.object(), 0, 3, 4, 1);

  // Plain string row, standard 4x1 -- always kKeyLeftValueRight, the same
  // layout numeric rows use (key left-justified, value right-justified
  // and truncating with "..." if it overflows), since a string's length
  // isn't bounded in advance. Constructed with an empty placeholder,
  // set_layout() applied, *then* the real (long) value set -- matches
  // how NT4StringKeyValue actually gets used (construct with "--",
  // set_layout(), then poll() delivers the real value later):
  // LV_LABEL_LONG_MODE_DOTS truncation only starts working once
  // set_layout(kKeyLeftValueRight) has switched value_label() off its
  // zero-allocation static-text path, so a value already bound *before*
  // set_layout() runs (e.g. passed straight to this constructor) stays
  // on the static-text path and never truncates.
  static LVKeyValue robot_state(screen, "State", "");
  robot_state.set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
  robot_state.set_value("TeleopEnabled");
  place(robot_state.object(), 4, 3, 4, 1);

  return display;
}

// ------------------------------------------------------------------------
// Scene: "page_battery" -- a sample power/health-monitoring page: two
// bar gauges (one with thresholds, one without), a color-coded status
// light, a boolean, and a plain numeric row.
// ------------------------------------------------------------------------

lv_display_t *render_page_battery(std::vector<uint16_t> &framebuffer) {
  lv_display_t *display = make_display(kScreenWidth, kScreenHeight, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  init_page_grid(screen);

  // Voltage View, standard 4x1.
  static LVBarGauge battery(screen, "Battery", 6.0, 13.0, 2);
  battery.set_thresholds(11.5, 10.0);
  battery.set_value(10.3);  // in the warning band, on purpose
  place(battery.object(), 0, 0, 4, 1);

  // Number Bar (generic, no thresholds), standard 4x1.
  static LVBarGauge current(screen, "Current (A)", 0.0, 200.0, 0);
  current.set_value(84.0);
  place(current.object(), 4, 0, 4, 1);

  // Number Bar for CPU temp, standard 4x1.
  static LVBarGauge cpu_temp(screen, "CPU Temp (C)", 0.0, 100.0, 0);
  cpu_temp.set_value(58.0);
  place(cpu_temp.object(), 0, 1, 4, 1);

  // Color View driven by a small int-enum state (Multi Color View),
  // standard 4x1 -- state 1 (warning), matching the battery above.
  static LVColorView status(screen, "Status");
  status.set_color(lv_theme_canary::warning());
  place(status.object(), 4, 1, 4, 1);

  // Boolean Box, standard 4x1 -- "true" here means "a brownout is
  // happening" (bad), the opposite sense of most boolean rows on this
  // page (e.g. IsEnabled, ShotReady), so its colors are swapped from
  // the LVBooleanBox default: true=danger, false=accent, using the same
  // set_true_color()/set_false_color() override a real page would.
  static LVBooleanBox brownout(screen, "Brownout", false);
  brownout.set_true_color(lv_theme_canary::danger());
  brownout.set_false_color(lv_theme_canary::accent());
  place(brownout.object(), 0, 2, 4, 1);

  // Plain numeric row, standard 4x1 -- kKeyLeftValueRight (see
  // page_drivetrain's "OdomHz" row comment).
  static LVKeyValue uptime(screen, "Uptime (s)", 342);
  uptime.set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
  place(uptime.object(), 4, 2, 4, 1);

  // Plain string row, standard 4x1 -- always kKeyLeftValueRight. See
  // page_drivetrain's "State" row for why set_layout() must run before
  // the real value is set, not passed straight to the constructor.
  static LVKeyValue firmware(screen, "Firmware", "");
  firmware.set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
  firmware.set_value("2026.1.3-rc2");
  place(firmware.object(), 0, 3, 4, 1);

  return display;
}

// ------------------------------------------------------------------------
// Scene: "page_match" -- a sample match-day page: a prominent Match
// Time, an FMS-style boolean, three narrower (ColSpan 2) booleans
// sharing one row, an alliance color, a distance bar, and a shot-ready
// boolean.
// ------------------------------------------------------------------------

lv_display_t *render_page_match(std::vector<uint16_t> &framebuffer) {
  lv_display_t *display = make_display(kScreenWidth, kScreenHeight, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  init_page_grid(screen);

  // Match Time, standard 2x2 -- narrow enough to read fine at half
  // width, freeing columns 2-7 for everything else.
  static LVMatchTime match_time(screen, "Match Time");
  match_time.set_seconds_remaining(24.0);  // warning band
  place(match_time.object(), 0, 0, 2, 2);

  // Boolean Box, standard 4x1, beside Match Time.
  static LVBooleanBox is_enabled(screen, "IsEnabled", true);
  place(is_enabled.object(), 2, 0, 4, 1);

  // Three narrower Boolean Boxes at ColSpan 2 -- a narrow
  // card for this kind -- sharing the
  // row with Match Time's wider siblings above, each with its LED still centered in its own row's
  // right-most column even at this narrower width.
  static LVBooleanBox is_autonomous(screen, "Auto", false);
  place(is_autonomous.object(), 2, 1, 2, 1);

  static LVBooleanBox has_note(screen, "Note", true);
  place(has_note.object(), 4, 1, 2, 1);

  static LVBooleanBox climb_ready(screen, "Climb", false);
  place(climb_ready.object(), 6, 1, 2, 1);

  // Color View driven by a hex string, standard 4x1.
  static LVColorView alliance(screen, "Alliance");
  alliance.set_color(lv_theme_canary::alliance_blue());
  place(alliance.object(), 0, 2, 4, 1);

  // Number Bar (generic, no thresholds), standard 4x1.
  static LVBarGauge distance(screen, "Distance (m)", 0.0, 5.0, 2);
  distance.set_value(3.1);
  place(distance.object(), 4, 2, 4, 1);

  // Boolean Box, standard 4x1.
  static LVBooleanBox shot_ready(screen, "ShotReady", true);
  place(shot_ready.object(), 0, 3, 4, 1);

  return display;
}

// ------------------------------------------------------------------------
// Scenes: the real built-in pages (see pages/page_registry.cpp's
// kBuiltinPages), rendered with page_manager.cpp's own exact grid
// constants (PAGE_MANAGER_SAFE_AREA_INSET_PX=10 pad_all, 2px pad_row, 4px
// pad_column -- NOT the looser 3px pad_all the "page_*" custom-page
// scenes above use for their own, different 8x4 authoring grid), at each
// board's real logical resolution -- so these are the actual, on-device
// layouts a typography change has to fit, not an approximation of them.
// "diagnostics" (1x7) is the worst case for vertical room on either
// board and gets both board sizes; the rest were specifically asked for
// at the board's real resolution.
//
// Widgets with no plain-LVGL base class (NT4SwerveChassis,
// NT4BandwidthView* wraps LVBarGauge so that one's fine -- just
// NT4SwerveChassis itself) can't be constructed here at all: like every
// other NT4-bound class, they need a live NT4 client (unavailable on
// host). NT4SwerveChassis gets a plain labeled placeholder card instead,
// sized to its real grid cell, so the page's proportions still read
// correctly even though the diagram itself doesn't render.
// ------------------------------------------------------------------------

constexpr int32_t kPageWidth = canary_board_info().default_width;
constexpr int32_t kPageHeight = canary_board_info().default_height;

// Matches page_manager.h's PAGE_MANAGER_SAFE_AREA_INSET_PX -- duplicated
// here (a host-only preview tool) rather than pulling in page_manager.h,
// which drags in NT4/lwIP-dependent headers this tool can't link.
constexpr int32_t kBezelClearancePx = canary_board_info().bezel_clearance_px;
constexpr int32_t kSafeAreaInsetPx = kBezelClearancePx + 2;  // + the burn-in shift amplitude

// Builds a real-page grid on screen -- same constants page_manager.cpp's
// activate() uses (not init_page_grid()'s custom-page-authoring ones
// above). row_dsc/col_dsc need static storage the same way
// page_manager.cpp's own s_grid_cols/s_grid_rows do (LVGL stores the
// pointer, not a copy) -- callers pass in storage sized for their own
// grid_cols/grid_rows rather than this function owning one fixed-size
// array shared across every scene.
void init_real_page_grid(lv_obj_t *screen, int32_t *col_dsc, int32_t grid_cols, int32_t *row_dsc,
                         int32_t grid_rows) {
  for (int32_t i = 0; i < grid_cols; ++i) {
    col_dsc[i] = LV_GRID_FR(1);
  }
  col_dsc[grid_cols] = LV_GRID_TEMPLATE_LAST;
  for (int32_t i = 0; i < grid_rows; ++i) {
    row_dsc[i] = LV_GRID_FR(1);
  }
  row_dsc[grid_rows] = LV_GRID_TEMPLATE_LAST;

  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);
  lv_obj_set_grid_dsc_array(screen, col_dsc, row_dsc);
  lv_obj_set_layout(screen, LV_LAYOUT_GRID);
  lv_obj_set_style_pad_all(screen, kSafeAreaInsetPx, 0);
  lv_obj_set_style_pad_row(screen, 2, 0);
  lv_obj_set_style_pad_column(screen, 4, 0);
}

// Places obj at (col, row) spanning (col_span, row_span) on a real page
// grid -- every widget root fills its complete grid cell, matching
// page_manager.cpp's apply_layout().
void place_real(lv_obj_t *obj, int32_t col, int32_t row, int32_t col_span, int32_t row_span) {
  lv_obj_set_grid_cell(obj, LV_GRID_ALIGN_STRETCH, col, col_span, LV_GRID_ALIGN_STRETCH, row,
                       row_span);
}

// ------------------------------------------------------------------------
// Every built-in page now shares one grid, in each orientation, with
// every other built-in page AND every custom page built on the
// recommended canvas (see docs/nt4-api.md's "Standard widget sizes" and
// page_registry.cpp's kLandscapeGridCols/kPortraitGridCols comment): 8
// columns x 4 rows in landscape, 4 x 8 in portrait. Duplicated here (a
// host-only preview tool) rather than including page_registry.h, which
// drags in NT4/lwIP-dependent headers this tool can't link.
// ------------------------------------------------------------------------

constexpr int32_t kLandscapeGridCols = 8;
constexpr int32_t kLandscapeGridRows = 4;
constexpr int32_t kPortraitGridCols = 4;
constexpr int32_t kPortraitGridRows = 8;

// Portrait: the landscape logical size turned a quarter (the panel's native
// orientation on the shipped board), vs. kPageWidth/Height used everywhere
// else in this file.
constexpr int32_t kPagePortraitWidth = kPageHeight;
constexpr int32_t kPagePortraitHeight = kPageWidth;

// ------------------------------------------------------------------------
// Scene: "diagnostics_lcd147" / "diagnostics_amoled164" /
// "diagnostics_amoled164_portrait" -- kDiagnosticsWidgets on the standard
// grid (see above): 2-per-row in landscape (4 rows), full-width stacked
// in portrait (8 rows) -- see that array's own comment in
// pages/page_registry.cpp for why a narrower half-width column is
// deliberately allowed to truncate long values here rather than
// reflowing around them.
// ------------------------------------------------------------------------

lv_display_t *render_diagnostics(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                                 bool portrait) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  static int32_t cols[9];
  static int32_t rows[9];
  init_real_page_grid(screen, cols, portrait ? kPortraitGridCols : kLandscapeGridCols, rows,
                      portrait ? kPortraitGridRows : kLandscapeGridRows);

  // Same seven widgets, same order, as kDiagnosticsWidgets in
  // pages/page_registry.cpp -- sample values representative of what each
  // diagnostics_provide_*() function actually returns. LVKeyValue's
  // kKeyLeftValueRight layout (right-justified, truncating with "...")
  // matches what LVPolledKeyValue now sets on every one of these in the
  // real firmware (lv_polled_key_value.cpp).
  auto make_row = [](const char *key, const char *value) {
    lv_obj_t *screen = lv_screen_active();
    LVKeyValue *kv = new LVKeyValue(screen, key, "");
    kv->set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
    kv->set_value(value);
    return kv;
  };

  static LVKeyValue *usb_ip = make_row("RP USB IP", "172.27.0.2");
  static LVKeyValue *nt4_status = make_row("NT4 Status", "Connected");
  static LVKeyValue *nt4_diag = make_row("NT4 Diagnostics", "F12 T4 B8 A3 V5 U0 E0 R111");
  static LVKeyValue *network = make_row("Network", "systemcore-usb0 locked (#1)");
  static LVKeyValue *lvgl_heap = make_row("LVGL Heap", "F44K U12% G3%");
  static LVKeyValue *debug_log = make_row("Debug Log", "S1234 A0 E0 D0 Q0 P0 Z0");
  static LVKeyValue *alerts_status = make_row("Alerts Status", "3 active");

  if (portrait) {
    place_real(usb_ip->object(), 0, 0, 4, 1);
    place_real(nt4_status->object(), 0, 1, 4, 1);
    place_real(nt4_diag->object(), 0, 2, 4, 1);
    place_real(network->object(), 0, 3, 4, 1);
    place_real(lvgl_heap->object(), 0, 4, 4, 1);
    place_real(debug_log->object(), 0, 5, 4, 1);
    place_real(alerts_status->object(), 0, 6, 4, 1);
  } else {
    place_real(usb_ip->object(), 0, 0, 4, 1);
    place_real(nt4_status->object(), 4, 0, 4, 1);
    place_real(nt4_diag->object(), 0, 1, 4, 1);
    place_real(network->object(), 4, 1, 4, 1);
    place_real(lvgl_heap->object(), 0, 2, 4, 1);
    place_real(debug_log->object(), 4, 2, 4, 1);
    place_real(alerts_status->object(), 0, 3, 4, 1);
  }

  return display;
}

// ------------------------------------------------------------------------
// Scene: "fms_amoled164" / "fms_amoled164_portrait" -- kFmsWidgets on the
// standard grid: 2-per-row in landscape, full-width stacked in portrait
// (IsRedAlliance is a plain NT4BooleanBox; the other four are
// NT4ControlWordBoolBox, which *is-a* LVBooleanBox with no layout
// changes -- see nt4_control_word_bool_box.h).
// ------------------------------------------------------------------------

lv_display_t *render_fms(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                         bool portrait) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  static int32_t cols[9];
  static int32_t rows[9];
  init_real_page_grid(screen, cols, portrait ? kPortraitGridCols : kLandscapeGridCols, rows,
                      portrait ? kPortraitGridRows : kLandscapeGridRows);

  static LVBooleanBox is_red_alliance(screen, "IsRedAlliance", true);
  static LVBooleanBox is_enabled(screen, "IsEnabled", true);
  static LVBooleanBox is_estopped(screen, "IsEStopped", false);
  static LVBooleanBox is_fms_attached(screen, "IsFMSAttached", false);
  static LVBooleanBox is_ds_attached(screen, "IsDSAttached", true);

  if (portrait) {
    place_real(is_red_alliance.object(), 0, 0, 4, 1);
    place_real(is_enabled.object(), 0, 1, 4, 1);
    place_real(is_estopped.object(), 0, 2, 4, 1);
    place_real(is_fms_attached.object(), 0, 3, 4, 1);
    place_real(is_ds_attached.object(), 0, 4, 4, 1);
  } else {
    place_real(is_red_alliance.object(), 0, 0, 4, 1);
    place_real(is_enabled.object(), 4, 0, 4, 1);
    place_real(is_estopped.object(), 0, 1, 4, 1);
    place_real(is_fms_attached.object(), 4, 1, 4, 1);
    place_real(is_ds_attached.object(), 0, 2, 4, 1);
  }

  return display;
}

// ------------------------------------------------------------------------
// Scene: "fms_indicator_amoled164" / "fms_indicator_amoled164_portrait" -- the
// FMS page as it looks just after a swipe lands on it: the transient page
// indicator (name, position dots, tier bars) over the live page.
// ------------------------------------------------------------------------

lv_display_t *render_fms_with_indicator(std::vector<uint16_t> &framebuffer, int32_t width,
                                        int32_t height, bool portrait) {
  lv_display_t *display = render_fms(framebuffer, width, height, portrait);
  static LVPageIndicator indicator(lv_layer_top(), kSafeAreaInsetPx);
  static const bool kTiers[3] = {true, true, true};
  indicator.show("FMS", 0, 6, 0, kTiers, 3, 0);
  return display;
}

// ------------------------------------------------------------------------
// Scene: "system_menu_amoled164" / "system_menu_amoled164_portrait" --
// the System menu over a page, as a long press opens it (src/system_menu/lv_system_menu.cpp),
// every row usable. The golden scenes (golden_render.cpp "Sys:Menu") pin its other states.
// ------------------------------------------------------------------------

lv_display_t *render_system_menu(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                                 bool portrait) {
  lv_display_t *display = render_fms(framebuffer, width, height, portrait);
  static LVSystemMenuModel model;
  model.firmware = "Running firmware v0.3.2 (a1b2c3d)";
  model.inset_px = kSafeAreaInsetPx;
  static const LVSystemMenuListener listener = {nullptr, nullptr, nullptr};
  new LVSystemMenu(listener, model);  // lives for the rest of the process, like the scene
  return display;
}

// ------------------------------------------------------------------------
// Scene: "swerve_amoled164" / "swerve_amoled164_portrait" --
// the built-in page's standard 8x4 landscape grid and 4x8 portrait grid.
// Pose and Speeds each span two rows and use the same right-aligned,
// three-line value layout; the diagram placeholder fills the remaining
// half. OdomHz is intentionally omitted, matching page_registry.cpp.
// ------------------------------------------------------------------------

lv_display_t *render_swerve(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                            bool portrait) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  static int32_t cols[9];
  static int32_t rows[9];
  init_real_page_grid(screen, cols, portrait ? kPortraitGridCols : kLandscapeGridCols, rows,
                      portrait ? kPortraitGridRows : kLandscapeGridRows);

  static LVKeyValue pose(screen, "Pose", "");
  pose.set_layout(LVKeyValue::Layout::kKeyLeftValueRightMultiline);
  pose.set_content_padding(8);
  pose.set_value("x:2.14\ny:1.05\nrot:47\xC2\xB0");

  static LVKeyValue speeds(screen, "Speeds", "");
  speeds.set_layout(LVKeyValue::Layout::kKeyLeftValueRightMultiline);
  speeds.set_content_padding(8);
  speeds.set_value("x:0.4m/s\ny:-0.1m/s\nrot:87\xC2\xB0/s");

  static lv_obj_t *swerve_placeholder = [screen] {
    lv_obj_t *card = lv_obj_create(screen);
    lv_obj_remove_style_all(card);
    lv_obj_add_style(card, &lv_theme_canary::card_style(), 0);
    lv_obj_t *label = lv_label_create(card);
    lv_label_set_text(label, "[ModuleStates\nswerve diagram]");
    lv_obj_add_style(label, &lv_theme_canary::key_style(), 0);
    lv_obj_center(label);
    return card;
  }();

  if (portrait) {
    place_real(pose.object(), 0, 0, 4, 2);
    place_real(speeds.object(), 0, 2, 4, 2);
    place_real(swerve_placeholder, 0, 4, 4, 4);
  } else {
    place_real(pose.object(), 0, 0, 4, 2);
    place_real(speeds.object(), 0, 2, 4, 2);
    place_real(swerve_placeholder, 4, 0, 4, 4);
  }

  return display;
}

// ------------------------------------------------------------------------
// Scene: "radio_amoled164" / "radio_amoled164_portrait" -- kRadioWidgets
// on the standard grid: 2-per-row in landscape (fills all 4 rows
// exactly; the SSID takes 5 columns of its row and Band 3), full-width stacked
// in portrait (fills all 8 rows exactly) -- the same cells as page_registry.cpp's
// kRadioWidgets / kRadioPortraitCells, which tests/pages check; keep the two in
// step. Every kLocalKeyValue row uses kKeyLeftValueRight (truncating, see
// lv_polled_key_value.cpp) except the Bandwidth bar (NT4BandwidthView
// wraps LVBarGauge at a fixed 0..5 Mbps range -- see
// nt4_bandwidth_view.cpp).
// ------------------------------------------------------------------------

lv_display_t *render_radio(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                           bool portrait) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  static int32_t cols[9];
  static int32_t rows[9];
  init_real_page_grid(screen, cols, portrait ? kPortraitGridCols : kLandscapeGridCols, rows,
                      portrait ? kPortraitGridRows : kLandscapeGridRows);

  auto make_row = [](const char *key, const char *value) {
    lv_obj_t *screen = lv_screen_active();
    LVKeyValue *kv = new LVKeyValue(screen, key, "");
    kv->set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
    kv->set_value(value);
    return kv;
  };

  static LVKeyValue *reachable = make_row("Reachable", "true");
  static LVKeyValue *status = make_row("Status", "Associated");
  static LVKeyValue *ssid = make_row("SSID", "1234-Canary");
  static LVKeyValue *band = make_row("Band", "5GHz");
  static LVKeyValue *signal = make_row("Signal", "-54dBm");
  static LVKeyValue *snr = make_row("SNR", "38dB");
  static LVKeyValue *trip = make_row("Trip", "6ms");
  static LVBarGauge bandwidth(screen, "Bandwidth", 0.0, 5.0, 2);
  bandwidth.set_value(1.8);

  if (portrait) {
    place_real(reachable->object(), 0, 0, 4, 1);
    place_real(status->object(), 0, 1, 4, 1);
    place_real(ssid->object(), 0, 2, 4, 1);
    place_real(band->object(), 0, 3, 4, 1);
    place_real(signal->object(), 0, 4, 4, 1);
    place_real(snr->object(), 0, 5, 4, 1);
    place_real(trip->object(), 0, 6, 4, 1);
    place_real(bandwidth.object(), 0, 7, 4, 1);
  } else {
    place_real(reachable->object(), 0, 0, 4, 1);
    place_real(status->object(), 4, 0, 4, 1);
    place_real(ssid->object(), 0, 1, 5, 1);
    place_real(band->object(), 5, 1, 3, 1);
    place_real(signal->object(), 0, 2, 4, 1);
    place_real(snr->object(), 4, 2, 4, 1);
    place_real(trip->object(), 0, 3, 4, 1);
    place_real(bandwidth.object(), 4, 3, 4, 1);
  }

  return display;
}

// ------------------------------------------------------------------------
// Scene: "overview_amoled164" / "overview_amoled164_portrait" --
// kOverviewWidgets on the standard grid, including its full-width,
// two-row CAN status view in landscape. CAN values below are the latest
// sample captured from the connected Systemcore's port-6810 hub.
// Battery Voltage View (NT4VoltageView wraps LVBarGauge at a fixed
// 6..13V range -- see nt4_voltage_view.cpp).
// ------------------------------------------------------------------------

bool provide_preview_can_status(can_status_t *out) {
  if (out == nullptr) {
    return false;
  }
  *out = {};
  // Live Systemcore capture: can_s2's two utilization components are
  // 3.0437% and 0.0988% (3.14% displayed); it is the only CAN-FD bus.
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    out->buses[i].health = CAN_BUS_HEALTHY;
    out->buses[i].utilization_known = true;
    out->buses[i].can_fd_known = true;
  }
  out->buses[2].can_fd = true;
  out->buses[2].utilization_hundredths_percent = 314;
  return true;
}

// The same capture with CAN buses 1 and 4 faulted, to show how a fault reads.
bool provide_preview_can_status_with_faults(can_status_t *out) {
  if (!provide_preview_can_status(out)) {
    return false;
  }
  out->buses[1].health = CAN_BUS_UNHEALTHY;
  out->buses[1].utilization_known = false;
  out->buses[4].health = CAN_BUS_UNHEALTHY;
  out->buses[4].utilization_known = false;
  return true;
}

lv_display_t *render_overview(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                              bool portrait,
                              can_status_provider_t can_provider = provide_preview_can_status) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  static int32_t cols[9];
  static int32_t rows[9];
  init_real_page_grid(screen, cols, portrait ? kPortraitGridCols : kLandscapeGridCols, rows,
                      portrait ? kPortraitGridRows : kLandscapeGridRows);

  auto make_row = [](const char *key, const char *value) {
    lv_obj_t *screen = lv_screen_active();
    LVKeyValue *kv = new LVKeyValue(screen, key, "");
    kv->set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
    kv->set_value(value);
    return kv;
  };

  static LVKeyValue *team = make_row("Team", "1234");
  static LVBarGauge battery(screen, "Battery", 6.0, 13.0, 2);
  battery.set_value(12.6);
  static LVKeyValue *wifi = make_row("WiFi", "10.12.34.5");
  static LVKeyValue *eth = make_row("Eth", "10.12.34.2");
  static LVCanStatus can_status(screen, "CAN", can_provider);

  if (portrait) {
    place_real(team->object(), 0, 0, 4, 1);
    place_real(battery.object(), 0, 1, 4, 1);
    place_real(wifi->object(), 0, 2, 4, 1);
    place_real(eth->object(), 0, 3, 4, 1);
    place_real(can_status.object(), 0, 4, 4, 4);
  } else {
    place_real(team->object(), 0, 0, 4, 1);
    place_real(battery.object(), 4, 0, 4, 1);
    place_real(wifi->object(), 0, 1, 4, 1);
    place_real(eth->object(), 4, 1, 4, 1);
    place_real(can_status.object(), 0, 2, 8, 2);
  }

  return display;
}

// ------------------------------------------------------------------------
// Scene: "system_amoled164" / "system_amoled164_portrait" --
// kSystemWidgets on the standard grid, same shape as Overview above.
// ------------------------------------------------------------------------

lv_display_t *render_system(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height,
                            bool portrait) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  static int32_t cols[9];
  static int32_t rows[9];
  init_real_page_grid(screen, cols, portrait ? kPortraitGridCols : kLandscapeGridCols, rows,
                      portrait ? kPortraitGridRows : kLandscapeGridRows);

  auto make_row = [](const char *key, const char *value) {
    lv_obj_t *screen = lv_screen_active();
    LVKeyValue *kv = new LVKeyValue(screen, key, "");
    kv->set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
    kv->set_value(value);
    return kv;
  };
  // Matches LVPolledKeyValue's wrap_long_values=true path (WidgetDescriptor::
  // wrap_value) -- see page_registry.cpp's kSystemWidgets comment on why
  // "Faults" needs this (worst case: every fault active at once).
  auto make_wrap_row = [](const char *key, const char *value) {
    lv_obj_t *screen = lv_screen_active();
    LVKeyValue *kv = new LVKeyValue(screen, key, "");
    kv->set_layout(LVKeyValue::Layout::kKeyLeftValueRightMultiline);
    kv->set_value(value);
    return kv;
  };

  static LVKeyValue *cpu = make_row("CPU", "20.9%");
  static LVKeyValue *temp = make_row("Temp",
                                     "45.0\xC2\xB0"
                                     "C");
  static LVKeyValue *disk_avail = make_row("Disk Avail", "4.7 GB");
  static LVKeyValue *ram_avail = make_row("RAM Avail", "3.4 GB");
  // The real OS image name (kSystemWidgets: a whole-width, wrapping card, so a
  // longer one continues on a second line instead of ending in "...").
  static LVKeyValue *os = make_wrap_row("OS", "limelightosr-2027.0.0-alpha14");
  // Real format is systemcore_diag_format_faults()'s comma-separated
  // fault-name list ("none" when healthy, up to all six names --
  // "Brownout, IO, RSL, USB, Display, IMU" -- when everything's
  // faulted).
  static LVKeyValue *faults = make_wrap_row("Faults", "Brownout, IO, RSL, USB, Display, IMU");

  // The same cells as page_registry.cpp's kSystemWidgets / kSystemPortraitCells.
  if (portrait) {
    place_real(cpu->object(), 0, 0, 4, 1);
    place_real(temp->object(), 0, 1, 4, 1);
    place_real(disk_avail->object(), 0, 2, 4, 1);
    place_real(ram_avail->object(), 0, 3, 4, 1);
    place_real(os->object(), 0, 4, 4, 2);
    place_real(faults->object(), 0, 6, 4, 2);
  } else {
    place_real(cpu->object(), 0, 0, 4, 1);
    place_real(temp->object(), 4, 0, 4, 1);
    place_real(disk_avail->object(), 0, 1, 4, 1);
    place_real(ram_avail->object(), 4, 1, 4, 1);
    place_real(os->object(), 0, 2, 8, 1);
    place_real(faults->object(), 0, 3, 8, 1);
  }

  return display;
}

// ------------------------------------------------------------------------
// Scene: "field_amoled164" / "field_amoled164_portrait" -- kFieldWidgets,
// filling the whole standard grid (8x4 landscape / 4x8 portrait) either
// way -- since it stretches to LV_PCT(100) of its cell and its cell IS
// the whole grid, orientation only changes the canvas size passed in,
// not anything about how this scene is built.
// ------------------------------------------------------------------------

lv_display_t *render_field_page(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);

  static LVField field(screen);
  lv_obj_set_size(field.object(), LV_PCT(100), LV_PCT(100));
  field.set_pose(/*x_m=*/5.5, /*y_m=*/2.4, /*rotation_rad=*/0.6);
  field.set_alliance_red(false);

  return display;
}

// ------------------------------------------------------------------------
// Scene: "alerts_amoled164" / "alerts_amoled164_portrait" --
// kAlertsWidgets, filling the whole standard grid either way (see
// render_field_page's comment above). LVAlertsList itself can't build
// here (its poll() gates on uptime_ms() from pico/time.h, unavailable
// on host -- see this file's header comment on NT4-only
// classes), so this reproduces its empty-state look directly: a single
// "No active alerts" label in key_style(), start-aligned in a flex
// column, inset the same PAGE_MANAGER_SAFE_AREA_INSET_PX the real page's
// own root_ container uses -- see lv_alerts_list.cpp's create(). Styled
// with value_style(), not key_style(): this message is the page's
// content when the list is empty (the same role a real row's
// entry.text plays via value_style() once an alert exists), not a label
// describing something else -- see lv_alerts_list.cpp's own comment.
// ------------------------------------------------------------------------

lv_display_t *render_alerts(std::vector<uint16_t> &framebuffer, int32_t width, int32_t height) {
  lv_display_t *display = make_display(width, height, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);
  lv_obj_set_style_pad_all(screen, kSafeAreaInsetPx, 0);
  lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(screen, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  lv_obj_t *placeholder = lv_label_create(screen);
  lv_label_set_text(placeholder, "No active alerts");
  lv_obj_add_style(placeholder, &lv_theme_canary::value_style(), 0);

  return display;
}

// ------------------------------------------------------------------------
// Scene: "safeareacalib_amoled164" / "safeareacalib_amoled164_portrait"
// -- kSafeAreaCalibWidgets, filling the whole standard grid either way
// (see render_field_page's comment above), the real
// LVSafeAreaCalibration widget (plain LVGL, no hardware dependency).
// ------------------------------------------------------------------------

lv_display_t *render_safe_area_calib(std::vector<uint16_t> &framebuffer, int32_t width,
                                     int32_t height) {
  lv_display_t *display = make_display(width, height, framebuffer);
  // Two objects, matching page_manager.cpp's activate()/apply_layout():
  // screen is the true, uninset panel edge (screen_parent, for the
  // "true edge" bracket set); container is the normal inset page grid
  // (parent, for the "inset boundary" bracket set and the instructional
  // label) -- collapsing these into one object would make both bracket
  // sets land on the same edge and defeat the whole point of the page.
  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);

  lv_obj_t *container = lv_obj_create(screen);
  lv_obj_remove_style_all(container);
  lv_obj_set_size(container, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_pad_all(container, kSafeAreaInsetPx, 0);

  static LVSafeAreaCalibration calib(container, screen, kBezelClearancePx);

  return display;
}

// ------------------------------------------------------------------------
// Scene: "page_field" -- the full-page top-down field map (see
// pages/page_registry.cpp's "Field" page), populated with a fixed sample
// pose/alliance instead of a live NT4 Pose2d topic (NT4Field itself can't
// run here -- same limitation as every other NT4-bound class, see
// "dashboard"'s own comment). Rendered at the real 320x172 panel size, no
// grid overlay (unlike the "page_*" sample custom pages below -- this
// page is always exactly 1x1, filling the whole screen, not a custom
// 8x4 layout).
// ------------------------------------------------------------------------

lv_display_t *render_page_field(std::vector<uint16_t> &framebuffer) {
  lv_display_t *display = make_display(kScreenWidth, kScreenHeight, framebuffer);
  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);

  static LVField field(screen);
  lv_obj_set_size(field.object(), LV_PCT(100), LV_PCT(100));
  // A sample pose roughly a third of the way onto the field, facing
  // diagonally -- picked to show the robot square clearly off both the
  // field's centerline and its origin corner, with a non-trivial
  // rotation, rather than a pose that happens to look right even if the
  // rotation math were wrong.
  field.set_pose(/*x_m=*/5.5, /*y_m=*/2.4, /*rotation_rad=*/0.6);
  field.set_alliance_red(false);

  return display;
}

}  // namespace

int main(int argc, char **argv) {
  const char *output_path = argc > 1 ? argv[1] : "preview.bmp";
  const char *scene = argc > 2 ? argv[2] : "dashboard";

  lv_init();
  // The renderers draw a connected, disabled Robot, which the Board's first robot_contact_poll()
  // would unlock; nothing polls here, so clear the fail-closed boot default by hand.
  robot_contact::detail::g_locked = false;
  lv_tick_set_cb(tick_cb);

  std::vector<uint16_t> framebuffer;
  lv_display_t *display = nullptr;
  int32_t width = kScreenWidth;
  int32_t height = kScreenHeight;
  // Only the "page_*" scenes are built on the standard 8x4 grid (see
  // init_page_grid()) -- draw_grid_overlay() below only makes sense for
  // those, not "dashboard"/"tier1_widgets"' own bespoke layouts.
  bool show_grid_overlay = false;

  if (std::strcmp(scene, "tier1_widgets") == 0) {
    display = render_tier1_widgets(framebuffer);
    width = kGalleryWidth;
    height = kGalleryHeight;
  } else if (std::strcmp(scene, "dashboard") == 0) {
    display = render_dashboard(framebuffer);
  } else if (std::strcmp(scene, "page_drivetrain") == 0) {
    display = render_page_drivetrain(framebuffer);
    show_grid_overlay = true;
  } else if (std::strcmp(scene, "page_battery") == 0) {
    display = render_page_battery(framebuffer);
    show_grid_overlay = true;
  } else if (std::strcmp(scene, "page_match") == 0) {
    display = render_page_match(framebuffer);
    show_grid_overlay = true;
  } else if (std::strcmp(scene, "page_field") == 0) {
    display = render_page_field(framebuffer);
  } else if (std::strcmp(scene, "diagnostics_lcd147") == 0) {
    display = render_diagnostics(framebuffer, kScreenWidth, kScreenHeight, /*portrait=*/false);
    width = kScreenWidth;
    height = kScreenHeight;
  } else if (std::strcmp(scene, "diagnostics_amoled164") == 0) {
    display = render_diagnostics(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "diagnostics_amoled164_portrait") == 0) {
    display = render_diagnostics(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                                 /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "fms_amoled164") == 0) {
    display = render_fms(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "fms_amoled164_portrait") == 0) {
    display = render_fms(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                         /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "fms_indicator_amoled164") == 0) {
    display = render_fms_with_indicator(framebuffer, kPageWidth, kPageHeight,
                                        /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "fms_indicator_amoled164_portrait") == 0) {
    display = render_fms_with_indicator(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                                        /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "system_menu_amoled164") == 0) {
    display = render_system_menu(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "system_menu_amoled164_portrait") == 0) {
    display = render_system_menu(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                                 /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "swerve_amoled164") == 0) {
    display = render_swerve(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "swerve_amoled164_portrait") == 0) {
    display = render_swerve(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                            /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "radio_amoled164") == 0) {
    display = render_radio(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "radio_amoled164_portrait") == 0) {
    display = render_radio(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                           /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "overview_can_fault_amoled164") == 0) {
    display = render_overview(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false,
                              provide_preview_can_status_with_faults);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "overview_can_fault_amoled164_portrait") == 0) {
    display = render_overview(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                              /*portrait=*/true, provide_preview_can_status_with_faults);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "overview_amoled164") == 0) {
    display = render_overview(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "overview_amoled164_portrait") == 0) {
    display = render_overview(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                              /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "system_amoled164") == 0) {
    display = render_system(framebuffer, kPageWidth, kPageHeight, /*portrait=*/false);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "system_amoled164_portrait") == 0) {
    display = render_system(framebuffer, kPagePortraitWidth, kPagePortraitHeight,
                            /*portrait=*/true);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "field_amoled164") == 0) {
    display = render_field_page(framebuffer, kPageWidth, kPageHeight);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "field_amoled164_portrait") == 0) {
    display = render_field_page(framebuffer, kPagePortraitWidth, kPagePortraitHeight);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "alerts_amoled164") == 0) {
    display = render_alerts(framebuffer, kPageWidth, kPageHeight);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "alerts_amoled164_portrait") == 0) {
    display = render_alerts(framebuffer, kPagePortraitWidth, kPagePortraitHeight);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else if (std::strcmp(scene, "safeareacalib_amoled164") == 0) {
    display = render_safe_area_calib(framebuffer, kPageWidth, kPageHeight);
    width = kPageWidth;
    height = kPageHeight;
  } else if (std::strcmp(scene, "safeareacalib_amoled164_portrait") == 0) {
    display = render_safe_area_calib(framebuffer, kPagePortraitWidth, kPagePortraitHeight);
    width = kPagePortraitWidth;
    height = kPagePortraitHeight;
  } else {
    std::fprintf(stderr,
                 "[lv_preview] unknown scene '%s' (expected 'dashboard', 'tier1_widgets', "
                 "'page_drivetrain', 'page_battery', 'page_match', 'page_field', "
                 "'diagnostics_lcd147', 'diagnostics_amoled164', or one of the built-in pages "
                 "at '<page>_amoled164' / '<page>_amoled164_portrait' -- fms, swerve, radio, "
                 "overview, system, field, alerts, safeareacalib)\n",
                 scene);
    return 1;
  }

  // ------------------------------------------------------------------------
  // Force a synchronous render and write it out.
  // ------------------------------------------------------------------------

  lv_timer_handler();
  lv_refr_now(display);

  if (show_grid_overlay) {
    draw_grid_overlay(framebuffer, width, height, kPageGridCols, kPageGridRows);
  }

  if (!preview::write_rgb565_bmp(output_path, framebuffer.data(), width, height)) {
    std::fprintf(stderr, "[lv_preview] failed to write %s\n", output_path);
    return 1;
  }

  std::printf("[lv_preview] wrote %s (%dx%d)\n", output_path, static_cast<int>(width),
              static_cast<int>(height));
  return 0;
}
