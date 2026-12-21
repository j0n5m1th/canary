#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_pool_allocated.h"
#include "widgets/selectable_state.h"

// The LVGL presentation of the Selectable: the card at rest (LVSelectableCard)
// and the picker overlay (LVSelectablePicker). Purely presentational -- no NT4, no
// clock: everything drawn comes from selectable_state.h's plain types, and a tap is
// reported through function pointers. NT4Selectable (nt4_widgets/) owns the state and
// supplies the glue (nt4_selectable_view.cpp). Host-tested by
// tests/widgets/test_lv_selectable.cpp and pinned by the golden scenes in
// tools/lv_preview/golden_render.cpp.
//
// The picker's code is in this file's translation unit and nowhere in the SRAM-resident
// set (ld/default_text_excludes.incl): it runs once per open/refresh, never per
// main-loop pass, so it stays in flash.

namespace lv_selectable {

// Geometry of the picker for a display of this size. Derived from the real display, not
// hard-coded: a short side under kCompactBelowPx (the 320x172 LCD147) gets the compact
// layout, anything else (the 456x280 AMOLED164, in either orientation) the full one.
struct Layout {
  bool compact;           // no header strip; the close action is the list's last row
  int32_t row_height;     // every row, and the close row
  int32_t header_height;  // 0 when compact
  int32_t close_width;    // the header's close button (0 when compact)
};

constexpr int32_t kCompactBelowPx = 200;

constexpr Layout layout_for(int32_t hor_res, int32_t ver_res) {
  const int32_t short_side = hor_res < ver_res ? hor_res : ver_res;
  return short_side < kCompactBelowPx ? Layout{true, 44, 0, 0} : Layout{false, 48, 40, 56};
}

}  // namespace lv_selectable

// ============================================================================
// The card
// ============================================================================

// The selectable as it sits in the page grid: key label left, the current choice right (with
// a state marker), a chevron at the far edge. The whole card is the tap target.
class LVSelectableCard {
public:
  LVSelectableCard(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb,
                   void *click_user_data);

  ~LVSelectableCard();

  LVSelectableCard(const LVSelectableCard &) = delete;

  LVSelectableCard &operator=(const LVSelectableCard &) = delete;

  // Repaints from `card` (copies the text). A no-op for an unchanged card.
  void show(const SelectableCard &card);

  lv_obj_t *object() const {
    return root_;
  }
  bool narrow() const {
    return narrow_;
  }  // key stacked over the value (a card under 300 px wide)
  lv_obj_t *key_label() const {
    return key_label_;
  }
  lv_obj_t *value_label() const {
    return value_label_;
  }

  // The state marker objects, for tests: the check / "default" label and the hollow ring.
  lv_obj_t *marker_label() const {
    return marker_label_;
  }
  lv_obj_t *ring() const {
    return ring_;
  }
  lv_obj_t *chevron() const {
    return chevron_;
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *body_ = nullptr;
  lv_obj_t *value_label_ = nullptr;
  lv_obj_t *marker_label_ = nullptr;
  lv_obj_t *ring_ = nullptr;
  lv_obj_t *chevron_ = nullptr;

  char text_[SelectableLimits::kTextBufBytes] =
      {};  // the value last shown (the label may hold a cut copy)
  bool narrow_ = false;
  bool chevron_squeezed_ = false;  // too narrow to spare room for the chevron: the value keeps it
  bool tappable_shown_ = false;
  bool key_hidden_ =
      false;  // a card too short to stack the key over the value shows the value alone
  bool room_for_tag_ = true;
  bool has_shown_ = false;
  SelectableCardState state_ = SelectableCardState::kNoData;
  bool dimmed_ = false;
  bool tappable_ = false;
  bool default_marker_ = false;

  void apply_layout(bool narrow, bool key_hidden = false);
  void fit_key_width();

  static void on_size_changed(lv_event_t *e);
};

// ============================================================================
// The picker overlay
// ============================================================================

// What the picker shows. Pointers must stay valid for the call only (the picker copies the
// options it needs to detect a change).
struct LVSelectablePickerModel {
  const SelectableOptions *options = nullptr;
  int highlight = -1;        // the selected row (-1 none)
  int default_index = -1;    // the robot's default, tagged (-1 none)
  bool unconfirmed = false;  // the highlight is our unconfirmed choice (warning color, hollow ring)
  int flash = -1;            // a row just chosen, drawn flashed (-1 none)
  const char *title = "";    // the selectable's key (the header's label)
  int32_t inset_px = 0;      // the safe-area margin around the overlay's content (read at creation)
};

// Reports the user's touches. Called from LVGL event handlers; a callback may delete the
// picker (it is how a row tap closes it), so the picker touches nothing of itself after
// calling one.
struct LVSelectablePickerListener {
  void (*row)(void *user, size_t index) = nullptr;  // a row was tapped
  void (*close)(void *user) = nullptr;              // the close button / close row was tapped
  void (*touch)(void *user) = nullptr;              // any touch inside the overlay
  void *user = nullptr;
};

// The full-screen overlay on lv_layer_top() (NOT the page container: that one is shifted for
// burn-in and swiped, and gets no touches while a modal is up). Created covering the page and
// the page indicator, deleted by the destructor, which is idempotent with the LVGL object's own
// deletion (nothing is left on the top layer, and no callback can arrive afterwards).
//
// Rows exist only while this object does. The overlay is not shifted for burn-in (it is up for
// at most 30 s by the owner's idle close).
//
// Orientation: the overlay is sized 100% x 100% of the top layer and lays itself out with flex,
// so a display rotation while it is open simply re-lays it out (rows stay full width and fixed
// height, the list takes the rest); there is nothing to close or rebuild.
class LVSelectablePicker : public LVPoolAllocated {
public:
  LVSelectablePicker(const LVSelectablePickerListener &listener,
                     const LVSelectablePickerModel &model);

  ~LVSelectablePicker();

  LVSelectablePicker(const LVSelectablePicker &) = delete;

  LVSelectablePicker &operator=(const LVSelectablePicker &) = delete;

  // Something shown changed: a different option list (the rows are rebuilt and the scroll
  // position kept), or only the selection / default / flash (the affected rows are restyled).
  void update(const LVSelectablePickerModel &model);

  lv_obj_t *overlay() const {
    return overlay_;
  }
  lv_obj_t *list() const {
    return list_;
  }
  lv_obj_t *close_button() const {
    return close_button_;
  }  // nullptr when compact

  // The row for option `index` (nullptr out of range), and the compact layout's close row.
  lv_obj_t *row(size_t index) const;
  lv_obj_t *close_row() const {
    return close_row_;
  }

  size_t row_count() const {
    return row_count_;
  }
  const lv_selectable::Layout &layout() const {
    return layout_;
  }

private:
  LVSelectablePickerListener listener_;
  lv_selectable::Layout layout_;

  lv_obj_t *overlay_ = nullptr;
  lv_obj_t *header_ = nullptr;
  lv_obj_t *close_button_ = nullptr;
  lv_obj_t *list_ = nullptr;
  lv_obj_t *close_row_ = nullptr;

  lv_obj_t *rows_[SelectableLimits::kMaxOptions] = {};
  lv_obj_t *marks_[SelectableLimits::kMaxOptions] = {};   // each row's check / ring (or null)
  uint8_t row_look_[SelectableLimits::kMaxOptions] = {};  // what each row is drawn as (see .cpp)
  lv_obj_t *tag_ = nullptr;                               // the "default" tag, on one row
  size_t row_count_ = 0;

  // What the rows were built from: the option count and a hash of their text (not a copy of the
  // 16 x 32-byte list), to tell a changed list from a changed selection.
  uint32_t shown_count_ = 0;
  uint64_t shown_hash_ = 0;
  int default_index_ = -1;
  LVSelectablePickerModel last_ = {};

  void build_rows(const SelectableOptions &options, const LVSelectablePickerModel &model);
  void restyle_rows(const LVSelectablePickerModel &model);
  void scroll_to_row(int index);

  static void on_row_clicked(lv_event_t *e);
  static void on_close_clicked(lv_event_t *e);
  static void on_touched(lv_event_t *e);
  static void on_deleted(lv_event_t *e);
};
