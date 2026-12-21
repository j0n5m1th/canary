#include "lv_selectable.h"

#include <cstdint>
#include <cstring>

#include "lv_click_guard.h"
#include "lv_selectable_layout.h"
#include "lv_theme_canary.h"
#include "widgets/lv_modal_overlay.h"

namespace {

namespace theme = lv_theme_canary;

// ---- styles ------------------------------------------------------------------
// Shared, built on first use: one set of property lists for every row,
// instead of a copy per object out of LVGL's pool. Nothing
// exists until a picker is first opened.

// Local styles struct for this widget, built once
struct LocalStyles {
  lv_style_t row;
  lv_style_t row_pressed;
  lv_style_t tag;
};

LocalStyles g_local_styles;
bool g_local_styles_built = false;

void build_local_styles() {
  if (g_local_styles_built)
    return;
  g_local_styles_built = true;

  // A picker row at rest: transparent, a one-pixel divider under it, 12 px inner padding.
  {
    lv_style_t &s = g_local_styles.row;
    lv_style_init(&s);
    lv_style_set_bg_opa(&s, LV_OPA_TRANSP);
    lv_style_set_radius(&s, 0);
    lv_style_set_border_width(&s, 1);
    lv_style_set_border_side(&s, LV_BORDER_SIDE_BOTTOM);
    lv_style_set_border_color(&s, theme::divider());
    lv_style_set_border_opa(&s, LV_OPA_COVER);
    lv_style_set_pad_left(&s, 12);
    lv_style_set_pad_right(&s, 12);
    lv_style_set_pad_top(&s, 0);
    lv_style_set_pad_bottom(&s, 0);
    lv_style_set_pad_column(&s, 8);
    lv_style_set_text_color(&s, theme::text_primary());
    lv_style_set_text_font(&s, &lv_font_montserrat_24);
  }

  // The finger on a row.
  {
    lv_style_t &s = g_local_styles.row_pressed;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, theme::surface());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // The small "default" tag beside a row's text.
  {
    lv_style_t &s = g_local_styles.tag;
    lv_style_init(&s);
    lv_style_set_text_font(&s, &lv_font_montserrat_16);
    lv_style_set_text_color(&s, theme::text_secondary());
  }
}

// The shared set, built on first use; what each style is lives with its properties
// in build_local_styles().
LocalStyles &local_styles() {
  if (!g_local_styles_built)
    build_local_styles();
  return g_local_styles;
}

// What a row is drawn as: the background look (low 2 bits) and its trailing mark (next 2 bits).
enum RowLook : uint8_t {
  kLookPlain = 0,
  kLookSelected = 1,
  kLookUnconfirmed = 2,
  kLookFlash = 3,
  kLookMask = 3,

  kMarkNone = 0 << 2,
  kMarkCheck = 1 << 2,
  kMarkRing = 2 << 2,
  kMarkMask = 3 << 2,

  kLookUnknown = 0xFF,  // never applied yet
};

// A 64-bit FNV-1a over the option list (count, then each string and a separator): equal lists hash
// equal, and a changed list hashing equal is a 2^-64 event. The picker keeps this instead of a copy
// of the list (16 x 32 bytes of the pool for as long as it is open).
uint64_t hash_options(const SelectableOptions &options) {
  uint64_t hash = 1469598103934665603ULL;
  const auto mix = [&hash](uint8_t byte) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  };
  mix(static_cast<uint8_t>(options.count()));
  for (size_t i = 0; i < options.count(); ++i) {
    for (const char *p = options.at(i); *p != '\0'; ++p) {
      mix(static_cast<uint8_t>(*p));
    }
    mix(0xFF);
  }
  return hash;
}

constexpr int32_t kRingSize = 16;
constexpr int32_t kRingBorder = 2;

// A hollow circle: the "sent, not confirmed" glyph. Drawn as a bordered circle rather than a
// font glyph (no compiled font has U+25CB).
lv_obj_t *make_ring(lv_obj_t *parent, int32_t size, int32_t border, lv_color_t color) {
  lv_obj_t *ring = lv_obj_create(parent);
  lv_obj_remove_style_all(ring);
  lv_obj_remove_flag(ring,
                     static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_set_size(ring, size, size);
  lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ring, border, 0);
  lv_obj_set_style_border_color(ring, color, 0);
  lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
  return ring;
}

void set_hidden(lv_obj_t *obj, bool hidden) {
  if (hidden) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }
}

}  // namespace

// ============================================================================
// Card
// ============================================================================

// Layout: a card at least kWideCardPx wide is one row (key left, value right, then the marker and
// the chevron); a narrower one (the default 4 x 1 footprint is ~218 px) stacks the key, small,
// above the value so the choice keeps the room. Under kTagMinCardPx there is no room for the word
// "default" either; the dimmed value says it instead.
namespace {
constexpr int32_t kWideCardPx = 300;
constexpr int32_t kTagMinCardPx = 200;
// Stacking the key (Montserrat 16, 18 px) over the value (Montserrat 24, 28 px) needs this much inside
// the card; a shorter, narrow card (a one-row footprint on a fine grid) shows the value alone instead.
constexpr int32_t kStackedNeedPx = 46;
// Under this the chevron ("this opens something") gives its room to the value; the whole card is still the tap target.
constexpr int32_t kChevronMinCardPx = 112;
// A card too short to stack but at least this wide keeps the one-row layout (key left, value right)
// instead of dropping the key: the portrait one-row footprint is narrower than kWideCardPx.
constexpr int32_t kShortRowMinCardPx = 240;
}  // namespace

LVSelectableCard::LVSelectableCard(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb,
                                   void *click_user_data) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_add_style(root_, &theme::card_style(), 0);
  // The whole card is the tap target (like the command button). It is never scrolled.
  lv_obj_add_flag(root_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(root_, theme::divider(), LV_STATE_PRESSED);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(root_, 6, 0);
  lv_obj_set_style_pad_row(root_, 0, 0);
  lv_obj_set_style_pad_left(root_, 8, 0);
  lv_obj_set_style_pad_right(root_, 8, 0);
  lv_obj_set_size(root_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_click_guard_attach(root_);
  if (click_cb != nullptr) {
    lv_obj_add_event_cb(root_, click_cb, LV_EVENT_CLICKED, click_user_data);
  }
  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);

  // Key: at most ~40% of a wide card, ending in "..." beyond that.
  key_label_ = lv_label_create(root_);
  lv_label_set_text(key_label_, key != nullptr ? key : "");
  lv_obj_add_style(key_label_, &theme::key_style(), 0);
  lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);

  // The rest of the card: value, marker, chevron.
  body_ = lv_obj_create(root_);
  lv_obj_remove_style_all(body_);
  lv_obj_remove_flag(body_,
                     static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_set_flex_flow(body_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(body_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(body_, 6, 0);
  lv_obj_set_height(body_, LV_SIZE_CONTENT);

  // Value: takes what is left, right-aligned, one line, "..." if it does not fit.
  value_label_ = lv_label_create(body_);
  lv_label_set_text(value_label_, kSelectableTextNone);
  lv_obj_add_style(value_label_, &theme::value_style(), 0);
  lv_label_set_long_mode(value_label_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_flex_grow(value_label_, 1);
  lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_height(value_label_, lv_font_get_line_height(&lv_font_montserrat_24));

  // State marker: a check (confirmed) or the word "default", and the hollow ring
  // (unconfirmed). Only one is shown at a time; both start hidden.
  marker_label_ = lv_label_create(body_);
  lv_label_set_text(marker_label_, "");
  lv_obj_add_flag(marker_label_, LV_OBJ_FLAG_HIDDEN);
  ring_ = make_ring(body_, kRingSize, kRingBorder, theme::warning());
  lv_obj_add_flag(ring_, LV_OBJ_FLAG_HIDDEN);

  // Chevron at the far edge: "this opens something".
  chevron_ = lv_label_create(body_);
  lv_label_set_text(chevron_, LV_SYMBOL_RIGHT);
  lv_obj_set_style_text_font(chevron_, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(chevron_, theme::text_secondary(), 0);
  lv_obj_add_flag(chevron_, LV_OBJ_FLAG_HIDDEN);

  apply_layout(false);
}

LVSelectableCard::~LVSelectableCard() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);
    root_ = nullptr;
    key_label_ = nullptr;
    body_ = nullptr;
    value_label_ = nullptr;
    marker_label_ = nullptr;
    ring_ = nullptr;
    chevron_ = nullptr;
  }
}

void LVSelectableCard::apply_layout(bool narrow, bool key_hidden) {
  narrow_ = narrow;
  key_hidden_ = narrow && key_hidden;
  if (key_hidden_) {
    lv_obj_add_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  }
  if (key_hidden_) {
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
    lv_obj_set_width(body_, 0);
    lv_obj_set_flex_grow(body_, 1);
  } else if (narrow) {
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_text_font(key_label_, &lv_font_montserrat_16, 0);
    lv_obj_set_style_max_width(key_label_, LV_PCT(100), 0);
    lv_obj_set_width(key_label_, LV_PCT(100));
    lv_obj_set_height(key_label_, lv_font_get_line_height(&lv_font_montserrat_16));
    lv_obj_set_width(body_, LV_PCT(100));
    lv_obj_set_flex_grow(body_, 0);
  } else {
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_text_font(key_label_, &lv_font_montserrat_20, 0);
    lv_obj_set_style_max_width(key_label_, LV_PCT(40), 0);
    lv_obj_set_width(key_label_, LV_SIZE_CONTENT);
    lv_obj_set_height(key_label_, lv_font_get_line_height(&lv_font_montserrat_20));
    lv_obj_set_width(body_, 0);
    lv_obj_set_flex_grow(body_, 1);
  }
  fit_key_width();
}

void LVSelectableCard::on_size_changed(lv_event_t *e) {
  auto *self = static_cast<LVSelectableCard *>(lv_event_get_user_data(e));
  if (self == nullptr || self->root_ == nullptr || lv_event_get_target(e) != self->root_) {
    return;
  }
  const int32_t width = lv_obj_get_width(self->root_);
  const bool short_card = lv_obj_get_content_height(self->root_) < kStackedNeedPx;
  const bool narrow = width < kWideCardPx && !(short_card && width >= kShortRowMinCardPx);
  const bool had_room_for_tag = self->room_for_tag_;
  self->room_for_tag_ = width >= kTagMinCardPx;
  const bool squeezed = width < kChevronMinCardPx;
  if (squeezed != self->chevron_squeezed_) {
    self->chevron_squeezed_ = squeezed;
    set_hidden(self->chevron_, !self->tappable_shown_ || squeezed);
  }
  const bool key_hidden = narrow && short_card;
  if (narrow != self->narrow_ || key_hidden != self->key_hidden_) {
    self->apply_layout(narrow, key_hidden);
  }
  self->fit_key_width();
  if (had_room_for_tag != self->room_for_tag_ && self->has_shown_) {
    // Repaint with the new room for the tag.
    char text[SelectableLimits::kTextBufBytes];
    selectable_detail::copy_clamped(text, sizeof(text), self->text_);
    SelectableCard card;
    card.state = self->state_;
    card.text = text;
    card.dimmed = self->dimmed_;
    card.tappable = self->tappable_;
    card.default_marker = self->default_marker_;
    self->has_shown_ = false;
    self->show(card);
  }
}

void LVSelectableCard::show(const SelectableCard &card) {
  // Compared with our own copy of what was last given: a label that ends in dots holds a cut copy
  // of its text, which would never equal the full string again.
  const char *text = card.text != nullptr ? card.text : kSelectableTextNone;
  if (!has_shown_ || std::strcmp(text_, text) != 0) {
    selectable_detail::copy_clamped(text_, sizeof(text_), text);
    lv_label_set_text(value_label_, text_);
  }

  if (has_shown_ && state_ == card.state && dimmed_ == card.dimmed && tappable_ == card.tappable &&
      default_marker_ == card.default_marker) {
    fit_key_width();  // the text may have changed
    return;
  }
  has_shown_ = true;
  state_ = card.state;
  dimmed_ = card.dimmed;
  tappable_ = card.tappable;
  default_marker_ = card.default_marker;

  // The value's color: normal for a real choice, quiet for "nothing to show" states, warning
  // for our unconfirmed choice. A dimmed card (link down, clock not synced, no publisher) and a
  // disconnected one fade the whole row.
  lv_color_t color = theme::text_primary();
  switch (card.state) {
    case SelectableCardState::kNoData:
    case SelectableCardState::kEmptyOptions:
    case SelectableCardState::kNoSelection:
    case SelectableCardState::kNotInOptions:
    case SelectableCardState::kDisconnected:
      color = theme::text_secondary();
      break;
    case SelectableCardState::kUnconfirmed:
      color = theme::warning();
      break;
    case SelectableCardState::kDefault:
      // Without room for the "default" tag the quiet color says it.
      if (!room_for_tag_) {
        color = theme::text_secondary();
      }
      break;
    case SelectableCardState::kConfirmed:
      break;
  }
  if (card.dimmed && card.state != SelectableCardState::kUnconfirmed) {
    color = theme::text_secondary();
  }
  lv_obj_set_style_text_color(value_label_, color, 0);

  const lv_opa_t opa = static_cast<lv_opa_t>(card.dimmed ? LV_OPA_60 : LV_OPA_COVER);
  lv_obj_set_style_text_opa(key_label_, opa, 0);
  lv_obj_set_style_text_opa(value_label_, opa, 0);

  // Markers (none while dimmed: nothing is being asserted).
  const bool check = !card.dimmed && card.state == SelectableCardState::kConfirmed;
  const bool tag = !card.dimmed && card.default_marker && room_for_tag_;
  const bool ring = !card.dimmed && card.state == SelectableCardState::kUnconfirmed;
  // Remove the accent text style first (removing one that isn't attached is harmless)
  // so we don't accumulate styles as the marker state changes.
  lv_obj_remove_style(marker_label_, &theme::value_true_style(), 0);
  // The "default" tag's gray is a local style, which outranks the shared green one: drop it, or a
  // check shown after the tag (the user picks a different option) stays gray until the page is rebuilt.
  lv_obj_remove_local_style_prop(marker_label_, LV_STYLE_TEXT_COLOR, 0);
  if (check) {
    lv_label_set_text(marker_label_, LV_SYMBOL_OK);
    lv_obj_set_style_text_font(marker_label_, &lv_font_montserrat_20, 0);
    lv_obj_add_style(marker_label_, &theme::value_true_style(), 0);
  } else if (tag) {
    lv_label_set_text(marker_label_, "default");
    lv_obj_set_style_text_font(marker_label_, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(marker_label_, theme::text_secondary(), 0);
  }
  set_hidden(marker_label_, !(check || tag));
  set_hidden(ring_, !ring);
  tappable_shown_ = card.tappable;
  set_hidden(chevron_, !card.tappable || chevron_squeezed_);
  fit_key_width();
}

// The one-row card gives the key what the value side leaves over (kMinGapPx kept between them), not a
// fixed 40%, which would cut a long label beside a short choice while the middle of the row stays empty.
// When both are long the key keeps at least two fifths and the value (which ends in "...") the rest.
void LVSelectableCard::fit_key_width() {
  if (narrow_ || key_hidden_ || root_ == nullptr) {
    return;  // stacked forms give the key the full width
  }
  const lv_font_t *key_font = &lv_font_montserrat_20;
  const lv_font_t *value_font = lv_obj_get_style_text_font(value_label_, LV_PART_MAIN);
  const int32_t gap = 6;  // the pad_column between the key and the body, and inside the body
  lv_point_t key_size;
  lv_text_get_size(&key_size, lv_label_get_text(key_label_), key_font, 0, 0, LV_COORD_MAX,
                   LV_TEXT_FLAG_NONE);
  lv_point_t value_size;
  lv_text_get_size(&value_size, text_, value_font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  int32_t body = value_size.x;
  if (!lv_obj_has_flag(marker_label_, LV_OBJ_FLAG_HIDDEN)) {
    lv_point_t marker_size;
    lv_text_get_size(&marker_size, lv_label_get_text(marker_label_),
                     lv_obj_get_style_text_font(marker_label_, LV_PART_MAIN), 0, 0, LV_COORD_MAX,
                     LV_TEXT_FLAG_NONE);
    body += gap + marker_size.x;
  }
  if (!lv_obj_has_flag(ring_, LV_OBJ_FLAG_HIDDEN)) {
    body += gap + kRingSize;
  }
  if (!lv_obj_has_flag(chevron_, LV_OBJ_FLAG_HIDDEN)) {
    lv_point_t chevron_size;
    lv_text_get_size(&chevron_size, LV_SYMBOL_RIGHT, &lv_font_montserrat_16, 0, 0, LV_COORD_MAX,
                     LV_TEXT_FLAG_NONE);
    body += gap + chevron_size.x;
  }
  const int32_t row = lv_obj_get_content_width(root_) - gap;
  if (row <= 0) {
    return;
  }
  lv_obj_set_style_max_width(key_label_, lv_selectable_layout::key_max_width(row, key_size.x, body),
                             0);
}

// ============================================================================
// Picker
// ============================================================================

LVSelectablePicker::LVSelectablePicker(const LVSelectablePickerListener &listener,
                                       const LVSelectablePickerModel &model)
    : listener_(listener) {
  lv_obj_t *top = lv_layer_top();
  lv_display_t *display = lv_obj_get_display(top);
  layout_ = lv_selectable::layout_for(lv_display_get_horizontal_resolution(display),
                                      lv_display_get_vertical_resolution(display));
  std::memset(row_look_, kLookUnknown, sizeof(row_look_));

  // The shared modal scaffold (the opaque full-screen overlay, the header with the X and the
  // selectable's name, and the scrolling list) is the System menu's too:
  // widgets/lv_modal_overlay.h. Any touch inside counts as the last touch, so the chrome bubbles
  // its touches up to the overlay's handlers below.
  lv_modal_overlay::Config cfg;
  cfg.inset_px = model.inset_px;
  // The small display has no header strip: closing is the list's last row (built in build_rows).
  cfg.header_height = layout_.compact ? 0 : layout_.header_height;
  cfg.close_width = layout_.close_width;
  cfg.title_text = model.title != nullptr ? model.title : "";
  cfg.event_bubble = true;
  const lv_modal_overlay::Parts parts = lv_modal_overlay::build(top, cfg);
  overlay_ = parts.overlay;
  header_ = parts.header;              // nullptr when compact
  close_button_ = parts.close_button;  // nullptr when compact
  list_ = parts.list;
  lv_obj_add_event_cb(overlay_, on_touched, LV_EVENT_PRESSED, this);
  lv_obj_add_event_cb(overlay_, on_touched, LV_EVENT_PRESSING, this);
  lv_obj_add_event_cb(overlay_, on_touched, LV_EVENT_SCROLL, this);
  lv_obj_add_event_cb(overlay_, on_deleted, LV_EVENT_DELETE, this);
  if (close_button_ != nullptr) {
    lv_obj_add_event_cb(close_button_, on_close_clicked, LV_EVENT_CLICKED, this);
  }

  const SelectableOptions none;
  const SelectableOptions &options = model.options != nullptr ? *model.options : none;
  shown_count_ = static_cast<uint32_t>(options.count());
  shown_hash_ = hash_options(options);
  default_index_ = model.default_index;
  build_rows(options, model);
  scroll_to_row(model.highlight);
  last_ = model;
  last_.options = nullptr;
  last_.title = nullptr;
}

LVSelectablePicker::~LVSelectablePicker() {
  if (overlay_ != nullptr) {
    // Deleting the overlay fires on_deleted, which clears the pointers.
    lv_obj_delete(overlay_);
  }
  overlay_ = nullptr;
}

lv_obj_t *LVSelectablePicker::row(size_t index) const {
  return index < row_count_ ? rows_[index] : nullptr;
}

void LVSelectablePicker::build_rows(const SelectableOptions &options,
                                    const LVSelectablePickerModel &model) {
  lv_obj_clean(list_);
  std::memset(rows_, 0, sizeof(rows_));
  std::memset(marks_, 0, sizeof(marks_));
  std::memset(row_look_, kLookUnknown, sizeof(row_look_));
  tag_ = nullptr;
  close_row_ = nullptr;
  row_count_ = options.count();

  const int32_t row_height = layout_.row_height;
  for (size_t i = 0; i < row_count_; ++i) {
    lv_obj_t *row = lv_obj_create(list_);
    lv_obj_remove_style_all(row);
    lv_obj_add_style(row, &local_styles().row, 0);
    lv_obj_add_style(row, &local_styles().row_pressed, LV_STATE_PRESSED);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row,
                    static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE));
    lv_obj_set_size(row, LV_PCT(100), row_height);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_user_data(row, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
    lv_click_guard_attach(row);
    lv_obj_add_event_cb(row, on_row_clicked, LV_EVENT_CLICKED, this);

    // The option's own text, left-aligned, "..." if it does not fit (display only; what a
    // tap writes is the untruncated option).
    lv_obj_t *text = lv_label_create(row);
    lv_label_set_text(text, options.at(i));
    lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_height(text, lv_font_get_line_height(&lv_font_montserrat_24));

    if (static_cast<int>(i) == model.default_index) {
      tag_ = lv_label_create(row);
      lv_label_set_text(tag_, "default");
      lv_obj_add_style(tag_, &local_styles().tag, 0);
    }
    rows_[i] = row;
  }

  if (layout_.compact) {
    // The small display has no header strip: closing is the list's last row.
    lv_obj_t *row = lv_obj_create(list_);
    lv_obj_remove_style_all(row);
    lv_obj_add_style(row, &local_styles().row, 0);
    lv_obj_add_style(row, &local_styles().row_pressed, LV_STATE_PRESSED);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row,
                    static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE));
    lv_obj_set_size(row, LV_PCT(100), row_height);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_text_color(row, theme::text_secondary(), 0);
    lv_click_guard_attach(row);
    lv_obj_add_event_cb(row, on_close_clicked, LV_EVENT_CLICKED, this);
    lv_obj_t *text = lv_label_create(row);
    lv_label_set_text(text, LV_SYMBOL_CLOSE "  Close");
    lv_obj_set_flex_grow(text, 1);
    close_row_ = row;
  }

  restyle_rows(model);
  lv_obj_update_layout(overlay_);
}

void LVSelectablePicker::restyle_rows(const LVSelectablePickerModel &model) {
  for (size_t i = 0; i < row_count_; ++i) {
    const bool highlighted = static_cast<int>(i) == model.highlight;
    const bool flashed = static_cast<int>(i) == model.flash;
    uint8_t look = kLookPlain;
    uint8_t mark = kMarkNone;
    if (highlighted) {
      look = model.unconfirmed ? kLookUnconfirmed : kLookSelected;
      mark = model.unconfirmed ? kMarkRing : kMarkCheck;
    }
    if (flashed) {
      look = kLookFlash;
    }
    const uint8_t code = static_cast<uint8_t>(look | mark);
    if (code == row_look_[i]) {
      continue;
    }
    row_look_[i] = code;

    lv_obj_t *row = rows_[i];
    lv_obj_remove_style(row, &theme::selected_style(), 0);
    lv_obj_remove_style(row, &theme::unconfirmed_style(), 0);
    lv_obj_remove_style(row, &theme::flash_style(), 0);
    switch (look) {
      case kLookSelected:
        lv_obj_add_style(row, &theme::selected_style(), 0);
        break;
      case kLookUnconfirmed:
        lv_obj_add_style(row, &theme::unconfirmed_style(), 0);
        break;
      case kLookFlash:
        lv_obj_add_style(row, &theme::flash_style(), 0);
        break;
      default:
        break;
    }

    if (marks_[i] != nullptr) {
      lv_obj_delete(marks_[i]);
      marks_[i] = nullptr;
    }
    if (mark == kMarkCheck) {
      lv_obj_t *check = lv_label_create(row);
      lv_label_set_text(check, LV_SYMBOL_OK);
      marks_[i] = check;
    } else if (mark == kMarkRing) {
      marks_[i] = make_ring(row, kRingSize, kRingBorder, theme::warning());
    }
  }
}

void LVSelectablePicker::scroll_to_row(int index) {
  lv_obj_update_layout(overlay_);
  const int32_t list_height = lv_obj_get_height(list_);
  const int32_t row_height = layout_.row_height;
  const int32_t rows = static_cast<int32_t>(row_count_) + (layout_.compact ? 1 : 0);
  const int32_t content = rows * row_height;
  int32_t max_y = content - list_height;
  if (max_y < 0) {
    max_y = 0;
  }
  int32_t y = 0;
  if (index >= 0) {
    // Center the row in the list, then keep inside the scrollable range.
    y = static_cast<int32_t>(index) * row_height - (list_height - row_height) / 2;
  }
  if (y < 0) {
    y = 0;
  }
  if (y > max_y) {
    y = max_y;
  }
  lv_obj_scroll_to_y(list_, y, LV_ANIM_OFF);
}

void LVSelectablePicker::update(const LVSelectablePickerModel &model) {
  if (overlay_ == nullptr) {
    return;
  }
  const SelectableOptions empty;
  const SelectableOptions &options = model.options != nullptr ? *model.options : empty;
  const uint64_t hash = hash_options(options);
  if (hash != shown_hash_ || options.count() != shown_count_ ||
      model.default_index != default_index_) {
    // A different list: rebuild the rows, keep where the user had scrolled to (LVGL clamps it
    // to the new content).
    const int32_t keep_y = lv_obj_get_scroll_y(list_);
    shown_count_ = static_cast<uint32_t>(options.count());
    shown_hash_ = hash;
    default_index_ = model.default_index;
    build_rows(options, model);
    lv_obj_scroll_to_y(list_, keep_y, LV_ANIM_OFF);
  } else {
    restyle_rows(model);
  }
  last_ = model;
  last_.options = nullptr;
  last_.title = nullptr;
}

// ---- events -----------------------------------------------------------------

void LVSelectablePicker::on_row_clicked(lv_event_t *e) {
  auto *self = static_cast<LVSelectablePicker *>(lv_event_get_user_data(e));
  if (self == nullptr || !lv_click_guard_accept(e)) {
    return;
  }
  lv_obj_t *row = lv_event_get_current_target_obj(e);
  const size_t index = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
  if (self->listener_.row != nullptr) {
    // May delete `self`: touch nothing of it afterwards.
    self->listener_.row(self->listener_.user, index);
  }
}

void LVSelectablePicker::on_close_clicked(lv_event_t *e) {
  auto *self = static_cast<LVSelectablePicker *>(lv_event_get_user_data(e));
  if (self == nullptr || !lv_click_guard_accept(e)) {
    return;
  }
  if (self->listener_.close != nullptr) {
    self->listener_.close(self->listener_.user);  // may delete `self`
  }
}

void LVSelectablePicker::on_touched(lv_event_t *e) {
  auto *self = static_cast<LVSelectablePicker *>(lv_event_get_user_data(e));
  if (self != nullptr && self->listener_.touch != nullptr) {
    self->listener_.touch(self->listener_.user);
  }
}

void LVSelectablePicker::on_deleted(lv_event_t *e) {
  // The overlay is going away (our own destructor, or anyone cleaning the top layer): forget
  // every object that hung off it so nothing is touched afterwards.
  auto *self = static_cast<LVSelectablePicker *>(lv_event_get_user_data(e));
  if (self == nullptr || lv_event_get_target(e) != self->overlay_) {
    return;
  }
  self->overlay_ = nullptr;
  self->header_ = nullptr;
  self->close_button_ = nullptr;
  self->list_ = nullptr;
  self->close_row_ = nullptr;
  self->tag_ = nullptr;
  self->row_count_ = 0;
  std::memset(self->rows_, 0, sizeof(self->rows_));
  std::memset(self->marks_, 0, sizeof(self->marks_));
}
