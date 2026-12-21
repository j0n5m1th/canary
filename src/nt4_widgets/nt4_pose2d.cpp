#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_pose2d.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"
#include "widgets/lv_theme_canary.h"

namespace {

// WPILib's Pose2d struct schema: Translation2d (x, y as float64 meters,
// offsets 0 and 8) followed by Rotation2d (value as float64 radians,
// offset 16) -- 24 bytes total.
constexpr size_t kPose2dStructSize = 24;

constexpr double kRadiansToDegrees = 180.0 / 3.14159265358979323846;

}  // namespace

// ============================================================================
// Constructor
// ============================================================================

NT4Pose2d::NT4Pose2d(lv_obj_t *parent, const char *key, const char *topic, Options opts)
    : value_(parent, key, "--"), gate_(opts.poll_rate_limit_ms) {
  // kKeyLeftValueRightMultiline, not kKeyLeftValueRight: the latter
  // pins value_label_ to a single line for ellipsis truncation, which
  // would cut off this widget's additional component lines -- this
  // widget's value is always exactly three short, fixed-format lines
  // (see poll()), so there's nothing unbounded to truncate against;
  // it just needs the same right-justified placement as
  // NT4NumericKeyValue/NT4StringKeyValue.
  value_.set_layout(LVKeyValue::Layout::kKeyLeftValueRightMultiline);
  value_.set_content_padding(8);
  lv_obj_add_event_cb(value_.object(), on_size_changed, LV_EVENT_SIZE_CHANGED, this);

  gate_.set(topic);
}

// ============================================================================
// Poll
// ============================================================================

void NT4Pose2d::poll() {
  if (!gate_.ready()) {
    return;
  }

  uint8_t raw[kPose2dStructSize];
  size_t raw_len = 0;
  if (!gate_.topic().get_raw(raw, sizeof(raw), &raw_len) || raw_len < kPose2dStructSize) {
    return;
  }

  // Field order/unit conversion confirmed against a live NT4
  // simulation server: its /.schema/struct:Pose2d schema matches
  // (Translation2d translation; Rotation2d rotation), and a decoded
  // /DriveState/Pose value lined up with the same robot's
  // /Pose/robotPose (Field2d) topic.
  double x_m = 0.0;
  double y_m = 0.0;
  double rotation_rad = 0.0;
  std::memcpy(&x_m, raw + 0, sizeof(double));
  std::memcpy(&y_m, raw + 8, sizeof(double));
  std::memcpy(&rotation_rad, raw + 16, sizeof(double));

  x_m_ = x_m;
  y_m_ = y_m;
  rotation_deg_ = rotation_rad * kRadiansToDegrees;
  has_pose_ = true;
  relayout(false);
}

// ============================================================================
// Layout
// ============================================================================

// Three lines, two, or one. "\xC2\xB0" is the degree sign's UTF-8 encoding (U+00B0), spelled as an escape
// rather than a literal in this source file so the emitted bytes don't depend on its encoding -- LVGL decodes
// UTF-8 by default (see LV_TXT_ENC in lv_conf.h). Units for x/y are omitted (implied meters).
void NT4Pose2d::format(lv_pose_layout::Variant variant, char *out, size_t out_size) const {
  if (!has_pose_) {
    std::snprintf(out, out_size, "--");
    return;
  }
  switch (variant) {
    case lv_pose_layout::Variant::k3Line:
      std::snprintf(out, out_size, "x:%.2f\ny:%.2f\nrot:%.0f\xC2\xB0", x_m_, y_m_, rotation_deg_);
      break;
    case lv_pose_layout::Variant::k2Line:
      std::snprintf(out, out_size, "x:%.2f  y:%.2f\nrot:%.0f\xC2\xB0", x_m_, y_m_, rotation_deg_);
      break;
    case lv_pose_layout::Variant::k1Line:
      std::snprintf(out, out_size, "x:%.2f y:%.2f rot:%.0f\xC2\xB0", x_m_, y_m_, rotation_deg_);
      break;
  }
}

namespace {

const lv_font_t *tier_font(int tier) {
  switch (tier) {
    case 0:
      return lv_theme_canary::font_prominent();
    case 1:
      return lv_theme_canary::font_normal();
    case 2:
      return lv_theme_canary::font_small();
    default:
      return &lv_font_montserrat_14;
  }
}

}  // namespace

void NT4Pose2d::on_size_changed(lv_event_t *event) {
  static_cast<NT4Pose2d *>(lv_event_get_user_data(event))->relayout(true);
}

void NT4Pose2d::relayout(bool force) {
  lv_obj_t *root = value_.object();
  const int32_t cw = lv_obj_get_content_width(root);
  const int32_t ch = lv_obj_get_content_height(root);
  if (cw <= 0 || ch <= 0) {
    return;  // not sized yet (the page manager sizes a widget after building it)
  }

  lv_point_t key_size;
  lv_text_get_size(&key_size, lv_label_get_text(value_.key_label()), lv_theme_canary::font_normal(),
                   0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  const lv_pose_layout::Plan plan =
      lv_pose_layout::plan(cw, ch, key_size.x, [this](lv_pose_layout::Variant variant, int tier) {
        char text[64];
        format(variant, text, sizeof(text));
        lv_point_t size;
        lv_text_get_size(&size, text, tier_font(tier), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        return lv_pose_layout::Size{size.x, size.y};
      });

  // The text depends on the variant, so it is set on every value; the structure only when the plan or
  // the card changed.
  char text[64];
  format(plan.variant, text, sizeof(text));
  value_.set_value(text);
  if (!force && has_plan_ && plan == plan_ && cw == laid_out_w_ && ch == laid_out_h_) {
    return;
  }
  plan_ = plan;
  has_plan_ = true;
  laid_out_w_ = cw;
  laid_out_h_ = ch;
  apply(plan);
}

void NT4Pose2d::apply(const lv_pose_layout::Plan &plan) {
  using lv_pose_layout::Form;

  lv_obj_t *root = value_.object();
  lv_obj_t *key = value_.key_label();
  lv_obj_t *value = value_.value_label();
  const bool stacked = plan.form == Form::kStacked || plan.form == Form::kValueOnly;

  value_.set_key_font(stacked ? lv_theme_canary::font_small() : lv_theme_canary::font_normal());
  value_.set_value_font(tier_font(plan.tier));
  if (plan.form == Form::kValueOnly) {
    lv_obj_add_flag(key, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(key, LV_OBJ_FLAG_HIDDEN);
  }

  if (stacked) {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(root, 0, 0);
    lv_obj_set_flex_grow(key, 0);
    lv_obj_set_flex_grow(value, 0);
    lv_obj_set_width(key, LV_PCT(100));
    lv_obj_set_width(value, LV_PCT(100));
    lv_obj_set_style_text_align(key, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
  } else {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(root, lv_pose_layout::kGapPx, 0);
    lv_obj_set_flex_grow(key, 0);
    lv_obj_set_width(key, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(key, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_flex_grow(value, 1);
    lv_obj_set_width(value, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
  }
}

lv_obj_t *NT4Pose2d::object() const {
  return value_.object();
}
