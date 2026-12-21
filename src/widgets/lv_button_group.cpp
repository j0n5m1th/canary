#include "lv_button_group.h"

#include <cstdint>
#include <cstring>

#include "lv_click_guard.h"
#include "lv_theme_canary.h"

namespace {

namespace theme = lv_theme_canary;
using namespace lv_button_group;

// ---- styles ------------------------------------------------------------------
// Shared, built on first use: one set of property lists for every button
// instead of a copy per object out of LVGL's pool.

// Local styles struct for this widget, built once
struct LocalStyles {
  lv_style_t button;
  lv_style_t pressed;
  lv_style_t unconfirmed;
  lv_style_t dim;
};

LocalStyles g_local_styles;
bool g_local_styles_built = false;

void build_local_styles() {
  if (g_local_styles_built)
    return;
  g_local_styles_built = true;

  // A button at rest: the raised surface color with a one-pixel divider border.
  {
    lv_style_t &s = g_local_styles.button;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, theme::surface());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
    lv_style_set_radius(&s, kRadiusPx);
    lv_style_set_border_width(&s, 1);
    lv_style_set_border_color(&s, theme::divider());
    lv_style_set_border_opa(&s, LV_OPA_COVER);
    lv_style_set_pad_left(&s, 4);
    lv_style_set_pad_right(&s, 4);
    lv_style_set_pad_top(&s, 0);
    lv_style_set_pad_bottom(&s, 0);
    lv_style_set_pad_column(&s, 4);
    lv_style_set_text_color(&s, theme::text_primary());
  }

  // The finger on a button.
  {
    lv_style_t &s = g_local_styles.pressed;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, theme::divider());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // Our own choice, sent and not yet confirmed: warning text on the raised surface (warning on the
  // green selection color would not read).
  {
    lv_style_t &s = g_local_styles.unconfirmed;
    lv_style_init(&s);
    lv_style_set_text_color(&s, theme::warning());
  }

  // The whole group faded (link down, clock not synced, no publisher).
  {
    lv_style_t &s = g_local_styles.dim;
    lv_style_init(&s);
    lv_style_set_text_opa(&s, LV_OPA_60);
    lv_style_set_bg_opa(&s, LV_OPA_60);
    lv_style_set_border_opa(&s, LV_OPA_60);
  }
}

// The shared set, built on first use; what each style is lives with its properties
// in build_local_styles().
LocalStyles &local_styles() {
  if (!g_local_styles_built)
    build_local_styles();
  return g_local_styles;
}

// What a button is drawn as: the background look (low 2 bits), its leading glyph (next 2 bits), the
// default dot and the dimming.
enum Look : uint8_t {
  kLookPlain = 0,
  kLookSelected = 1,
  kLookUnconfirmed = 2,
  kLookFlash = 3,
  kLookMask = 3,

  kMarkNone = 0 << 2,
  kMarkCheck = 1 << 2,
  kMarkRing = 2 << 2,
  kMarkMask = 3 << 2,

  kDot = 1 << 4,
  kDim = 1 << 5,

  kLookUnknown = 0xFF,  // never applied yet
};

constexpr int32_t kRingSize = 14;
constexpr int32_t kRingBorder = 2;
constexpr int32_t kDotSize = 8;
constexpr int32_t kGlyphReservePx = 22;  // room kept for a button's check / ring beside its text
constexpr int32_t kButtonPadPx = 4;

// A 64-bit FNV-1a over the option list (count, then each string and a separator).
uint64_t hash_options(const SelectableOptions &options, size_t count) {
  uint64_t hash = 1469598103934665603ULL;
  const auto mix = [&hash](uint8_t byte) {
    hash ^= byte;
    hash *= 1099511628211ULL;
  };
  mix(static_cast<uint8_t>(count));
  for (size_t i = 0; i < count; ++i) {
    for (const char *p = options.at(i); *p != '\0'; ++p) {
      mix(static_cast<uint8_t>(*p));
    }
    mix(0xFF);
  }
  return hash;
}

void set_hidden(lv_obj_t *obj, bool hidden) {
  if (hidden) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }
}

int32_t non_negative(int32_t value) {
  return value < 0 ? 0 : value;
}

// A plain (no style, no input) object.
lv_obj_t *make_plain(lv_obj_t *parent) {
  lv_obj_t *obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj,
                     static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  return obj;
}

// A hollow circle: the "sent, not confirmed" glyph (no compiled font has U+25CB).
lv_obj_t *make_ring(lv_obj_t *parent) {
  lv_obj_t *ring = make_plain(parent);
  lv_obj_set_size(ring, kRingSize, kRingSize);
  lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ring, kRingBorder, 0);
  lv_obj_set_style_border_color(ring, theme::warning(), 0);
  lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
  return ring;
}

// The small filled dot that marks the robot's default option.
lv_obj_t *make_dot(lv_obj_t *parent) {
  lv_obj_t *dot = make_plain(parent);
  lv_obj_set_size(dot, kDotSize, kDotSize);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, theme::text_secondary(), 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  return dot;
}

}  // namespace

// ============================================================================
// Font choice
// ============================================================================

const lv_font_t *lv_button_group::option_font_for(int32_t button_height_px, int32_t text_room_px,
                                                  int32_t widest_text_at_24_px) {
  if (button_height_px >= kBigFontMinHeightPx && widest_text_at_24_px <= text_room_px) {
    return &lv_font_montserrat_24;
  }
  // A button needs its line plus a little air: 20 px text wants ~28 px, 16 px text ~22 px.
  if (button_height_px >= 28) {
    return &lv_font_montserrat_20;
  }
  if (button_height_px >= 22) {
    return &lv_font_montserrat_16;
  }
  return &lv_font_montserrat_14;
}

// ============================================================================
// Construction
// ============================================================================

LVButtonGroup::LVButtonGroup(lv_obj_t *parent, const char *key, ButtonCallback on_button,
                             void *user)
    : on_button_(on_button), user_(user) {
  std::memset(look_, kLookUnknown, sizeof(look_));
  font_ = &lv_font_montserrat_20;

  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  // Clickable only so that page_last_touch_is_on_long_press_owner()'s hit test (the exemption
  // that keeps a long press on it from opening the System menu) finds the group; it has no click handler, the buttons do. Never scrolled.
  lv_obj_add_flag(root_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(root_, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_pad_row(root_, 2, 0);
  lv_obj_set_style_pad_column(root_, 6, 0);
  lv_obj_set_style_bg_color(root_, theme::surface(), 0);
  lv_obj_set_style_radius(root_, 6, 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_TRANSP, 0);
  display_ = lv_obj_get_display(root_);

  key_label_ = lv_label_create(root_);
  lv_label_set_text(key_label_, key != nullptr ? key : "");
  lv_obj_set_style_text_font(key_label_, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(key_label_, theme::text_secondary(), 0);
  lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_height(key_label_, lv_font_get_line_height(&lv_font_montserrat_16));

  group_ = make_plain(root_);
  lv_obj_set_flex_flow(group_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(group_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(group_, kGapPx, 0);
  lv_obj_set_style_pad_column(group_, kGapPx, 0);

  message_label_ = lv_label_create(root_);
  lv_label_set_text(message_label_, "");
  lv_obj_set_style_text_font(message_label_, &lv_font_montserrat_20, 0);
  lv_label_set_long_mode(message_label_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_style_text_align(message_label_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_height(message_label_, lv_font_get_line_height(&lv_font_montserrat_20));
  lv_obj_set_style_text_color(message_label_, theme::text_secondary(), 0);
  lv_obj_add_flag(message_label_, LV_OBJ_FLAG_HIDDEN);

  lv_obj_add_event_cb(root_, on_root_size_changed, LV_EVENT_SIZE_CHANGED, this);
  lv_obj_add_event_cb(group_, on_group_size_changed, LV_EVENT_SIZE_CHANGED, this);
  lv_obj_add_event_cb(root_, on_deleted, LV_EVENT_DELETE, this);
  if (display_ != nullptr) {
    // A rotation re-flows the same objects: horizontal in landscape, vertical in portrait.
    lv_display_add_event_cb(display_, on_resolution_changed, LV_EVENT_RESOLUTION_CHANGED, this);
  }

  laid_out_ = false;
  apply_layout();
}

LVButtonGroup::~LVButtonGroup() {
  if (display_ != nullptr) {
    lv_display_remove_event_cb_with_user_data(display_, on_resolution_changed, this);
    display_ = nullptr;
  }
  if (root_ != nullptr) {
    // Deleting the root fires on_deleted, which clears every pointer.
    lv_obj_delete(root_);
  }
  root_ = nullptr;
}

lv_obj_t *LVButtonGroup::button(size_t index) const {
  return index < button_count_ ? buttons_[index] : nullptr;
}

lv_obj_t *LVButtonGroup::text_label(size_t index) const {
  return index < button_count_ ? texts_[index] : nullptr;
}

lv_obj_t *LVButtonGroup::mark(size_t index) const {
  return index < button_count_ ? marks_[index] : nullptr;
}

lv_obj_t *LVButtonGroup::default_dot(size_t index) const {
  return index < button_count_ ? dots_[index] : nullptr;
}

bool LVButtonGroup::display_is_portrait() const {
  if (display_ == nullptr) {
    return false;
  }
  return lv_display_get_vertical_resolution(display_) >
         lv_display_get_horizontal_resolution(display_);
}

// ============================================================================
// Layout
// ============================================================================

// Everything that depends on the orientation, the widget's height or message mode. Idempotent: a
// no-op while the three inputs are unchanged.
void LVButtonGroup::apply_layout() {
  if (root_ == nullptr) {
    return;
  }
  // Landscape is horizontal, portrait vertical -- unless the buttons only have room the other way, and
  // a card where they have room neither way says so rather than crowding them.
  bool vertical = !message_mode_ && display_is_portrait();
  bool too_small = false;
  // (Judged only once the card has a size: until then it is laid out as before.)
  if (!message_mode_ && button_count_ > 0 && lv_obj_get_width(root_) > 0 &&
      lv_obj_get_height(root_) > 0) {
    const lv_button_group::Orientation chosen = lv_button_group::choose_orientation(
        display_is_portrait(), button_count_, lv_obj_get_width(root_), lv_obj_get_height(root_));
    vertical = chosen.vertical;
    too_small = !chosen.fits;
  }
  const bool card = message_mode_ || too_small;  // a message, or the "Too small" notice
  const bool above = card || vertical || lv_obj_get_height(root_) >= kStripMinHeightPx;
  if (laid_out_ && vertical == vertical_ && above == key_above_ && too_small == too_small_) {
    return;
  }
  laid_out_ = true;
  vertical_ = vertical;
  key_above_ = above;
  too_small_ = too_small;

  // The card look of a message: key over message on the raised surface (a group of buttons is
  // transparent: the buttons are the surfaces).
  set_hidden(group_, card);
  set_hidden(message_label_, !card);
  lv_obj_set_style_bg_opa(root_, static_cast<lv_opa_t>(card ? LV_OPA_COVER : LV_OPA_TRANSP), 0);
  lv_obj_set_style_pad_all(root_, card ? 3 : 0, 0);
  if (too_small) {
    static const char kTooSmall[] = "Too small";
    if (std::strcmp(lv_label_get_text(message_label_), kTooSmall) != 0) {
      lv_label_set_text(message_label_, kTooSmall);
    }
    lv_obj_set_style_text_color(message_label_, theme::warning(), 0);
  }

  if (card) {
    // A card with the key over the message, both centered.
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  } else if (above) {
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  } else {
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  }

  // The key: a full-width strip above the buttons, or (one row) a label at the left that takes at
  // most a third of the width.
  if (above) {
    lv_obj_set_width(key_label_, LV_PCT(100));
    lv_obj_set_style_max_width(key_label_, LV_PCT(100), 0);
    lv_obj_set_style_text_align(key_label_, card ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
  } else {
    lv_obj_set_width(key_label_, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(key_label_, LV_PCT(kInlineKeyMaxPercent), 0);
    lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_LEFT, 0);
  }

  // The buttons' container takes what the key leaves.
  lv_obj_set_flex_flow(group_, vertical ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
  if (above) {
    lv_obj_set_width(group_, LV_PCT(100));
    lv_obj_set_height(group_, 0);
  } else {
    lv_obj_set_width(group_, 0);
    lv_obj_set_height(group_, LV_PCT(100));
  }
  lv_obj_set_flex_grow(group_, 1);

  // Each button: an equal share of the main axis, the whole cross axis.
  for (size_t i = 0; i < button_count_; ++i) {
    lv_obj_t *btn = buttons_[i];
    if (vertical) {
      lv_obj_set_width(btn, LV_PCT(100));
      lv_obj_set_height(btn, 0);
    } else {
      lv_obj_set_width(btn, 0);
      lv_obj_set_height(btn, LV_PCT(100));
    }
    lv_obj_set_flex_grow(btn, 1);
  }
  apply_font();
}

// The option text's font, from the buttons' size: called when the buttons are (re)built and
// whenever the group's own size changes.
void LVButtonGroup::apply_font() {
  if (group_ == nullptr || button_count_ == 0) {
    return;
  }
  const int32_t count = static_cast<int32_t>(button_count_);
  const int32_t gaps = kGapPx * (count - 1);
  int32_t button_w = non_negative(lv_obj_get_width(group_));
  int32_t button_h = non_negative(lv_obj_get_height(group_));
  if (vertical_) {
    button_h = non_negative((button_h - gaps) / count);
  } else {
    button_w = non_negative((button_w - gaps) / count);
  }
  const int32_t room = non_negative(button_w - 2 * kButtonPadPx - kGlyphReservePx);

  // Before the first layout the group has no size: keep the default until it does.
  const lv_font_t *font = (button_w == 0 && button_h == 0)
                              ? &lv_font_montserrat_20
                              : option_font_for(button_h, room, widest_at_24_px_);
  const bool changed = font != font_;
  font_ = font;
  for (size_t i = 0; i < button_count_; ++i) {
    if (changed || lv_obj_get_style_text_font(buttons_[i], LV_PART_MAIN) != font) {
      lv_obj_set_style_text_font(buttons_[i], font, 0);
      lv_obj_set_height(texts_[i], lv_font_get_line_height(font));
    }
  }
}

void LVButtonGroup::set_message_mode(bool message_mode) {
  if (message_mode == message_mode_ && laid_out_) {
    return;
  }
  message_mode_ = message_mode;
  laid_out_ =
      false;  // re-flow even if vertical / above came out the same (apply_layout() sets the card look)
  apply_layout();
}

// ============================================================================
// Show
// ============================================================================

void LVButtonGroup::show(const LVButtonGroupModel &model) {
  if (root_ == nullptr) {
    return;
  }

  const bool dim = model.dimmed;
  if (!laid_out_ || dim != dimmed_) {
    dimmed_ = dim;
    const lv_opa_t opa = static_cast<lv_opa_t>(dim ? LV_OPA_60 : LV_OPA_COVER);
    lv_obj_set_style_text_opa(key_label_, opa, 0);
    lv_obj_set_style_text_opa(message_label_, opa, 0);
  }

  if (model.message != nullptr || model.options == nullptr) {
    const char *text = model.message != nullptr ? model.message : kSelectableTextNone;
    set_message_mode(true);
    if (std::strcmp(lv_label_get_text(message_label_), text) != 0) {
      lv_label_set_text(message_label_, text);
    }
    message_warning_ = model.message_is_warning;
    lv_obj_set_style_text_color(message_label_,
                                message_warning_ ? theme::warning() : theme::text_secondary(), 0);
    // The buttons of a previous list are not kept around for a message.
    if (button_count_ != 0) {
      lv_obj_clean(group_);
      std::memset(buttons_, 0, sizeof(buttons_));
      std::memset(texts_, 0, sizeof(texts_));
      std::memset(marks_, 0, sizeof(marks_));
      std::memset(dots_, 0, sizeof(dots_));
      button_count_ = 0;
      shown_count_ = 0;
      shown_hash_ = 0;
    }
    return;
  }

  set_message_mode(false);
  const SelectableOptions &options = *model.options;
  const size_t count = options.count() < kMaxButtons ? options.count() : kMaxButtons;
  const uint64_t hash = hash_options(options, count);
  if (count != shown_count_ || hash != shown_hash_ || button_count_ != count) {
    shown_count_ = static_cast<uint32_t>(count);
    shown_hash_ = hash;
    build_buttons(options);
  }
  restyle_buttons(model);
}

void LVButtonGroup::build_buttons(const SelectableOptions &options) {
  lv_obj_clean(group_);
  std::memset(buttons_, 0, sizeof(buttons_));
  std::memset(texts_, 0, sizeof(texts_));
  std::memset(marks_, 0, sizeof(marks_));
  std::memset(dots_, 0, sizeof(dots_));
  std::memset(look_, kLookUnknown, sizeof(look_));
  button_count_ = options.count() < kMaxButtons ? options.count() : kMaxButtons;

  // The widest option at the biggest size, to decide whether that size fits the buttons.
  widest_at_24_px_ = 0;
  for (size_t i = 0; i < button_count_; ++i) {
    lv_point_t size = {0, 0};
    lv_text_get_size(&size, options.at(i), &lv_font_montserrat_24, 0, 0, LV_COORD_MAX,
                     LV_TEXT_FLAG_NONE);
    if (size.x > widest_at_24_px_) {
      widest_at_24_px_ = size.x;
    }
  }

  for (size_t i = 0; i < button_count_; ++i) {
    lv_obj_t *btn = lv_obj_create(group_);
    lv_obj_remove_style_all(btn);
    lv_obj_add_style(btn, &local_styles().button, 0);
    lv_obj_add_style(btn, &local_styles().pressed, LV_STATE_PRESSED);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_user_data(btn, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
    lv_click_guard_attach(btn);
    lv_obj_add_event_cb(btn, on_button_clicked, LV_EVENT_CLICKED, this);

    // The option's own text, centered in what the glyphs leave, "..." if it does not fit
    // (display only; a tap reports the index and the owner writes the exact option string).
    lv_obj_t *text = lv_label_create(btn);
    lv_label_set_text(text, options.at(i));
    lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(text, 0);
    lv_obj_set_flex_grow(text, 1);

    buttons_[i] = btn;
    texts_[i] = text;
  }

  laid_out_ = false;  // size the new buttons for the current orientation and font
  apply_layout();
}

void LVButtonGroup::restyle_buttons(const LVButtonGroupModel &model) {
  for (size_t i = 0; i < button_count_; ++i) {
    const int index = static_cast<int>(i);
    const bool selected = index == model.selected;
    const bool flashed = index == model.flash;
    uint8_t code = kLookPlain;
    if (selected) {
      code = static_cast<uint8_t>(model.unconfirmed ? (kLookUnconfirmed | kMarkRing)
                                                    : (kLookSelected | kMarkCheck));
    }
    if (flashed) {
      code = static_cast<uint8_t>((code & ~kLookMask) | kLookFlash);
    }
    if (index == model.default_index && !selected) {
      code |= kDot;
    }
    if (model.dimmed) {
      // Nothing is being asserted while the link is down: no glyphs, a faded button.
      code = static_cast<uint8_t>((code & kLookMask) | kDim);
    }
    if (code == look_[i]) {
      continue;
    }
    look_[i] = code;

    lv_obj_t *btn = buttons_[i];
    lv_obj_remove_style(btn, &theme::selected_style(), 0);
    lv_obj_remove_style(btn, &theme::selected_border_style(), 0);
    lv_obj_remove_style(btn, &local_styles().unconfirmed, 0);
    lv_obj_remove_style(btn, &theme::flash_style(), 0);
    lv_obj_remove_style(btn, &theme::flash_border_style(), 0);
    lv_obj_remove_style(btn, &local_styles().dim, 0);
    switch (code & kLookMask) {
      case kLookSelected:
        lv_obj_add_style(btn, &theme::selected_style(), 0);
        lv_obj_add_style(btn, &theme::selected_border_style(), 0);
        break;
      case kLookUnconfirmed:
        lv_obj_add_style(btn, &local_styles().unconfirmed, 0);
        break;
      case kLookFlash:
        lv_obj_add_style(btn, &theme::flash_style(), 0);
        lv_obj_add_style(btn, &theme::flash_border_style(), 0);
        break;
      default:
        break;
    }
    if ((code & kDim) != 0) {
      lv_obj_add_style(btn, &local_styles().dim, 0);
    }

    // The leading glyph: a check (selected) or the hollow ring (our unconfirmed choice).
    if (marks_[i] != nullptr) {
      lv_obj_delete(marks_[i]);
      marks_[i] = nullptr;
    }
    const uint8_t mark = code & kMarkMask;
    if (mark == kMarkCheck) {
      lv_obj_t *check = lv_label_create(btn);
      lv_label_set_text(check, LV_SYMBOL_OK);
      lv_obj_set_style_text_font(check, &lv_font_montserrat_16, 0);
      lv_obj_move_to_index(check, 0);
      marks_[i] = check;
    } else if (mark == kMarkRing) {
      lv_obj_t *ring = make_ring(btn);
      lv_obj_move_to_index(ring, 0);
      marks_[i] = ring;
    }

    // The default marker, after the text.
    if (dots_[i] != nullptr) {
      lv_obj_delete(dots_[i]);
      dots_[i] = nullptr;
    }
    if ((code & kDot) != 0) {
      dots_[i] = make_dot(btn);
    }
  }
}

// ============================================================================
// Events
// ============================================================================

void LVButtonGroup::on_button_clicked(lv_event_t *e) {
  auto *self = static_cast<LVButtonGroup *>(lv_event_get_user_data(e));
  // A click that ends a swipe, or a touch that only woke a dark screen, does not select.
  if (self == nullptr || !lv_click_guard_accept(e)) {
    return;
  }
  lv_obj_t *btn = lv_event_get_current_target_obj(e);
  const size_t index = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
  if (self->on_button_ != nullptr) {
    self->on_button_(self->user_, index);  // may delete `self`: touch nothing of it afterwards
  }
}

void LVButtonGroup::on_root_size_changed(lv_event_t *e) {
  auto *self = static_cast<LVButtonGroup *>(lv_event_get_user_data(e));
  if (self != nullptr && self->root_ != nullptr && lv_event_get_target(e) == self->root_) {
    self->apply_layout();
  }
}

void LVButtonGroup::on_group_size_changed(lv_event_t *e) {
  auto *self = static_cast<LVButtonGroup *>(lv_event_get_user_data(e));
  if (self != nullptr && self->group_ != nullptr && lv_event_get_target(e) == self->group_) {
    self->apply_font();
  }
}

void LVButtonGroup::on_resolution_changed(lv_event_t *e) {
  auto *self = static_cast<LVButtonGroup *>(lv_event_get_user_data(e));
  if (self != nullptr) {
    self->apply_layout();
  }
}

void LVButtonGroup::on_deleted(lv_event_t *e) {
  auto *self = static_cast<LVButtonGroup *>(lv_event_get_user_data(e));
  if (self == nullptr || lv_event_get_target(e) != self->root_) {
    return;
  }
  // The root is going away (our own destructor, or its parent page): forget everything that
  // hung off it, and stop listening to the display.
  if (self->display_ != nullptr) {
    lv_display_remove_event_cb_with_user_data(self->display_, on_resolution_changed, self);
    self->display_ = nullptr;
  }
  self->root_ = nullptr;
  self->key_label_ = nullptr;
  self->group_ = nullptr;
  self->message_label_ = nullptr;
  self->button_count_ = 0;
  std::memset(self->buttons_, 0, sizeof(self->buttons_));
  std::memset(self->texts_, 0, sizeof(self->texts_));
  std::memset(self->marks_, 0, sizeof(self->marks_));
  std::memset(self->dots_, 0, sizeof(self->dots_));
}
