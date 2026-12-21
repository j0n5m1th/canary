#include "widgets/lv_page_indicator.h"

#include "widgets/lv_inert.h"
#include "widgets/lv_theme_canary.h"

namespace {

constexpr int32_t kDotSize = 10;
constexpr int32_t kDotGap = 8;
constexpr int32_t kTierBarWidth = 6;
constexpr int32_t kTierBarHeight = 22;
constexpr int32_t kTierBarGap = 6;
// Gap between the pill and the safe-area edge, so it floats clear of the
// panel's bottom edge rather than touching the inset line.
constexpr int32_t kEdgeMargin = 4;

lv_obj_t *make_chip(lv_obj_t *parent, int32_t width, int32_t height) {
  lv_obj_t *chip = lv_obj_create(parent);
  lv_obj_remove_style_all(chip);
  lv_obj_make_inert(chip);
  lv_obj_set_size(chip, width, height);
  lv_obj_set_style_radius(chip, LV_RADIUS_CIRCLE, 0);
  lv_obj_add_style(chip, &lv_theme_canary::divider_fill_style(), 0);
  return chip;
}

}  // namespace

LVPageIndicator::LVPageIndicator(lv_obj_t *parent, int32_t inset_px) {
  pill_ = lv_obj_create(parent);
  lv_obj_remove_style_all(pill_);
  lv_obj_make_inert(pill_);
  lv_obj_set_size(pill_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(pill_, lv_theme_canary::surface(), 0);
  lv_obj_set_style_bg_opa(pill_, LV_OPA_90, 0);
  lv_obj_set_style_border_color(pill_, lv_theme_canary::divider(), 0);
  lv_obj_set_style_border_width(pill_, 1, 0);
  lv_obj_set_style_radius(pill_, 14, 0);
  lv_obj_set_style_pad_hor(pill_, 14, 0);
  lv_obj_set_style_pad_ver(pill_, 8, 0);
  lv_obj_set_style_pad_row(pill_, 6, 0);
  lv_obj_set_flex_flow(pill_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(pill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_align(pill_, LV_ALIGN_BOTTOM_MID, 0, -(inset_px + kEdgeMargin));

  name_label_ = lv_label_create(pill_);
  lv_obj_add_style(name_label_, &lv_theme_canary::key_style(), 0);
  lv_obj_set_style_text_color(name_label_, lv_theme_canary::text_primary(), 0);
  lv_label_set_text_static(name_label_, name_text_);

  dot_row_ = lv_obj_create(pill_);
  lv_obj_remove_style_all(dot_row_);
  lv_obj_make_inert(dot_row_);
  lv_obj_set_size(dot_row_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_column(dot_row_, kDotGap, 0);
  lv_obj_set_flex_flow(dot_row_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(dot_row_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (size_t i = 0; i < lv_page_indicator::kMaxDots; ++i) {
    dots_[i] = make_chip(dot_row_, kDotSize, kDotSize);
    lv_obj_add_flag(dots_[i], LV_OBJ_FLAG_HIDDEN);
  }

  tier_column_ = lv_obj_create(parent);
  lv_obj_remove_style_all(tier_column_);
  lv_obj_make_inert(tier_column_);
  lv_obj_set_size(tier_column_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_row(tier_column_, kTierBarGap, 0);
  lv_obj_set_flex_flow(tier_column_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(tier_column_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_align(tier_column_, LV_ALIGN_RIGHT_MID, -inset_px, 0);
  for (size_t i = 0; i < lv_page_indicator::kMaxTiers; ++i) {
    tier_bars_[i] = make_chip(tier_column_, kTierBarWidth, kTierBarHeight);
    lv_obj_add_flag(tier_bars_[i], LV_OBJ_FLAG_HIDDEN);
  }

  lv_obj_add_flag(pill_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(tier_column_, LV_OBJ_FLAG_HIDDEN);
}

LVPageIndicator::~LVPageIndicator() {
  if (pill_ != nullptr) {
    lv_obj_delete(pill_);
  }
  if (tier_column_ != nullptr) {
    lv_obj_delete(tier_column_);
  }
}

void LVPageIndicator::apply_opacity(uint8_t opacity) {
  opacity_ = opacity;
  lv_obj_set_style_opa(pill_, opacity, 0);
  lv_obj_set_style_opa(tier_column_, opacity, 0);
}

void LVPageIndicator::show(const char *page_key, size_t page_index, size_t page_count, size_t tier,
                           const bool *tier_present, size_t tier_count, uint32_t now_ms) {
  using namespace lv_page_indicator;

  lv_page_indicator::format_name(page_key, name_text_, sizeof(name_text_));
  lv_label_set_text_static(name_label_, name_text_);

  visible_dots_ = dot_count(page_count);
  const size_t lit = active_dot(page_index, page_count);
  for (size_t i = 0; i < kMaxDots; ++i) {
    if (i >= visible_dots_) {
      lv_obj_add_flag(dots_[i], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_remove_flag(dots_[i], LV_OBJ_FLAG_HIDDEN);
    // Remove both styles first (removing one that isn't attached is harmless)
    // so we don't accumulate styles as the lit dot changes.
    lv_obj_remove_style(dots_[i], &lv_theme_canary::accent_fill_style(), 0);
    lv_obj_remove_style(dots_[i], &lv_theme_canary::divider_fill_style(), 0);
    lv_obj_add_style(
        dots_[i],
        i == lit ? &lv_theme_canary::accent_fill_style() : &lv_theme_canary::divider_fill_style(),
        0);
  }

  // Tier bars only mean something when there is another tier to swipe to.
  const size_t usable_tiers = tier_count < kMaxTiers ? tier_count : kMaxTiers;
  size_t present = 0;
  for (size_t i = 0; tier_present != nullptr && i < usable_tiers; ++i) {
    present += tier_present[i] ? 1 : 0;
  }
  visible_tiers_ = present >= 2 ? present : 0;
  for (size_t i = 0; i < kMaxTiers; ++i) {
    const bool shown = visible_tiers_ != 0 && i < usable_tiers && tier_present[i];
    if (!shown) {
      lv_obj_add_flag(tier_bars_[i], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_remove_flag(tier_bars_[i], LV_OBJ_FLAG_HIDDEN);
    // Remove both styles first (removing one that isn't attached is harmless)
    // so we don't accumulate styles as the lit tier changes.
    lv_obj_remove_style(tier_bars_[i], &lv_theme_canary::accent_fill_style(), 0);
    lv_obj_remove_style(tier_bars_[i], &lv_theme_canary::divider_fill_style(), 0);
    lv_obj_add_style(
        tier_bars_[i],
        i == tier ? &lv_theme_canary::accent_fill_style() : &lv_theme_canary::divider_fill_style(),
        0);
  }

  shown_at_ms_ = now_ms;
  visible_ = true;
  apply_opacity(255);
  lv_obj_remove_flag(pill_, LV_OBJ_FLAG_HIDDEN);
  if (visible_tiers_ != 0) {
    lv_obj_remove_flag(tier_column_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(tier_column_, LV_OBJ_FLAG_HIDDEN);
  }
}

void LVPageIndicator::hide() {
  if (!visible_) {
    return;
  }
  visible_ = false;
  opacity_ = 0;
  lv_obj_add_flag(pill_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(tier_column_, LV_OBJ_FLAG_HIDDEN);
}

void LVPageIndicator::poll(uint32_t now_ms) {
  if (!visible_) {
    return;
  }
  // Unsigned subtraction keeps this correct across a tick-counter wrap.
  const uint32_t elapsed = now_ms - shown_at_ms_;
  if (lv_page_indicator::is_expired(elapsed)) {
    hide();
    return;
  }
  const uint8_t target = lv_page_indicator::opacity_at(elapsed);
  if (target != opacity_) {
    apply_opacity(target);
  }
}
