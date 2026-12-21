#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_page_indicator_format.h"

// A transient "where am I" overlay shown after a page change: a pill at the
// bottom center with the page's name and one dot per page in the current tier
// (the lit dot is the page on screen, so a left/right swipe visibly moves it),
// plus a short column of bars at the right edge for the tier (a swipe up/down
// moves between tiers). It holds for lv_page_indicator::kHoldMs, fades, and
// hides itself, so it never sits over live data.
//
// Parented to lv_layer_top(), not the page grid: it survives page switches,
// sits above every widget, and is not placed by the page's grid layout. It is
// not clickable or scrollable, so it never intercepts touch.
//
// The geometry/timing/text rules live in lv_page_indicator_format.h (host
// tested on their own); this class only turns them into LVGL objects.
class LVPageIndicator {
public:
  // `parent` should be lv_layer_top(). `inset_px` keeps the overlay clear of
  // the panel's rounded corners (PAGE_MANAGER_SAFE_AREA_INSET_PX).
  LVPageIndicator(lv_obj_t *parent, int32_t inset_px);
  ~LVPageIndicator();

  LVPageIndicator(const LVPageIndicator &) = delete;
  LVPageIndicator &operator=(const LVPageIndicator &) = delete;

  // Shows the indicator for the page named `page_key`, which is page number
  // `page_index` of `page_count` in swipe tier `tier`. `tier_present[i]` says
  // whether tier i has any page to swipe to; the tier bars are drawn only when
  // two or more tiers do. Restarts the hold timer if already visible.
  void show(const char *page_key, size_t page_index, size_t page_count, size_t tier,
            const bool *tier_present, size_t tier_count, uint32_t now_ms);

  // Hides it immediately (e.g. the page on screen is not a swipe target).
  void hide();

  // Advances the fade and hides it when the hold + fade are over. A single
  // flag test while hidden, so cheap to call from the main loop.
  void poll(uint32_t now_ms);

  bool visible() const {
    return visible_;
  }
  uint8_t opacity() const {
    return opacity_;
  }

  // For tests: the objects the overlay is made of.
  lv_obj_t *pill() const {
    return pill_;
  }
  lv_obj_t *tier_column() const {
    return tier_column_;
  }
  size_t visible_dot_count() const {
    return visible_dots_;
  }
  size_t visible_tier_count() const {
    return visible_tiers_;
  }

private:
  void apply_opacity(uint8_t opacity);

  lv_obj_t *pill_ = nullptr;
  lv_obj_t *name_label_ = nullptr;
  lv_obj_t *dot_row_ = nullptr;
  lv_obj_t *dots_[lv_page_indicator::kMaxDots] = {};
  lv_obj_t *tier_column_ = nullptr;
  lv_obj_t *tier_bars_[lv_page_indicator::kMaxTiers] = {};

  bool visible_ = false;
  uint8_t opacity_ = 0;
  uint32_t shown_at_ms_ = 0;
  size_t visible_dots_ = 0;
  size_t visible_tiers_ = 0;
  char name_text_[lv_page_indicator::kMaxNameChars + 1] = {};
};
