#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_swerve_chassis.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "pico/time.h"

#include "compiler_attrs.h"
#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "swerve/swerve_source.h"
#include "widgets/lv_theme_canary.h"
#include "widgets/lv_stamped_draw.h"

namespace {

constexpr size_t kModuleCount = 4;

constexpr double kPi = 3.14159265358979323846;

// Wheel arrow length maps linearly over this |velocity| range (m/s) to
// [circle radius, circle diameter] -- see the class header comment.
constexpr double kMaxArrowVelocityMps = 5.0;

// Fraction of the available half-extent (see draw()) given to the wheel
// circle's radius. Chosen, together with the square-half-side formula
// below, so that a wheel arrow at its longest (a full circle diameter,
// pointing straight away from the chassis center) never draws outside
// the widget's own area: worst case, an arrow's tip lands
// squareHalfSide*sqrt(2) (the corner's distance from center) + 2*R past
// center, and that has to stay within outerMargin.
constexpr float kCircleRadiusFraction = 0.20f;

// Padding (px) subtracted from the widget's own half-extent before
// laying out the diagram, so a stroke drawn exactly on the diagram's
// outer edge doesn't get clipped by the widget's own bounds.
constexpr float kEdgePadding = 4.0f;

constexpr int32_t kStrokeWidth = 2;

// Which screen corner (relative to the square's center, in units of the
// square's half-side) each SwerveModuleVelocity[] index renders at.
// Index order matches this fork's TunerConstants.java module ordering
// (FrontLeft, FrontRight, BackLeft, BackRight, confirmed against a live
// NT4 simulation server); "front" is up and "left"/"right" are the
// robot's own left/right as seen from above with forward facing up --
// the same bird's-eye convention as WPILib's own Field2d/Mechanism2d
// views.
struct CornerSign {
  float dx;
  float dy;
};
constexpr CornerSign kModuleCorners[kModuleCount] = {
    {-1.0f, -1.0f},  // 0: FrontLeft
    {1.0f, -1.0f},   // 1: FrontRight
    {-1.0f, 1.0f},   // 2: BackLeft
    {1.0f, 1.0f},    // 3: BackRight
};

using lv_stamped_draw::draw_thick_line;
using lv_stamped_draw::fill_triangle;
using lv_stamped_draw::Point;

// origin + a vector of the given length at angle_rad, using the
// chassis-frame angle convention (0 = up/forward, positive = CCW/left --
// WPILib's Rotation2d convention, viewed from above). Screen Y grows
// downward, so "up" is -Y; this maps a chassis-frame angle straight to
// screen pixels without any extra sign flip for corner placement --
// verified against TunerConstants.java's FrontLeft (+X forward, +Y
// left) placing at screen (-1,-1), i.e. up-and-left, matching
// kModuleCorners above.
// Not inlined: a copy at each call site costs SRAM.
CANARY_NOINLINE Point rotated_point(float origin_x, float origin_y, double angle_rad,
                                    float length) {
  // A pixel position needs single precision only (the angle is a module or chassis angle).
  const float angle = static_cast<float>(angle_rad);
  return Point{origin_x - length * std::sin(angle), origin_y - length * std::cos(angle)};
}

// Rotates a body-fixed offset (dx0, dy0) from the chassis center -- e.g.
// a square corner or wheel position, always given relative to an
// unrotated (zero chassis rotation) chassis -- by extra_angle_rad,
// using the exact same angle convention as rotated_point() above. Built
// by re-deriving (dx0, dy0)'s own angle-from-up/length and handing both
// to rotated_point() with extra_angle_rad added, rather than writing a
// separate rotation-matrix formula: rotated_point() is the one already
// verified against TunerConstants.java's corner placement, and getting
// a matrix's handedness/sign right by inspection is exactly the kind of
// thing that's easy to get backwards and hard to notice (a rotated
// square that's mirrored still looks like a plausible rotated square).
Point rotate_offset(float dx0, float dy0, double extra_angle_rad) {
  const float length0 = std::sqrt(dx0 * dx0 + dy0 * dy0);
  if (length0 <= 0.0f) {
    return Point{0.0f, 0.0f};
  }
  const double angle0 = static_cast<double>(std::atan2(-dx0, -dy0));
  return rotated_point(0.0f, 0.0f, angle0 + extra_angle_rad, length0);
}

// Every arrow shape below is built entirely out of lv_draw_rect() calls
// -- deliberately never lv_draw_line()/lv_draw_triangle(). On this
// project's actual RP2350 target (never reproduced on a host-side
// render using the identical LVGL config, in either full- or
// partial-render mode -- only the real device), those two draw units
// came out with badly wrong colors (a saturated green rendered red)
// while lv_draw_rect() (already in use below for the chassis square and
// wheel circles) was always correct. Rather than a shape-drawing
// primitive this codebase can't trust on-device, arrows are stamped and
// scan-filled by hand out of the one primitive that's confirmed to work.
// The tradeoff: many small lv_draw_rect() calls per arrow instead of one
// lv_draw_line()/lv_draw_triangle() call -- see poll()'s comment on
// kMinRedrawIntervalMs for why that cost is rate-limited rather than
// paid on every single NT4 update.

// A thick line from a to b, drawn as a chain of overlapping square
// "stamps" -- the same idea as a paintbrush stroke, just square instead
// of round. Square (radius=0) rather than LV_RADIUS_CIRCLE deliberately,
// to shave the anti-aliased circle rasterizer's per-pixel cost (round
// stamps look no smoother: any blockiness along the edges comes from the
// stamp SPACING below, not the stamp shape).
//
// Stamp spacing is deliberately coarse (kMinStampSpacingPx, not half the
// stroke width): at this stroke width, half-width spacing means nearly
// one stamp per pixel, which is far denser than a thin 2px line needs to
// look solid on this display, and directly costs redraw time -- adding
// the 4 stamped edges of the rotating chassis square (see draw()) on top
// of the existing 5 stamped arrows was enough extra per-redraw cost,
// even at the same kMinRedrawIntervalMs rate limit, to reproduce the
// exact disconnect that limit was added to fix (confirmed on real
// hardware: still disconnected with the square rotating at the old
// spacing). Coarser spacing directly cuts how many lv_draw_rect() calls
// one redraw costs, at the cost of visible gaps/blockiness along the
// stroke if pushed too far: 4px looks visibly worse than 2px without a
// confirmed timing benefit.
// LVGL renders a redraw in horizontal strips (the draw buffer holds only
// BUFFER_HEIGHT-ish rows) and calls draw() once per strip, clipped to that
// strip. Every lv_draw_rect() call is a draw task LVGL has to allocate,
// queue and clip even when it lands entirely outside the strip, and the
// diagram is several hundred of them -- queued again for every strip. On
// the AMOLED board that per-task overhead was most of a ~50 ms redraw, so stamps and scanlines that can't touch the strip being
// rendered are skipped by the shared helper. Skipping them changes no pixel:
// LVGL would have clipped them away.

// An arrow's screen geometry: shaft from `origin` to `tip`, arrowhead
// triangle tip/back_left/back_right. Computed once per redraw in
// compute_diagram_layout() -- the trig is double precision, which this
// MCU's single-precision FPU can only emulate, so it must not be redone
// for every strip LVGL renders (see draw()).
struct ArrowGeometry {
  bool present = false;
  Point origin{};
  Point tip{};
  Point back_left{};
  Point back_right{};
};

ArrowGeometry arrow_geometry(float origin_x, float origin_y, double angle_rad, float length) {
  ArrowGeometry arrow;
  if (length <= 0.0f) {
    return arrow;
  }
  arrow.present = true;
  arrow.origin = Point{origin_x, origin_y};
  arrow.tip = rotated_point(origin_x, origin_y, angle_rad, length);

  // Arrowhead: a small triangle at the tip, its two back corners swept
  // +/- kHeadSpreadRad off the shaft's reverse direction (angle_rad +
  // pi) -- reusing rotated_point with an absolute angle rather than a
  // separate "rotate relative to shaft" helper.
  constexpr double kHeadSpreadRad = 0.4;   // ~23 degrees each side
  constexpr float kHeadLengthFrac = 0.4f;  // fraction of arrow length

  const float head_length = length * kHeadLengthFrac;
  arrow.back_left =
      rotated_point(arrow.tip.x, arrow.tip.y, angle_rad + kPi - kHeadSpreadRad, head_length);
  arrow.back_right =
      rotated_point(arrow.tip.x, arrow.tip.y, angle_rad + kPi + kHeadSpreadRad, head_length);
  return arrow;
}

void draw_arrow(lv_layer_t *layer, const ArrowGeometry &arrow, lv_color_t color) {
  if (!arrow.present) {
    return;
  }
  draw_thick_line(layer, arrow.origin, arrow.tip, static_cast<float>(kStrokeWidth), color);
  fill_triangle(layer, arrow.tip, arrow.back_left, arrow.back_right, color);
}

// ============================================================================
// Diagram layout -- everything needed to both draw one frame and compute
// its bounding box, computed once from the object's current area plus
// this widget's cached NT4 state. A free function (not a class method)
// so draw() and poll() can both call it with identical inputs and get
// byte-for-byte the same geometry back -- see poll()'s call site below
// for why that identity is what keeps the tighter invalidation area (as
// opposed to invalidating the whole object, which is what this replaces)
// from ever leaving stale pixels on screen.
// ============================================================================

// Mirrors NT4SwerveChassis::kModuleStructSize (see the header) --
// duplicated here rather than shared, same as kModuleCount above, since
// this free function deliberately has no dependency on the class itself.
constexpr size_t kModuleStructSize = 16;

struct WheelLayout {
  Point pos;
  bool has_arrow = false;
  double angle_rad = 0.0;
  float arrow_length = 0.0f;
  ArrowGeometry arrow{};
};

struct DiagramLayout {
  // False when the object's own area is too small to draw anything
  // (mirrors draw()'s original outer_margin <= 0.0f guard) -- callers
  // fall back to a full-object invalidate/no-op in that case rather
  // than sizing a bounding box for nothing.
  bool valid = false;

  Point square_corners[4]{};
  Point forward_origin{};
  double chassis_rotation_rad = 0.0;
  float square_half_side = 0.0f;
  float circle_radius = 0.0f;
  WheelLayout wheels[kModuleCount]{};
  ArrowGeometry forward_arrow{};
};

DiagramLayout compute_diagram_layout(const lv_area_t &area, bool has_pose, const uint8_t *pose_raw,
                                     bool has_value, const uint8_t *raw) {
  DiagramLayout out;

  const float cx = (area.x1 + area.x2) / 2.0f;
  const float cy = (area.y1 + area.y2) / 2.0f;
  const float width = static_cast<float>(lv_area_get_width(&area));
  const float height = static_cast<float>(lv_area_get_height(&area));

  const float outer_margin = std::min(width, height) / 2.0f - kEdgePadding;
  if (outer_margin <= 0.0f) {
    return out;
  }
  out.valid = true;

  out.circle_radius = outer_margin * kCircleRadiusFraction;
  out.square_half_side = (outer_margin - 2.0f * out.circle_radius) / 1.41421356f;  // sqrt(2)

  double chassis_rotation_rad = 0.0;
  if (has_pose) {
    std::memcpy(&chassis_rotation_rad, pose_raw + 16, sizeof(double));
    if (!std::isfinite(chassis_rotation_rad)) {
      chassis_rotation_rad = 0.0;
    }
  }
  out.chassis_rotation_rad = chassis_rotation_rad;

  constexpr CornerSign kSquareCorners[4] = {
      {-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
  for (size_t i = 0; i < 4; ++i) {
    const Point offset =
        rotate_offset(kSquareCorners[i].dx * out.square_half_side,
                      kSquareCorners[i].dy * out.square_half_side, chassis_rotation_rad);
    out.square_corners[i] = Point{cx + offset.x, cy + offset.y};
  }

  const Point forward_offset =
      rotate_offset(0.0f, out.square_half_side / 2.0f, chassis_rotation_rad);
  out.forward_origin = Point{cx + forward_offset.x, cy + forward_offset.y};
  out.forward_arrow = arrow_geometry(out.forward_origin.x, out.forward_origin.y,
                                     chassis_rotation_rad, out.square_half_side);

  for (size_t i = 0; i < kModuleCount; ++i) {
    const Point wheel_offset =
        rotate_offset(kModuleCorners[i].dx * out.square_half_side,
                      kModuleCorners[i].dy * out.square_half_side, chassis_rotation_rad);
    out.wheels[i].pos = Point{cx + wheel_offset.x, cy + wheel_offset.y};

    if (!has_value) {
      continue;
    }

    double velocity_mps = 0.0;
    double angle_rad = 0.0;
    std::memcpy(&velocity_mps, raw + i * kModuleStructSize + 0, sizeof(double));
    std::memcpy(&angle_rad, raw + i * kModuleStructSize + 8, sizeof(double));
    if (!std::isfinite(velocity_mps) || !std::isfinite(angle_rad)) {
      continue;
    }

    angle_rad += chassis_rotation_rad;
    if (velocity_mps < 0.0) {
      angle_rad += kPi;
      velocity_mps = -velocity_mps;
    }

    const double clamped_mps = std::min(velocity_mps, kMaxArrowVelocityMps);
    out.wheels[i].has_arrow = true;
    out.wheels[i].angle_rad = angle_rad;
    out.wheels[i].arrow_length =
        out.circle_radius +
        static_cast<float>(clamped_mps / kMaxArrowVelocityMps) * out.circle_radius;
    out.wheels[i].arrow = arrow_geometry(out.wheels[i].pos.x, out.wheels[i].pos.y, angle_rad,
                                         out.wheels[i].arrow_length);
  }

  return out;
}

// Grows `bounds` (tracked via `has_any`, since an uninitialized lv_area_t
// has no meaningful "empty" value to start a min/max accumulation from)
// to include point (x, y).
void accumulate_point(lv_area_t &bounds, bool &has_any, float x, float y) {
  const int32_t xi = static_cast<int32_t>(std::lround(x));
  const int32_t yi = static_cast<int32_t>(std::lround(y));
  if (!has_any) {
    bounds.x1 = bounds.x2 = xi;
    bounds.y1 = bounds.y2 = yi;
    has_any = true;
    return;
  }
  bounds.x1 = std::min(bounds.x1, xi);
  bounds.y1 = std::min(bounds.y1, yi);
  bounds.x2 = std::max(bounds.x2, xi);
  bounds.y2 = std::max(bounds.y2, yi);
}

// Bounds one draw_arrow() call by a square of half-side length*1.4
// around its origin, rather than duplicating draw_arrow()'s own
// back-corner trig here too -- length*1.0 covers the shaft/tip, plus
// draw_arrow()'s kHeadLengthFrac (0.4) covers the arrowhead's backward
// sweep from the tip. Always at least as big as the true footprint,
// which is what a bounding box for invalidation needs: a region that's
// slightly larger than necessary just costs a little extra redraw time,
// one that's too small leaves stale pixels on screen.
void accumulate_arrow(lv_area_t &bounds, bool &has_any, const Point &origin, float length) {
  if (length <= 0.0f) {
    return;
  }
  constexpr float kArrowBoundsFactor = 1.4f;
  const float reach = length * kArrowBoundsFactor;
  accumulate_point(bounds, has_any, origin.x - reach, origin.y - reach);
  accumulate_point(bounds, has_any, origin.x + reach, origin.y + reach);
}

// Conservative bounding box of everything a DiagramLayout would draw --
// sized in poll() instead of invalidating this widget's entire grid
// cell every redraw (see NT4SwerveChassis::poll()'s comment for why that
// mattered enough to bother: this widget's cell can be a large fraction
// of the whole 320x172 panel).
lv_area_t diagram_bounds(const DiagramLayout &layout) {
  lv_area_t bounds{};
  bool has_any = false;

  for (const Point &corner : layout.square_corners) {
    accumulate_point(bounds, has_any, corner.x, corner.y);
  }
  accumulate_arrow(bounds, has_any, layout.forward_origin, layout.square_half_side);

  for (const WheelLayout &wheel : layout.wheels) {
    accumulate_point(bounds, has_any, wheel.pos.x - layout.circle_radius,
                     wheel.pos.y - layout.circle_radius);
    accumulate_point(bounds, has_any, wheel.pos.x + layout.circle_radius,
                     wheel.pos.y + layout.circle_radius);
    if (wheel.has_arrow) {
      accumulate_arrow(bounds, has_any, wheel.pos, wheel.arrow_length);
    }
  }

  // Covers kStrokeWidth (drawn centered on each computed point/edge)
  // plus a rounding-error pixel from the std::lround() calls above and
  // in the actual drawing code.
  constexpr int32_t kBoundsPad = kStrokeWidth / 2 + 2;
  bounds.x1 -= kBoundsPad;
  bounds.y1 -= kBoundsPad;
  bounds.x2 += kBoundsPad;
  bounds.y2 += kBoundsPad;
  return bounds;
}

}  // namespace

// The layout draw() paints, and the widget area it was computed for. poll()
// replaces it each time it invalidates (after invalidating the old one's
// bounds too); draw() only recomputes it when the area has changed. See
// draw() for why.
// GCC objects to a TU-local type inside a member of an externally linked class; DrawCache is
// defined and used only in this file, so nothing can see two different layouts.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsubobject-linkage"
#endif
struct NT4SwerveChassis::DrawCache {
  DiagramLayout layout;
  lv_area_t area{};
  bool valid = false;
};
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

// ============================================================================
// Constructor
// ============================================================================

NT4SwerveChassis::NT4SwerveChassis(lv_obj_t *parent, const char *topic) : cache_(new DrawCache) {
  nt4_copy_topic_name(topic_, topic);

  // Not a constructor parameter: the pose is the swerve source's sibling topic for chassis
  // rotation (see the class header comment). The page is rebuilt if the source changes.
  nt4_copy_topic_name(pose_topic_, swerve_source_pose_topic());

  object_ = lv_obj_create(parent);
  lv_obj_remove_style_all(object_);
  // Sized by its grid cell -- see mounted_page.cpp's mount(), which
  // uses LV_GRID_ALIGN_STRETCH for this widget type specifically so it
  // fills however much space its (possibly multi-row) cell has, rather
  // than the LV_SIZE_CONTENT natural-size behavior every other NT4
  // widget class here relies on.
  lv_obj_add_event_cb(object_, draw_event_cb, LV_EVENT_DRAW_MAIN_END, this);
}

NT4SwerveChassis::~NT4SwerveChassis() = default;

// ============================================================================
// Poll
// ============================================================================

void NT4SwerveChassis::poll() {
  // Each topic is read only when something has been stored since the last
  // look (see generation_'s declaration); the memcmp still catches a
  // republished identical value, which needs no redraw.
  const uint32_t generation = nt4_value_generation_ref(&ref_, topic_);
  if (generation != generation_) {
    generation_ = generation;
    uint8_t incoming[kArraySize];
    size_t incoming_len = 0;
    if (nt4_get_raw_ref(&ref_, topic_, incoming, sizeof(incoming), &incoming_len) &&
        incoming_len >= kArraySize &&
        (!has_value_ || std::memcmp(incoming, raw_, kArraySize) != 0)) {
      std::memcpy(raw_, incoming, kArraySize);
      has_value_ = true;
      redraw_pending_ = true;
    }
  }

  const uint32_t pose_generation = nt4_value_generation_ref(&pose_ref_, pose_topic_);
  if (pose_generation != pose_generation_) {
    pose_generation_ = pose_generation;
    uint8_t pose_incoming[kPoseStructSize];
    size_t pose_incoming_len = 0;
    if (nt4_get_raw_ref(&pose_ref_, pose_topic_, pose_incoming, sizeof(pose_incoming),
                        &pose_incoming_len) &&
        pose_incoming_len >= kPoseStructSize &&
        (!has_pose_ || std::memcmp(pose_incoming, pose_raw_, kPoseStructSize) != 0)) {
      std::memcpy(pose_raw_, pose_incoming, kPoseStructSize);
      has_pose_ = true;
      redraw_pending_ = true;
    }
  }

  if (!redraw_pending_) {
    // Nothing new relative to what's already drawn, and no earlier
    // change is still waiting out the rate limit below.
    return;
  }

  // raw_/pose_raw_ are already updated (above, or on an earlier call)
  // to whatever's newest -- but don't necessarily redraw yet. While
  // the robot is actually driving, both topics can change on
  // essentially every ~4ms (250Hz) NT4 update, and this widget's
  // redraw is expensive (many lv_draw_rect() calls per arrow, see
  // draw()'s header comment for why line/triangle aren't used
  // instead) -- redrawing at that rate starved src/main.cpp's
  // single-threaded main loop of time to service NT4's TCP receive
  // buffer, overflowing NT4_RX_BUF and forcing a disconnect. A human
  // can't perceive updates faster than kMinRedrawIntervalMs anyway, so
  // coalescing them costs nothing visible. redraw_pending_ staying set
  // across a throttled call (rather than being cleared unconditionally
  // here) is what guarantees the eventual redraw still happens even if
  // nothing changes again before the rate limit opens up -- otherwise
  // the last update before a throttled window closes could go
  // undrawn forever.
  // ~30 Hz, because a too-fast redraw starves NT4 into disconnects:
  // - LCD147: with its DMA flush, 33 ms passes sustained drive tests.
  // - AMOLED164: culling per strip and caching the layout (see draw())
  //   keep a redraw at ~20 ms of LVGL time, so the widget holds the full
  //   30 Hz with NT4 stable under 250 Hz swerve telemetry.
  // Don't raise this without repeated (not single-trial -- run-to-run
  // variance here is real) sustained drive tests on both boards.
#ifndef NT4_SWERVE_MIN_REDRAW_MS  // overridden only by the promo-video renderer (tools/promo)
#define NT4_SWERVE_MIN_REDRAW_MS 33
#endif
  constexpr uint32_t kMinRedrawIntervalMs = NT4_SWERVE_MIN_REDRAW_MS;
  const uint32_t now_ms = uptime_ms();
  if (has_drawn_once_ && now_ms - last_redraw_ms_ < kMinRedrawIntervalMs) {
    return;
  }

  redraw_pending_ = false;
  has_drawn_once_ = true;
  last_redraw_ms_ = now_ms;

#if NT4_TOPIC_AGE_TRACKING
  // Measures display lag against a dashboard like Glass, which reads
  // the same NT instance in-process (zero network hop), so some gap is structurally
  // unavoidable; this measures the part actually attributable to this
  // board's own pipeline instead of guessing. Trace-channel only
  // (debug_log.h's UDP-only, no-UART channel), safe at this call
  // rate. This measurement and its underlying per-topic timestamps are
  // compiled out by default. Enable them with
  // -DCANARY_NT4_TOPIC_AGE_TRACKING=ON when investigating lag.
  //
  // Two different numbers, answering two different questions:
  //   age_ms   -- how old is the freshest value already on this
  //               board, right now, as it's about to be drawn. Only
  //               covers this board's own redraw cadence; blind to
  //               anything that delayed the value getting here in the
  //               first place (network/USB-level buffering or
  //               retransmission upstream of nt4_recv()).
  //   drift_ms -- whether this board's receive cadence is keeping
  //               pace with the source over time, using the value's
  //               own wire timestamp (the publishing robot/sim's
  //               clock, not this board's or the server's -- see
  //               nt4_get_source_timestamp_us()'s doc comment).
  //               Tracked as a running minimum of (this board's clock
  //               - the source's clock) rather than a single anchor
  //               locked from the first sample -- see min_offset_ms_'s
  //               doc comment (.h) for why a fixed anchor is
  //               fragile. Reported drift is each sample's raw
  //               offset minus that best-ever-seen baseline: always
  //               >= 0, and trending upward over a session means this
  //               board is genuinely falling behind the source, not
  //               just occasionally drawing a slightly-stale frame. A
  //               few ms of drift here is normal independent-
  //               oscillator clock skew (even a generous 100ppm
  //               crystal only accounts for ~2ms over 20 seconds);
  //               anything reaching the hundreds of ms or more cannot
  //               be explained by clock skew alone.
  uint32_t topic_updated_ms = 0;
  if (nt4_get_updated_ms(topic_, &topic_updated_ms)) {
    uint64_t source_timestamp_us = 0;
    if (nt4_get_source_timestamp_us(topic_, &source_timestamp_us)) {
      const double source_ms = static_cast<double>(source_timestamp_us) / 1000.0;
      const double raw_offset_ms = static_cast<double>(now_ms) - source_ms;
      if (!has_min_offset_ms_ || raw_offset_ms < min_offset_ms_) {
        min_offset_ms_ = raw_offset_ms;
        has_min_offset_ms_ = true;
      }
      const long drift_ms = std::lround(raw_offset_ms - min_offset_ms_);
      debug_log_trace_linef("[NT4SwerveChassis] age_ms=%lu drift_ms=%ld",
                            (unsigned long)(now_ms - topic_updated_ms), drift_ms);
    } else {
      debug_log_trace_linef("[NT4SwerveChassis] age_ms=%lu",
                            (unsigned long)(now_ms - topic_updated_ms));
    }
  }
#endif

  // Invalidate only the region this redraw will actually touch,
  // instead of the whole object -- this widget's grid cell (see
  // mounted_page.cpp's LV_GRID_ALIGN_STRETCH for kNT4SwerveChassis)
  // can be a large fraction of the whole 320x172 panel, while the
  // diagram itself is usually much smaller (e.g. barely moving at
  // all while the chassis rotates slowly), so pushing only the
  // changed pixels over SPI instead of the full cell directly cuts
  // per-redraw DMA transfer time.
  //
  // compute_diagram_layout() is called here with the exact same
  // inputs (area, has_pose_/pose_raw_, has_value_/raw_) that draw()
  // will call it with moments later in this same main-loop iteration
  // (nothing mutates them in between -- see src/main.cpp's main loop,
  // which runs page_manager_poll() then lv_timer_handler() back to
  // back) -- so the bounding box computed here is guaranteed to match
  // what draw() actually renders, not an earlier/stale guess at it.
  lv_area_t area;
  lv_obj_get_coords(object_, &area);
  const DiagramLayout layout = compute_diagram_layout(area, has_pose_, pose_raw_, has_value_, raw_);
  DrawCache &cache = *cache_;
  if (!layout.valid) {
    // Shouldn't happen in practice (the grid always gives this
    // widget a real cell) -- fall back to the old whole-object
    // behavior rather than sizing a bounding box for nothing.
    lv_obj_invalidate(object_);
    cache.valid = false;
    return;
  }

  lv_area_t invalidate_area = diagram_bounds(layout);
  if (cache.valid) {
    // Unioned with the layout already on screen (or already queued to
    // be painted) -- otherwise a shape that moves or shrinks (the
    // chassis rotating, a wheel arrow getting shorter as it slows)
    // would leave its old pixels un-repainted: LVGL only redraws the
    // area actually invalidated, so the old footprint has to be
    // covered too, not just the new one.
    const lv_area_t old_bounds = diagram_bounds(cache.layout);
    invalidate_area.x1 = std::min(invalidate_area.x1, old_bounds.x1);
    invalidate_area.y1 = std::min(invalidate_area.y1, old_bounds.y1);
    invalidate_area.x2 = std::max(invalidate_area.x2, old_bounds.x2);
    invalidate_area.y2 = std::max(invalidate_area.y2, old_bounds.y2);
  }
  lv_obj_invalidate_area(object_, &invalidate_area);

  // Exactly what draw() will paint -- see draw().
  cache.layout = layout;
  cache.area = area;
  cache.valid = true;
}

// ============================================================================
// Draw
// ============================================================================

void NT4SwerveChassis::draw_event_cb(lv_event_t *e) {
  auto *self = static_cast<NT4SwerveChassis *>(lv_event_get_user_data(e));
  self->draw(e);
}

void NT4SwerveChassis::draw(lv_event_t *e) const {
  lv_layer_t *layer = lv_event_get_layer(e);

  lv_area_t area;
  lv_obj_get_coords(object_, &area);

  // Paints the layout poll() sized its invalidation for, not one freshly
  // computed from raw_/pose_raw_. Two reasons:
  // - LVGL calls this once per strip of the redraw (see
  //   lv_stamped_draw.h's clip-aware primitives),
  //   and the layout's double-precision trig is emulated on this MCU, so
  //   recomputing it per strip was a large share of each redraw.
  // - poll() keeps overwriting raw_/pose_raw_ on throttled calls, and
  //   LVGL renders on its own refresh timer, not necessarily in the same
  //   main-loop iteration -- so a fresh layout could paint geometry the
  //   invalidated region wasn't sized for, and LVGL would clip it away.
  // Recomputed only when the widget's area has changed (first render, or
  // a resize/rotation -- both of which invalidate the whole widget); the
  // result is cached so poll() erases exactly what was painted.
  DrawCache &cache = *cache_;
  if (!cache.valid || cache.area.x1 != area.x1 || cache.area.y1 != area.y1 ||
      cache.area.x2 != area.x2 || cache.area.y2 != area.y2) {
    cache.layout = compute_diagram_layout(area, has_pose_, pose_raw_, has_value_, raw_);
    cache.area = area;
    cache.valid = cache.layout.valid;
  }
  if (!cache.valid) {
    return;
  }
  const DiagramLayout &layout = cache.layout;

  // ------------------------------------------------------------------------
  // Chassis square outline -- 4 corners rotated by chassis_rotation_rad
  // and connected by thick-line edges (lv_draw_rect can't draw a
  // rotated rectangle border directly, see lv_stamped_draw.h
  // for the primitive's details
  // for why this uses that instead of lv_draw_line()).
  // ------------------------------------------------------------------------

  for (size_t i = 0; i < 4; ++i) {
    draw_thick_line(layer, layout.square_corners[i], layout.square_corners[(i + 1) % 4],
                    static_cast<float>(kStrokeWidth), lv_theme_canary::text_secondary());
  }

  // ------------------------------------------------------------------------
  // Chassis-forward arrow. Unlike the wheel arrows below (whose base
  // sits at the wheel's center, per spec), this one is centered on the
  // chassis: its midpoint, not its base, is the square's center, so
  // its base starts square_half_side/2 short of center and its tip
  // still just reaches the front edge -- both the base's offset from
  // center and the direction it points are rotated by
  // chassis_rotation_rad, same as the square.
  // ------------------------------------------------------------------------

  draw_arrow(layer, layout.forward_arrow, lv_theme_canary::accent());

  lv_draw_rect_dsc_t circle_dsc;
  lv_draw_rect_dsc_init(&circle_dsc);
  circle_dsc.bg_opa = LV_OPA_TRANSP;
  circle_dsc.border_color = lv_theme_canary::text_secondary();
  circle_dsc.border_opa = LV_OPA_COVER;
  circle_dsc.border_width = kStrokeWidth;
  circle_dsc.radius = LV_RADIUS_CIRCLE;

  for (size_t i = 0; i < kModuleCount; ++i) {
    const WheelLayout &wheel = layout.wheels[i];

    lv_area_t circle_area;
    circle_area.x1 = static_cast<int32_t>(std::lround(wheel.pos.x - layout.circle_radius));
    circle_area.y1 = static_cast<int32_t>(std::lround(wheel.pos.y - layout.circle_radius));
    circle_area.x2 = static_cast<int32_t>(std::lround(wheel.pos.x + layout.circle_radius));
    circle_area.y2 = static_cast<int32_t>(std::lround(wheel.pos.y + layout.circle_radius));
    lv_draw_rect(layer, &circle_dsc, &circle_area);

    if (wheel.has_arrow) {
      draw_arrow(layer, wheel.arrow, lv_theme_canary::accent());
    }
  }
}

lv_obj_t *NT4SwerveChassis::object() const {
  return object_;
}
