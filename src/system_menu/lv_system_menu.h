#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "system_menu/system_menu_state.h"
#include "widgets/lv_pool_allocated.h"

// The LVGL presentation of the System menu: a full-screen overlay on the top layer (the same layer and
// idiom as the Selectable picker, widgets/lv_selectable.*) with a header (the X and the
// title) over a scrolling list of rows and a firmware line. Purely presentational -- no NT4, no Systemcore:
// what each row says and whether it is usable comes in through LVSystemMenuModel, and an action is
// reported through function pointers. system_menu/system_menu.cpp owns the one instance and supplies
// the glue. Host-tested by tests/widgets/test_lv_system_menu.cpp and pinned by the golden scenes in
// tools/lv_preview/golden_render.cpp.
//
// A hold row is confirmed by holding it, with staged feedback (system_menu_state.h's HoldToConfirm):
// the row is highlighted the moment the finger lands, a fill starts after 250 ms of holding still,
// and the action is reported at 1.5 s. Lifting or moving cancels. The menu ignores the finger that
// opened it (OpeningTouchGuard). Backing out never performs anything: the X, or the owner closing
// it on a swipe right or the idle time.
//
// Flash-resident (not in ld/default_text_excludes.incl): built once per open, driven by an LVGL timer
// only while it is open, never per main-loop pass.

struct LVSystemMenuRow {
  // False: the row is dimmed and does nothing (its `status` says why).
  bool enabled = true;
  // The line under the label in place of the usual hint (a reason, "Sending...", "Requested"). nullptr:
  // the row's own hint, or the "keep holding" line while its fill runs. Not copied: it must stay valid
  // until the next update().
  const char *status = nullptr;
  // An action is in progress on this row: its fill stays full.
  bool busy = false;
};

struct LVSystemMenuModel {
  LVSystemMenuRow rows[system_menu::kItemCount];
  // The firmware line at the end of the list ("Firmware v0.3.2 (a1b2c3d)"), so someone about to flash
  // can tell it from the release they are installing; nullptr or "" for none. Copied.
  const char *firmware = nullptr;
  // The safe-area margin around the overlay's content (read at creation).
  int32_t inset_px = 0;
};

struct LVSystemMenuListener {
  // A tap on Diagnostics, or a hold row held to the end.
  void (*item)(void *user, system_menu::Item item);
  // The X was tapped.
  void (*close)(void *user);
  void *user;
};

class LVSystemMenu : public LVPoolAllocated {
public:
  LVSystemMenu(const LVSystemMenuListener &listener, const LVSystemMenuModel &model);
  ~LVSystemMenu();

  LVSystemMenu(const LVSystemMenu &) = delete;
  LVSystemMenu &operator=(const LVSystemMenu &) = delete;

  // Repaints from `model` (texts, dimming); a hold in progress on a row that became unusable ends.
  void update(const LVSystemMenuModel &model);

  // True once the time since the last touch on the screen (or the open) is the idle limit.
  bool idle_expired() const;

  // True once the opening finger has lifted and the settle time passed: rows react from then on.
  bool listening() const {
    return listening_;
  }

  // For the tests.
  lv_obj_t *overlay() const {
    return overlay_;
  }
  lv_obj_t *list() const {
    return list_;
  }
  lv_obj_t *close_button() const {
    return close_button_;
  }
  lv_obj_t *row(system_menu::Item item) const {
    return rows_[static_cast<size_t>(item)];
  }
  // The row's sub-line text, and its fill's current width in pixels.
  const char *row_status_text(system_menu::Item item) const;
  int32_t row_fill_width(system_menu::Item item) const;
  // Runs one tick of the menu's timer now (the tests drive it by hand).
  void tick();

private:
  static void on_row_pressed(lv_event_t *e);
  static void on_row_clicked(lv_event_t *e);
  static void on_close_clicked(lv_event_t *e);
  static void on_timer(lv_timer_t *timer);
  static void on_deleted(lv_event_t *e);

  void build_rows();
  void set_listening(bool listening);
  void render_row(size_t index, uint32_t now_ms);
  void apply_model(const LVSystemMenuModel &model);

  LVSystemMenuListener listener_;
  LVSystemMenuModel model_;
  char firmware_[64] = {};

  lv_obj_t *overlay_ = nullptr;
  lv_obj_t *header_ = nullptr;
  lv_obj_t *close_button_ = nullptr;
  lv_obj_t *list_ = nullptr;
  lv_obj_t *rows_[system_menu::kItemCount] = {};
  lv_obj_t *fills_[system_menu::kItemCount] = {};
  lv_obj_t *labels_[system_menu::kItemCount] = {};
  lv_obj_t *subs_[system_menu::kItemCount] = {};

  lv_timer_t *timer_ = nullptr;
  lv_indev_t *pointer_ = nullptr;

  system_menu::HoldToConfirm holds_[system_menu::kItemCount];
  int32_t fill_px_[system_menu::kItemCount] = {};
  lv_obj_t *footer_ = nullptr;
  system_menu::OpeningTouchGuard guard_;
  uint32_t last_touch_ms_ = 0;
  uint32_t hint_flash_until_ms_[system_menu::kItemCount] = {};
  bool hint_flashing_[system_menu::kItemCount] = {};
  // The row the finger is on, or kItemCount.
  size_t active_ = system_menu::kItemCount;
  bool listening_ = false;
  bool committed_[system_menu::kItemCount] = {};
};
