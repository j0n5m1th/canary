#include "uptime_ms.h"
#include "lv_alerts_list.h"

#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "lv_theme_canary.h"

// ============================================================================
// Local helpers
// ============================================================================

namespace {

// Severity color: HIGH gets the theme's error red, MEDIUM its warning
// amber, LOW its neutral info blue (not accent()'s "good/active" green --
// an alert existing at all isn't a "good" state, even at LOW severity).
// An unrecognized level (a PATH message not yet received for this index,
// or a value this client doesn't know how to interpret, both mapped to
// kUnknown by the provider) falls back to the plain secondary text tone
// rather than guessing.
lv_color_t level_color(LVAlertsListLevel level) {
  switch (level) {
    case LVAlertsListLevel::kHigh:
      return lv_theme_canary::danger();
    case LVAlertsListLevel::kMedium:
      return lv_theme_canary::warning();
    case LVAlertsListLevel::kLow:
      return lv_theme_canary::info();
    default:
      return lv_theme_canary::text_secondary();
  }
}

const char *level_tag(LVAlertsListLevel level) {
  switch (level) {
    case LVAlertsListLevel::kHigh:
      return "HIGH";
    case LVAlertsListLevel::kMedium:
      return "MED";
    case LVAlertsListLevel::kLow:
      return "LOW";
    default:
      return "?";
  }
}

}  // namespace

// ============================================================================
// Constructor / destructor
// ============================================================================

LVAlertsList::LVAlertsList(lv_obj_t *parent, LVAlertsListProvider provider,
                           uint32_t poll_rate_limit_ms)
    : rate_limiter_(poll_rate_limit_ms), provider_(provider) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_set_size(root_, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  // Unlike LVGL's grid layout, flex has no "stretch" cross-axis align
  // option (LV_FLEX_ALIGN_* is only START/END/CENTER/SPACE_*) -- filling
  // each row's width has to be done by explicitly sizing every child to
  // LV_PCT(100) below instead, so LV_FLEX_ALIGN_START (the default
  // cross-axis placement) is all that's needed here.
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(root_, 2, 0);
  // The whole point of a variable-length list on a fixed-height panel:
  // more active alerts than fit on screen scroll instead of overflowing
  // or getting silently clipped.
  lv_obj_set_scroll_dir(root_, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(root_, LV_SCROLLBAR_MODE_AUTO);

  // Rows are NOT pre-created here -- see poll()'s own comment: that
  // would make this page's LVGL memory cost the worst case of kMaxRows
  // every time it's shown, instead of however many alerts are actually
  // active at that moment. rows_ is
  // already zero-initialized (see the header), so every slot starts
  // legitimately "not yet constructed."

  placeholder_ = lv_label_create(root_);
  lv_label_set_text(placeholder_, "No active alerts");
  // value_style(), not key_style(): this message IS the page's content
  // when the list is empty, not a label describing something else --
  // the same role a real row's entry.text plays below (also
  // value_style()) once an alert exists. Using key_style() here read
  // visibly smaller/dimmer than every other page's actual content
  // (e.g. Swerve's Pose/Speeds values), even though this line is
  // this page's whole answer to "is anything wrong right now."
  lv_obj_add_style(placeholder_, &lv_theme_canary::value_style(), 0);
}

LVAlertsList::~LVAlertsList() {
  // Delete each row's own C++ wrapper (which lv_obj_delete()s its own
  // LVGL object) before deleting root_ -- doing it in the other order
  // would leave rows_[i] holding an lv_obj_t* that root_'s own delete
  // already freed, which LVKeyValue's destructor would then double-free.
  for (size_t i = 0; i < kMaxRows; ++i) {
    delete rows_[i];
    rows_[i] = nullptr;
  }
  if (root_ != nullptr) {
    lv_obj_delete(root_);  // Also takes placeholder_ with it.
    root_ = nullptr;
    placeholder_ = nullptr;
  }
}

// ============================================================================
// Poll
// ============================================================================

void LVAlertsList::poll() {
  if (!rate_limiter_.ready(uptime_ms())) {
    return;
  }

  // Which alerts to show, and in what order, is the provider's
  // job -- deliberately not this widget's, so the ordering rule lives with
  // the data (src/alerts/alerts_table.c) and can be tested without standing
  // up LVGL. This function is then only about turning that list into rows.
  //
  const size_t shown_count = provider_(shown_, kMaxRows);

  for (size_t i = 0; i < kMaxRows; ++i) {
    if (i >= shown_count) {
      // Never constructed in the first place (this slot's peak
      // demand so far is lower than i) -- nothing to hide.
      if (rows_[i] != nullptr) {
        lv_obj_add_flag(rows_[i]->object(), LV_OBJ_FLAG_HIDDEN);
      }
      continue;
    }

    // Construct this row only the first time it's actually needed,
    // so an activation of this page pays LVGL object/memory cost only
    // for the alerts that exist, not for all kMaxRows slots. Real
    // Systemcore hardware routinely has many at once (CTRE's own
    // Phoenix library registers a handful of its own, stacked on top
    // of anything a robot program adds), which desktop simulation
    // never exercises. Once created, a row is kept
    // (just hidden) rather than destroyed when its alert later
    // becomes inactive -- so the pool only ever grows to match this
    // page's own high-water mark, never repeatedly pays construction
    // cost for the same peak count.
    if (rows_[i] == nullptr) {
      rows_[i] = new LVKeyValue(root_, "", "");
      rows_[i]->set_layout(LVKeyValue::Layout::kKeyLeftValueRight);
      lv_obj_set_width(rows_[i]->object(), LV_PCT(100));
    }

    const LVAlertsListRow &entry = shown_[i];

    // Touch LVGL only when something actually changed. Neither call
    // below is a no-op when repeated with the same data:
    // lv_label_set_text_static() always marks the label for a text
    // refresh (invalidate + size/layout recalc) even for an identical
    // pointer and string, and lv_obj_set_style_text_color() always
    // refreshes the style (invalidate again). Called unconditionally,
    // every visible row was redrawn on every poll (every 200ms) even
    // though alerts almost never change. The value label already diffs
    // itself inside LVKeyValue::set_value().
    char key[kKeyTextMax];
    std::snprintf(key, sizeof(key), "[%s] %s", level_tag(entry.level), entry.id);
    if (std::strcmp(key, key_text_[i]) != 0) {
      std::memcpy(key_text_[i], key, sizeof(key));
      lv_label_set_text_static(rows_[i]->key_label(), key_text_[i]);
    }
    if (!row_level_known_[i] || row_level_[i] != entry.level) {
      lv_obj_set_style_text_color(rows_[i]->key_label(), level_color(entry.level), 0);
      row_level_[i] = entry.level;
      row_level_known_[i] = true;
    }

    rows_[i]->set_value(entry.text);
    lv_obj_clear_flag(rows_[i]->object(), LV_OBJ_FLAG_HIDDEN);
  }

  if (shown_count == 0) {
    lv_obj_clear_flag(placeholder_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(placeholder_, LV_OBJ_FLAG_HIDDEN);
  }
}

lv_obj_t *LVAlertsList::object() const {
  return root_;
}
