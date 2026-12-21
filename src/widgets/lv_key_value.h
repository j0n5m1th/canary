#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_key_value_layout.h"

// A key label and a value label side by side, on the same raised
// card_style() card every widget on the dashboard shares (see
// lv_theme_canary.h) -- the base row used for most plain text/number/
// boolean-as-text values.
class LVKeyValue {
public:
  LVKeyValue(lv_obj_t *parent, const char *key, const char *initial_value);

  LVKeyValue(lv_obj_t *parent, const char *key, int32_t initial_value);

  LVKeyValue(lv_obj_t *parent, const char *key, double initial_value, uint8_t decimals = 2);

  LVKeyValue(lv_obj_t *parent, const char *key, bool initial_value);

  ~LVKeyValue();

  LVKeyValue(const LVKeyValue &) = delete;

  LVKeyValue &operator=(const LVKeyValue &) = delete;

  void set_value(const char *value);

  void set_value(int32_t value);

  void set_value(double value);

  void set_value(bool value);

  void set_decimal_places(uint8_t decimals);

  // A unit appended (verbatim) to every number shown from now on -- " m/s", "%". At most 7 characters;
  // nullptr or "" clears it. Applies to the int32_t and double overloads.
  void set_unit(const char *unit);

  // How the key and value labels share the row's width, set once
  // right after construction (before any real value/grid placement)
  // -- there's no live-updating use case, so this deliberately isn't
  // designed to be toggled back and forth at runtime.
  enum class Layout {
    // Default: both labels at their own natural (LV_SIZE_CONTENT)
    // width, packed together at the row's start, left-justified.
    kPacked,

    // Key at its natural (left-justified) width; the value takes
    // every pixel of row left over, right-justified within that
    // space, truncating with a trailing ellipsis
    // (LV_LABEL_LONG_MODE_DOTS) if it doesn't fit. Works at any
    // row width from a 2-column custom-page widget up to an 8-column
    // one without knowing the column count in advance -- see
    // set_layout()'s own doc comment for how. The standard layout
    // for both NT4NumericKeyValue and NT4StringKeyValue: a numeric
    // reading is usually short enough that this just reads as
    // "key ........ value", and a string of unknown length gets the
    // same right-justify-and-truncate treatment instead of wrapping
    // or silently overflowing the card.
    kKeyLeftValueRight,

    // Same right-justified placement as kKeyLeftValueRight (key
    // left-justified at its natural width, value growing to fill
    // whatever's left), but without the single-line height clamp or
    // ellipsis truncation -- value_label_ keeps its natural
    // (LV_SIZE_CONTENT) height, so an embedded "\n" still renders as
    // more than one full line, each line right-justified within the
    // grown width. For a value whose *length* is fixed/bounded at
    // construction time (so truncation protection isn't needed) but
    // that's more than one line -- currently only NT4Pose2d's
    // "x:...  y:...\n...deg" text.
    kKeyLeftValueRightMultiline,

    // Follows the card's own size (lv_key_value_layout.h): the
    // kKeyLeftValueRight row when it fits, else the key shortens, then
    // moves above the value, then goes away -- the value always stays
    // readable -- and a tall card stacks key over value with a larger
    // value. Used by the custom-page numeric and string kinds, which
    // can be given any footprint.
    kAdaptive,
  };

  // kKeyLeftValueRight and kKeyLeftValueRightMultiline both change
  // value_label()'s sizing/alignment the same way:
  // lv_obj_set_flex_grow(value_label_, 1) claims whatever width root_'s
  // own flex row has left over after key_label_'s natural width, with
  // LV_TEXT_ALIGN_RIGHT so the (possibly shorter) text sits flush
  // against the far edge of that grown box rather than its left edge.
  //
  // Only kKeyLeftValueRight goes further and pins value_label_'s
  // height to exactly one line, so LV_LABEL_LONG_MODE_DOTS has
  // something to overflow against (an LV_SIZE_CONTENT height would
  // just grow to fit wrapped text instead of ever looking "overflowed"
  // enough to truncate) -- appropriate for a value whose length isn't
  // bounded in advance, not for kKeyLeftValueRightMultiline's
  // already-fixed-shape text.
  //
  // LV_LABEL_LONG_MODE_DOTS can't safely truncate a "static" text
  // buffer in place (LVGL logs a warning and silently falls back to
  // wrapping instead -- see lv_label_set_text_static()'s own
  // contract), so kKeyLeftValueRight also switches value_label()'s
  // text updates from the zero-allocation static-text path every other
  // layout uses to a normal (allocating) one -- see
  // update_text_if_changed(). kKeyLeftValueRightMultiline never uses
  // DOTS, so it keeps the zero-allocation path.
  void set_layout(Layout layout);

  // Overrides the card's inner inset on all four sides without changing
  // the widget's grid-cell bounds.
  void set_content_padding(int32_t pixels);

  lv_obj_t *object() const;

  lv_obj_t *key_label() const;

  lv_obj_t *value_label() const;

  void set_font(const lv_font_t *font);

  void set_key_font(const lv_font_t *font);

  void set_value_font(const lv_font_t *font);

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *value_label_ = nullptr;

  // Read by update_text_if_changed(): only kKeyLeftValueRight needs
  // the (allocating) lv_label_set_text() path instead of the default
  // zero-allocation static-text one -- see set_layout()'s own comment.
  Layout layout_ = Layout::kPacked;

  uint8_t decimal_places_ = 2;
  char unit_[8] = {};

  // kAdaptive only.
  lv_key_value_layout::Plan plan_{};
  bool has_plan_ = false;
  int32_t adaptive_width_ = 0;
  void update_adaptive_layout();
  void apply_adaptive(const lv_key_value_layout::Plan &plan, int32_t cw);
  static void on_size_changed(lv_event_t *event);

  // Backing storage for value_label_'s text, set via
  // lv_label_set_text_static() instead of lv_label_set_text(). LVGL
  // never copies or frees a static label's text, so as long as this
  // buffer's address never changes, updating the displayed value only
  // means overwriting these bytes -- no lv_malloc()/lv_free() churn on
  // every poll, which matters for widgets backed by high-frequency NT4
  // topics (e.g. Swerve's OdometryFrequency) that would otherwise
  // reallocate a label's text dozens of times a second out of LVGL's
  // fixed, non-growing memory pool (see LV_MEM_SIZE in lv_conf.h) until
  // it fragments and an allocation fails.
  static constexpr size_t kValueTextMax = 128;
  char value_text_[kValueTextMax] = {};

  // Shared by all four public constructors -- builds the container/key/
  // value labels, leaving decimal_places_ at its in-class default. Each
  // public constructor delegates here and then sets its own initial
  // value (and, for the double overload, its own decimal place count).
  LVKeyValue(lv_obj_t *parent, const char *key);

  void create(lv_obj_t *parent, const char *key);

  // Sets value_label_'s text to text only if it isn't already showing
  // that exact text, so an unchanged value doesn't force LVGL to
  // recopy the string and re-run layout/redraw for nothing. Returns
  // whether the text actually changed, so callers with a secondary
  // side effect keyed off the same change (e.g. set_value(bool)'s
  // color) can skip that too.
  bool update_text_if_changed(const char *text);
};
