#include "lv_connection_splash.h"

#include <cstring>
#include "nothrow_new.h"

#include "lv_theme_canary.h"

namespace {

constexpr int32_t kSpinnerPx = 56;
constexpr uint32_t kSpinnerPeriodMs = 1000;
constexpr uint32_t kSpinnerArcDegrees = 270;

lv_obj_t *make_plain(lv_obj_t *parent) {
  lv_obj_t *obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
  return obj;
}

// Sets a label's text only when it differs: a label redraws on every set, even to the same text.
void set_text_if_changed(lv_obj_t *label, const char *text) {
  if (std::strcmp(lv_label_get_text(label), text) != 0) {
    lv_label_set_text(label, text);
  }
}

}  // namespace

LVConnectionSplash::LVConnectionSplash(lv_obj_t *parent, LVConnectionSplashProvider provider,
                                       uint32_t poll_rate_limit_ms)
    : rate_limiter_(poll_rate_limit_ms), provider_(provider) {
  namespace theme = lv_theme_canary;

  root_ = make_plain(parent);
  lv_obj_set_size(root_, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  // Spinner and the title block, side by side (landscape) or stacked (portrait).
  head_ = make_plain(root_);
  lv_obj_set_size(head_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_align(head_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(head_, 16, 0);
  lv_obj_set_style_pad_row(head_, 4, 0);

  spinner_ = lv_spinner_create(head_);
  lv_spinner_set_anim_params(spinner_, kSpinnerPeriodMs, kSpinnerArcDegrees);
  lv_obj_remove_flag(spinner_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_style(spinner_, &theme::arc_track_style(), LV_PART_MAIN);
  lv_obj_add_style(spinner_, &theme::accent_arc_style(), LV_PART_INDICATOR);

  text_column_ = make_plain(head_);
  lv_obj_set_size(text_column_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(text_column_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(text_column_, 2, 0);

  title_ = lv_label_create(text_column_);
  lv_obj_add_style(title_, &theme::value_style(), 0);
  lv_obj_set_style_text_font(title_, &lv_font_montserrat_28, 0);
  lv_label_set_text(title_, "");

  detail_ = lv_label_create(text_column_);
  lv_obj_add_style(detail_, &theme::text_secondary_style(), 0);
  lv_obj_set_style_text_font(detail_, theme::font_small(), 0);
  lv_label_set_text(detail_, "");

  // One row per candidate server; poll() shows the ones that apply.
  rows_box_ = make_plain(root_);
  lv_obj_set_size(rows_box_, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(rows_box_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(rows_box_, 3, 0);
  for (Row &r : rows_) {
    r.row = make_plain(rows_box_);
    lv_obj_set_size(r.row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(r.row, 6, 0);
    lv_obj_set_style_pad_hor(r.row, 10, 0);
    lv_obj_set_style_pad_row(r.row, 0, 0);
    lv_obj_add_style(r.row, &theme::text_secondary_style(), 0);
    r.name = lv_label_create(r.row);
    r.address = lv_label_create(r.row);
    lv_label_set_text(r.name, "");
    lv_label_set_text(r.address, "");
    lv_obj_add_flag(r.row, LV_OBJ_FLAG_HIDDEN);
  }

  attempt_ = lv_label_create(root_);
  lv_obj_add_style(attempt_, &theme::text_secondary_style(), 0);
  lv_obj_set_style_text_font(attempt_, theme::font_small(), 0);
  // "Attempt 12 - next server in 8 s" is wider than a portrait page: it wraps, centered, instead.
  lv_label_set_long_mode(attempt_, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(attempt_, LV_PCT(100));
  lv_obj_set_style_text_align(attempt_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(attempt_, "");

  hint_ = lv_label_create(root_);
  lv_obj_add_style(hint_, &theme::text_secondary_style(), 0);
  lv_obj_set_style_text_font(hint_, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_align(hint_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(hint_, "");  // poll() sets it (it names the board)

  apply_layout();  // (the real form is picked on the first layout pass, see on_size_changed())
  lv_obj_add_event_cb(root_, &LVConnectionSplash::on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

LVConnectionSplash::~LVConnectionSplash() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);  // Takes every child (and the spinner's animation) with it.
    root_ = nullptr;
  }
}

LVConnectionSplash *LVConnectionSplash::create(lv_obj_t *parent,
                                               LVConnectionSplashProvider provider) {
  return new (kNoThrow) LVConnectionSplash(parent, provider);
}

void LVConnectionSplash::destroy(LVConnectionSplash *splash) {
  delete splash;
}

void LVConnectionSplash::on_size_changed(lv_event_t *e) {
  auto *self = static_cast<LVConnectionSplash *>(lv_event_get_user_data(e));
  if (self != nullptr) {
    self->apply_layout();
  }
}

// Wide cell: spinner beside the title, the server as "name ... address". Narrow cell: spinner
// above the title, the server as name over address in a smaller font so it fits 260 px.
void LVConnectionSplash::apply_layout() {
  namespace theme = lv_theme_canary;

  const int32_t width = lv_obj_get_width(root_);
  stacked_ = is_stacked(width);

  lv_obj_set_size(spinner_, kSpinnerPx, kSpinnerPx);
  lv_obj_set_flex_flow(head_, stacked_ ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
  // Stacked: the title block spans the page and its text is centered in it (a label is only as wide
  // as its text, so centring needs the width); beside the spinner it is as wide as its text, left-aligned.
  lv_obj_set_width(head_, stacked_ ? LV_PCT(100) : LV_SIZE_CONTENT);
  lv_obj_set_width(text_column_, stacked_ ? LV_PCT(100) : LV_SIZE_CONTENT);
  lv_obj_set_width(title_, stacked_ ? LV_PCT(100) : LV_SIZE_CONTENT);
  lv_obj_set_width(detail_, stacked_ ? LV_PCT(100) : LV_SIZE_CONTENT);
  lv_obj_set_style_text_align(title_, stacked_ ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_style_text_align(detail_, stacked_ ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_style_pad_row(root_, stacked_ ? 12 : 6, 0);

  for (Row &r : rows_) {
    if (stacked_) {
      lv_obj_set_flex_flow(r.row, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_flex_align(r.row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    } else {
      lv_obj_set_flex_flow(r.row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(r.row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
    }
    lv_obj_set_style_text_font(r.row, stacked_ ? theme::font_small() : theme::font_normal(), 0);
    lv_obj_set_style_pad_ver(r.row, 4, 0);
  }
}

void LVConnectionSplash::poll() {
  if (!rate_limiter_.ready(lv_tick_get())) {
    return;
  }
  LVConnectionSplashModel model;
  provider_(&model);
  show(model);
}

void LVConnectionSplash::show(const LVConnectionSplashModel &model) {
  namespace fmt = lv_connection_splash;
  namespace theme = lv_theme_canary;

  set_text_if_changed(title_, fmt::title(model));

  char text[fmt::kAttemptMax];
  fmt::detail(model, text, sizeof(text));
  set_text_if_changed(detail_, text);

  fmt::attempt_line(model, text, sizeof(text));
  set_text_if_changed(attempt_, text);

  char hint[fmt::kHintMax];
  fmt::hint(model, stacked_, hint, sizeof(hint));
  set_text_if_changed(hint_, hint);

  const size_t shown = fmt::row_count(model);
  for (size_t i = 0; i < kMaxRows; ++i) {
    Row &r = rows_[i];
    const bool visible = i < shown;
    if (visible != r.shown) {
      r.shown = visible;
      if (visible) {
        lv_obj_remove_flag(r.row, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_add_flag(r.row, LV_OBJ_FLAG_HIDDEN);
      }
    }
    if (!visible) {
      continue;
    }
    char name[fmt::kRowTextMax];
    char address[fmt::kRowTextMax];
    fmt::row_label(model, i, name, sizeof(name));
    fmt::row_address(model, i, address, sizeof(address));
    set_text_if_changed(r.name, name);
    set_text_if_changed(r.address, address);

    // The server being tried gets the "selected" look; the rest stay dim. Restyled only on
    // a change (a style change repaints the row).
    const bool current = fmt::row_is_current(model, i);
    if (current != r.current) {
      r.current = current;
      lv_obj_remove_style(r.row,
                          current ? &theme::text_secondary_style() : &theme::selected_style(), 0);
      lv_obj_add_style(r.row, current ? &theme::selected_style() : &theme::text_secondary_style(),
                       0);
    }
  }
}
