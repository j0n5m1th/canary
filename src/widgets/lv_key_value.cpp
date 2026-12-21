#include "lv_key_value.h"
#include "cstr_copy.h"

#include <cstring>

#include "lv_key_value_format.h"
#include "lv_theme_canary.h"
#include "widgets/lv_card_row.h"

LVKeyValue::LVKeyValue(lv_obj_t *parent, const char *key) {
  create(parent, key);
}

LVKeyValue::LVKeyValue(lv_obj_t *parent, const char *key, const char *initial_value)
    : LVKeyValue(parent, key) {
  set_value(initial_value);
}

LVKeyValue::LVKeyValue(lv_obj_t *parent, const char *key, int32_t initial_value)
    : LVKeyValue(parent, key) {
  set_value(initial_value);
}

LVKeyValue::LVKeyValue(lv_obj_t *parent, const char *key, double initial_value, uint8_t decimals)
    : LVKeyValue(parent, key) {
  decimal_places_ = decimals;

  set_value(initial_value);
}

LVKeyValue::LVKeyValue(lv_obj_t *parent, const char *key, bool initial_value)
    : LVKeyValue(parent, key) {
  set_value(initial_value);
}

LVKeyValue::~LVKeyValue() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
    value_label_ = nullptr;
  }
}

void LVKeyValue::create(lv_obj_t *parent, const char *key) {
  // ------------------------------------------------------------------------
  // Root container: the shared card and key label every Tier-1 readout
  // row starts from (see widgets/lv_card_row.h).
  // ------------------------------------------------------------------------

  const lv_card_row::Row row = lv_card_row::create(parent, key);
  root_ = row.root;
  key_label_ = row.key_label;

  // ------------------------------------------------------------------------
  // Value.
  // ------------------------------------------------------------------------

  value_label_ = lv_label_create(root_);

  // Bind the label to value_text_ once, as static text -- see the
  // member's declaration in lv_key_value.h for why. update_text_if_-
  // changed() only ever overwrites value_text_'s contents afterward, it
  // never re-points the label at a different buffer.
  value_text_[0] = '\0';
  lv_label_set_text_static(value_label_, value_text_);

  // Base/neutral look; set_value(bool) layers value_true_style() or
  // value_false_style() on top of this for boolean values.
  lv_obj_add_style(value_label_, &lv_theme_canary::value_style(), 0);

  // ------------------------------------------------------------------------
  // Put key and value next to each other.
  // ------------------------------------------------------------------------

  lv_card_row::apply_row(root_);
}

// ============================================================================
// Change-detection helper
// ============================================================================

bool LVKeyValue::update_text_if_changed(const char *text) {
  if (std::strcmp(value_text_, text) == 0) {
    return false;
  }

  // Overwrite value_text_ regardless of layout_ -- it's still the
  // change-detection cache compared against above either way.
  // Truncates rather than overruns if a caller ever hands us something
  // longer than kValueTextMax (no current caller does: NT4 strings cap
  // at 128 bytes, formatted numbers are far shorter).
  cstr_copy(value_text_, sizeof(value_text_), text);

  if (layout_ == Layout::kKeyLeftValueRight || layout_ == Layout::kAdaptive) {
    // See set_layout()'s doc comment: LV_LABEL_LONG_MODE_DOTS needs
    // an owned copy of the text, not a pointer into value_text_, so
    // this can't use the static-text path below.
    lv_label_set_text(value_label_, value_text_);
  } else {
    // No lv_label_set_text() call -- no lv_free()/lv_malloc() here,
    // just repointing at the same buffer with new contents.
    lv_label_set_text_static(value_label_, value_text_);
  }

  if (layout_ == Layout::kAdaptive) {
    update_adaptive_layout();  // the value's width decides the form
  }

  return true;
}

void LVKeyValue::set_value(const char *value) {
  update_text_if_changed(value != nullptr ? value : "");
}

// ============================================================================
// Integer
// ============================================================================

void LVKeyValue::set_value(int32_t value) {
  // -2147483648, a unit, NUL.
  char buffer[24];

  if (lv_key_value::format_int(value, buffer, sizeof(buffer)) == 0) {
    return;
  }
  lv_key_value::append_unit(buffer, sizeof(buffer), unit_);

  update_text_if_changed(buffer);
}

void LVKeyValue::set_value(double value) {
  char buffer[64];

  if (lv_key_value::format_double(value, decimal_places_, buffer, sizeof(buffer)) == 0) {
    return;
  }
  lv_key_value::append_unit(buffer, sizeof(buffer), unit_);

  update_text_if_changed(buffer);
}

// ============================================================================
// Boolean
// ============================================================================

void LVKeyValue::set_value(bool value) {
  if (update_text_if_changed(lv_key_value::bool_text(value))) {
    // Remove both candidate overlay styles first (removing a style
    // that isn't attached is a harmless no-op) so a value that keeps
    // flipping doesn't keep accumulating attached styles over time.
    lv_obj_remove_style(value_label_, &lv_theme_canary::value_true_style(), 0);

    lv_obj_remove_style(value_label_, &lv_theme_canary::value_false_style(), 0);

    lv_obj_add_style(
        value_label_,
        value ? &lv_theme_canary::value_true_style() : &lv_theme_canary::value_false_style(), 0);
  }
}

void LVKeyValue::set_decimal_places(uint8_t decimals) {
  decimal_places_ = decimals;
}

void LVKeyValue::set_unit(const char *unit) {
  unit_[0] = '\0';
  if (unit != nullptr) {
    cstr_copy(unit_, sizeof(unit_), unit);
  }
}

// ============================================================================
// Layout
// ============================================================================

void LVKeyValue::set_layout(Layout layout) {
  switch (layout) {
    case Layout::kPacked: {
      lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

      lv_obj_set_flex_grow(key_label_, 0);
      lv_obj_set_flex_grow(value_label_, 0);
      lv_obj_set_width(key_label_, LV_SIZE_CONTENT);
      lv_obj_set_width(value_label_, LV_SIZE_CONTENT);
      break;
    }
    case Layout::kKeyLeftValueRight: {
      lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

      // Key keeps its own natural (left-justified) width and never
      // grows/shrinks; value_label_ claims every pixel root_'s
      // flex row has left over -- root_ typically resolves to its
      // full grid cell width once stretched (see
      // mounted_page.cpp's mount()), so this works at any
      // column span without LVKeyValue needing to know the span
      // itself.
      lv_obj_set_flex_grow(key_label_, 0);
      lv_obj_set_width(key_label_, LV_SIZE_CONTENT);
      lv_obj_set_flex_grow(value_label_, 1);

      lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_RIGHT, 0);

      // LV_LABEL_LONG_MODE_DOTS only ever triggers once the text
      // would need more vertical space than the label's own
      // (resolved) height allows -- an LV_SIZE_CONTENT height just
      // grows to fit wrapped text instead, so it would never look
      // "overflowed" enough to truncate. Capping the label to
      // exactly one line's height is what makes a second line
      // count as overflow.
      const lv_font_t *font = lv_obj_get_style_text_font(value_label_, LV_PART_MAIN);
      const int32_t line_height = lv_font_get_line_height(font);
      lv_obj_set_height(value_label_, line_height);

      // See this method's header comment: a value too long to fit
      // the space value_label_ grew into now truncates with "..."
      // instead of wrapping and growing the row taller.
      lv_label_set_long_mode(value_label_, LV_LABEL_LONG_MODE_DOTS);
      break;
    }
    case Layout::kAdaptive: {
      layout_ = layout;  // before the first plan: update_text_if_changed() reads it
      lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
      update_adaptive_layout();
      return;
    }
    case Layout::kKeyLeftValueRightMultiline: {
      lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

      // Same grow-to-fill-and-right-justify placement as
      // kKeyLeftValueRight (see its own case above), but
      // deliberately no fixed height / LV_LABEL_LONG_MODE_DOTS --
      // see this method's header comment for why: this layout is
      // for a value whose length is already fixed at construction
      // time, so there's nothing to protect against by truncating,
      // and clamping to one line would cut off real content
      // (e.g. NT4Pose2d's rotation line) instead of just an
      // overflow. Each line of a multi-line value right-justifies
      // independently within value_label_'s grown width.
      lv_obj_set_flex_grow(key_label_, 0);
      lv_obj_set_width(key_label_, LV_SIZE_CONTENT);
      lv_obj_set_flex_grow(value_label_, 1);

      lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_RIGHT, 0);
      break;
    }
  }

  layout_ = layout;
}

// ----------------------------------------------------------------------------
// kAdaptive
// ----------------------------------------------------------------------------

void LVKeyValue::on_size_changed(lv_event_t *event) {
  static_cast<LVKeyValue *>(lv_event_get_user_data(event))->update_adaptive_layout();
}

void LVKeyValue::update_adaptive_layout() {
  const int32_t cw = lv_obj_get_content_width(root_);
  const int32_t ch = lv_obj_get_content_height(root_);
  if (cw <= 0 || ch <= 0) {
    return;  // not sized yet (the page manager sizes a widget after building it)
  }

  lv_point_t key_size;
  lv_point_t value_size;
  lv_text_get_size(&key_size, lv_label_get_text(key_label_), lv_theme_canary::font_normal(), 0, 0,
                   LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_text_get_size(&value_size, value_text_, lv_theme_canary::font_prominent(), 0, 0, LV_COORD_MAX,
                   LV_TEXT_FLAG_NONE);

  const lv_key_value_layout::Plan plan =
      lv_key_value_layout::plan(cw, ch, key_size.x, value_size.x);
  if (has_plan_ && plan == plan_ && cw == adaptive_width_) {
    return;
  }
  adaptive_width_ = cw;
  plan_ = plan;
  has_plan_ = true;
  apply_adaptive(plan, cw);
}

void LVKeyValue::apply_adaptive(const lv_key_value_layout::Plan &plan, int32_t cw) {
  using lv_key_value_layout::Form;

  const bool stacked = plan.form == Form::kStacked || plan.form == Form::kValueOnly;
  const lv_font_t *key_font =
      stacked ? lv_theme_canary::font_small() : lv_theme_canary::font_normal();
  const lv_font_t *value_font = plan.tiny_value    ? &lv_font_montserrat_14
                                : plan.small_value ? lv_theme_canary::font_small()
                                : plan.big_value   ? &lv_font_montserrat_28
                                                   : lv_theme_canary::font_prominent();
  lv_obj_set_style_text_font(key_label_, key_font, 0);
  lv_obj_set_style_text_font(value_label_, value_font, 0);
  lv_obj_set_height(key_label_, lv_font_get_line_height(key_font));
  lv_obj_set_height(value_label_, lv_font_get_line_height(value_font));
  lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);
  lv_label_set_long_mode(value_label_, LV_LABEL_LONG_MODE_DOTS);

  if (plan.form == Form::kValueOnly) {
    lv_obj_add_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  }

  if (stacked) {
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(root_, 0, 0);
    lv_obj_set_flex_grow(key_label_, 0);
    lv_obj_set_flex_grow(value_label_, 0);
    lv_obj_set_width(key_label_, LV_PCT(100));
    lv_obj_set_width(value_label_, LV_PCT(100));
    lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_CENTER, 0);
    return;
  }

  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(root_, lv_key_value_layout::kGapPx, 0);
  lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_RIGHT, 0);
  if (plan.form == Form::kRowShortKey) {
    // The value keeps its whole width; the key takes what is left and ends in "...".
    lv_point_t value_size;
    lv_text_get_size(&value_size, value_text_, value_font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_flex_grow(key_label_, 0);
    lv_obj_set_width(key_label_, cw - value_size.x - lv_key_value_layout::kGapPx);
    lv_obj_set_flex_grow(value_label_, 1);
  } else {
    lv_obj_set_flex_grow(key_label_, 0);
    lv_obj_set_width(key_label_, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(value_label_, 1);
  }
}

void LVKeyValue::set_content_padding(int32_t pixels) {
  lv_obj_set_style_pad_all(root_, pixels, 0);
}

lv_obj_t *LVKeyValue::object() const {
  return root_;
}

lv_obj_t *LVKeyValue::key_label() const {
  return key_label_;
}

lv_obj_t *LVKeyValue::value_label() const {
  return value_label_;
}

void LVKeyValue::set_font(const lv_font_t *font) {
  set_key_font(font);
  set_value_font(font);
}

void LVKeyValue::set_key_font(const lv_font_t *font) {
  lv_obj_set_style_text_font(key_label_, font, 0);
}

void LVKeyValue::set_value_font(const lv_font_t *font) {
  lv_obj_set_style_text_font(value_label_, font, 0);
}
