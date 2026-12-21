#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "widgets/selectable_state.h"

// The LVGL presentation of the Selectable BUTTON GROUP (WidgetType "button_group"): the robot's
// options (at most SelectableLimits::kMaxButtonGroupOptions) as a row of equal buttons, in the
// robot's order; one tap on a button selects it at once. Purely presentational -- no NT4, no clock:
// what is drawn comes from LVButtonGroupModel, a tap is reported through one function pointer.
// NT4Selectable (nt4_widgets/, SelectableMode::kButtonGroup) owns the state and supplies the glue
// (nt4_button_group_view.cpp). Host-tested by tests/widgets/test_lv_button_group.cpp and pinned by
// the golden scenes in tools/lv_preview/golden_render.cpp.
//
// Flash-resident on purpose (not in ld/default_text_excludes.incl): it is rebuilt when the option
// list changes and restyled when the selection does, never per main-loop pass.
//
// Layout (everything is re-flowed in place, no rebuild, on a size or orientation change):
//   - ORIENTATION follows the display, not the widget's shape: a landscape display (wider than
//     tall) lays the buttons out left to right in option order, a portrait one top to bottom, one
//     row per option. Buttons are equal-sized and stretch to fill the group (flex grow).
//   - The KEY label (the widget's label) sits in a small strip above the buttons when the widget is
//     at least kStripMinHeightPx tall (two grid rows on either board) or the group is vertical
//     (portrait: the label is at the top); a shorter (one-row) landscape group puts the key at the
//     left of the row, with the buttons filling the rest. Ellipsis when it does not fit.
//   - Option text is Montserrat 24 when the buttons are tall enough and every option fits at that
//     size, else 20, then smaller as the buttons get shorter; single line, "..." ellipsis (display
//     only: a tap reports the option's index and the owner publishes the exact original string).
//   - A list that is not drawn as buttons (not announced, no options, too many) shows its message
//     on a card instead, centered under the key; there are no buttons and nothing to tap.
//
// Sizes are never negative and nothing crashes at tiny sizes: text is clipped or ellipsized, never
// laid out outside its button.

namespace lv_button_group {

// A group at least this tall (px) has its key label in a strip above the buttons. One landscape
// grid row is ~63 px on the AMOLED164 and ~37 px on the LCD147, two rows ~129 / ~75 px.
constexpr int32_t kStripMinHeightPx = 72;

// A one-row group's key label never takes more than this share of the width.
constexpr int32_t kInlineKeyMaxPercent = 35;

constexpr int32_t kGapPx = 3;     // between buttons
constexpr int32_t kRadiusPx = 8;  // every button's corner radius
constexpr size_t kMaxButtons = SelectableLimits::kMaxButtonGroupOptions;

// The option text's font for buttons of this size: Montserrat 24 if the buttons are at least
// kBigFontMinHeightPx tall and the widest option (`widest_text_px`, measured at 24 px) fits the
// button's text room `text_room_px`, else 20 down to 14 as the height allows.
constexpr int32_t kBigFontMinHeightPx = 40;

// ---- Orientation and the "too small" check -----------------------------------------------------------
//
// A group is horizontal in landscape and vertical in portrait *when its buttons have room that way*: the
// declared footprint can be wide and short in a portrait hold (a one-row group is ~57 px tall on an 8-row
// grid), where stacking three buttons leaves them 6 px tall -- so the other direction is used when only it
// fits. When neither does, the card says so ("Too small") instead of crowding its buttons on top of each other.
constexpr int32_t kMinButtonWidthPx = 48;  // a button must be at least this wide ...
constexpr int32_t kMinButtonHeightPx =
    22;                              // ... and this tall (a 16 px option text with a little air)
constexpr int32_t kKeyStripPx = 24;  // the key label's strip above the buttons (Montserrat 20)

struct Orientation {
  bool vertical;
  bool fits;
};

// `w` x `h` is the whole card; `count` buttons. The key sits above the buttons when the group is vertical
// or the card is at least kStripMinHeightPx tall, otherwise beside them (which costs no height).
inline Orientation choose_orientation(bool prefer_vertical, size_t count, int32_t w, int32_t h) {
  const int32_t n = count == 0 ? 1 : static_cast<int32_t>(count);
  const int32_t gaps = kGapPx * (n - 1);
  auto fits = [&](bool vertical) {
    const bool key_above = vertical || h >= kStripMinHeightPx;
    const int32_t avail_h = h - (key_above ? kKeyStripPx : 0);
    const int32_t button_w = vertical ? w : (w - gaps) / n;
    const int32_t button_h = vertical ? (avail_h - gaps) / n : avail_h;
    return button_w >= kMinButtonWidthPx && button_h >= kMinButtonHeightPx;
  };
  if (count == 0 || fits(prefer_vertical)) {
    return {prefer_vertical, true};
  }
  if (fits(!prefer_vertical)) {
    return {!prefer_vertical, true};
  }
  return {prefer_vertical, false};
}
const lv_font_t *option_font_for(int32_t button_height_px, int32_t text_room_px,
                                 int32_t widest_text_at_24_px);

}  // namespace lv_button_group

// What the group shows. Pointers need only be valid for the call.
struct LVButtonGroupModel {
  const SelectableOptions *options = nullptr;  // the buttons (the first kMaxButtons of them)
  const char *message = nullptr;               // when set: no buttons, this text on a card
  bool message_is_warning = false;             // the message in the warning color
  int selected = -1;                           // the selected button (-1 none)
  bool unconfirmed = false;  // `selected` is our unconfirmed choice (warning text, hollow ring)
  int default_index = -1;    // the robot's default, marked with a dot unless selected (-1 none)
  int flash = -1;            // a button just tapped, drawn flashed (-1 none)
  bool dimmed = false;       // link down / clock not synced: faded, no markers
};

class LVButtonGroup {
public:
  // `on_button(user, index)` is called for a tap (a CLICKED the click guard accepts) on a button.
  // It may delete the group.
  using ButtonCallback = void (*)(void *user, size_t index);

  LVButtonGroup(lv_obj_t *parent, const char *key, ButtonCallback on_button, void *user);

  ~LVButtonGroup();

  LVButtonGroup(const LVButtonGroup &) = delete;

  LVButtonGroup &operator=(const LVButtonGroup &) = delete;

  // Repaints from `model`: rebuilds the buttons only when the option list changed, otherwise
  // restyles just the buttons whose look changed.
  void show(const LVButtonGroupModel &model);

  lv_obj_t *object() const {
    return root_;
  }

  // For tests.
  lv_obj_t *key_label() const {
    return key_label_;
  }
  lv_obj_t *message_label() const {
    return message_label_;
  }
  lv_obj_t *group() const {
    return group_;
  }
  size_t button_count() const {
    return button_count_;
  }
  lv_obj_t *button(size_t index) const;
  lv_obj_t *text_label(size_t index) const;
  // The button's leading glyph (the check label or the hollow ring), or nullptr.
  lv_obj_t *mark(size_t index) const;
  // The button's small default marker (a dot), or nullptr.
  lv_obj_t *default_dot(size_t index) const;
  bool vertical() const {
    return vertical_;
  }
  bool too_small() const {
    return too_small_;
  }
  bool key_above() const {
    return key_above_;
  }
  bool message_mode() const {
    return message_mode_;
  }
  const lv_font_t *option_font() const {
    return font_;
  }

private:
  ButtonCallback on_button_ = nullptr;
  void *user_ = nullptr;

  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *group_ = nullptr;
  lv_obj_t *message_label_ = nullptr;
  lv_display_t *display_ = nullptr;

  lv_obj_t *buttons_[lv_button_group::kMaxButtons] = {};
  lv_obj_t *texts_[lv_button_group::kMaxButtons] = {};
  lv_obj_t *marks_[lv_button_group::kMaxButtons] = {};
  lv_obj_t *dots_[lv_button_group::kMaxButtons] = {};
  uint8_t look_[lv_button_group::kMaxButtons] = {};
  size_t button_count_ = 0;

  // What the buttons were built from: the option count and a hash of the texts.
  uint32_t shown_count_ = 0;
  uint64_t shown_hash_ = 0;

  bool vertical_ = false;
  bool too_small_ = false;  // neither direction gives the buttons room: a "Too small" card instead
  bool key_above_ = true;
  bool message_mode_ = false;
  bool dimmed_ = false;
  bool laid_out_ = false;
  const lv_font_t *font_ = nullptr;
  int32_t widest_at_24_px_ = 0;
  bool message_warning_ = false;

  void build_buttons(const SelectableOptions &options);
  void restyle_buttons(const LVButtonGroupModel &model);
  void apply_layout();
  void apply_font();
  void set_message_mode(bool message_mode);
  bool display_is_portrait() const;

  static void on_button_clicked(lv_event_t *e);
  static void on_root_size_changed(lv_event_t *e);
  static void on_group_size_changed(lv_event_t *e);
  static void on_resolution_changed(lv_event_t *e);
  static void on_deleted(lv_event_t *e);
};
