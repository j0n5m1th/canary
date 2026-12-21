#include "system_menu/lv_system_menu.h"

#include <cstdio>
#include <cstring>

#include "widgets/lv_click_guard.h"
#include "widgets/lv_modal_overlay.h"
#include "widgets/lv_theme_canary.h"

namespace {
namespace theme = lv_theme_canary;
using system_menu::Item;
using system_menu::kItemCount;

constexpr int32_t kRowHeight = 52;
constexpr int32_t kHeaderHeight = 40;
constexpr int32_t kCloseWidth = 56;
// An invisible margin around the X (see LVExitButton::kTapMarginPx): the first list row sits just
// under the header and is above it, so below the X the margin is shadowed by that row, which is fine.
constexpr int32_t kCloseTapMarginPx = 14;
constexpr uint32_t kTimerPeriodMs = 16;

lv_style_t &fill_style_for(Item item) {
  return item == Item::kRestartRobotCode ? theme::warning_fill_style() : theme::danger_fill_style();
}

lv_color_t frame_color_for(Item item) {
  switch (item) {
    case Item::kRestartRobotCode:
      return theme::warning();
    case Item::kRebootSystemcore:
    case Item::kUpdateFirmware:
      return theme::danger();
    case Item::kDiagnostics:
    case Item::kSaveLogs:
    case Item::kExportLogs:
      break;
  }
  return theme::text_secondary();
}

// The pointer input device (the touch panel), or nullptr.
lv_indev_t *find_pointer() {
  for (lv_indev_t *indev = lv_indev_get_next(nullptr); indev != nullptr;
       indev = lv_indev_get_next(indev)) {
    if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
      return indev;
    }
  }
  return nullptr;
}

}  // namespace

LVSystemMenu::LVSystemMenu(const LVSystemMenuListener &listener, const LVSystemMenuModel &model)
    : listener_(listener), model_(model) {
  pointer_ = find_pointer();
  const uint32_t now = lv_tick_get();
  last_touch_ms_ = now;
  guard_.open(now);
  // The finger that opened the menu may be down right now: it is read, not assumed.
  guard_.sample(pointer_ != nullptr && lv_indev_get_state(pointer_) == LV_INDEV_STATE_PRESSED);
  if (model.firmware != nullptr) {
    std::snprintf(firmware_, sizeof(firmware_), "%s", model.firmware);
  }
  model_.firmware = firmware_;

  lv_obj_t *top = lv_layer_top();

  // The shared modal scaffold (the opaque full-screen overlay, the header with the X and the
  // title, and the scrolling list) is the Selectable picker's too: widgets/lv_modal_overlay.h.
  // The events stay here, with the menu -- what this overlay does with a touch is its own.
  lv_modal_overlay::Config cfg;
  cfg.inset_px = model.inset_px;
  cfg.header_height = kHeaderHeight;
  cfg.close_width = kCloseWidth;
  cfg.title_text = "System";
  const lv_modal_overlay::Parts parts = lv_modal_overlay::build(top, cfg);
  overlay_ = parts.overlay;
  header_ = parts.header;
  close_button_ = parts.close_button;
  list_ = parts.list;

  // An invisible margin around the X: see kCloseTapMarginPx above.
  lv_obj_set_ext_click_area(close_button_, kCloseTapMarginPx);
  lv_obj_add_event_cb(close_button_, on_close_clicked, LV_EVENT_CLICKED, this);
  lv_obj_add_event_cb(overlay_, on_deleted, LV_EVENT_DELETE, this);

  build_rows();
  apply_model(model_);

  timer_ = lv_timer_create(on_timer, kTimerPeriodMs, this);
  set_listening(false);
}

LVSystemMenu::~LVSystemMenu() {
  if (timer_ != nullptr) {
    lv_timer_delete(timer_);
    timer_ = nullptr;
  }
  if (overlay_ != nullptr) {
    // Deleting the overlay fires on_deleted, which clears the pointers.
    lv_obj_delete(overlay_);
  }
  overlay_ = nullptr;
}

void LVSystemMenu::build_rows() {
  for (size_t i = 0; i < kItemCount; ++i) {
    const Item item = static_cast<Item>(i);
    lv_obj_t *row = lv_obj_create(list_);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, LV_PCT(100), kRowHeight);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(row, 12, 0);
    lv_obj_set_style_pad_right(row, 12, 0);
    lv_obj_set_style_pad_column(row, 8, 0);
    // At rest: transparent with a one-pixel divider under it. Touched: the surface color and a frame
    // in the row's own color, the moment the finger lands.
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(row, theme::divider(), 0);
    lv_obj_set_style_border_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, theme::surface(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(row, 2, LV_STATE_PRESSED);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_FULL, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(row, frame_color_for(item), LV_STATE_PRESSED);
    lv_obj_set_user_data(row, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
    if (system_menu::needs_hold(item)) {
      lv_obj_add_event_cb(row, on_row_pressed, LV_EVENT_PRESSED, this);
    } else {
      lv_click_guard_attach(row);
      lv_obj_add_event_cb(row, on_row_clicked, LV_EVENT_CLICKED, this);
    }

    // The fill: behind the text (created first), as wide as the hold has got, from the row's left
    // edge. Not part of the flex layout, and never the target of a touch.
    if (system_menu::needs_hold(item)) {
      lv_obj_t *fill = lv_obj_create(row);
      lv_obj_remove_style_all(fill);
      lv_obj_remove_flag(fill, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_remove_flag(fill, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_add_flag(fill, LV_OBJ_FLAG_FLOATING);
      lv_obj_set_pos(fill, 0, 0);
      lv_obj_set_size(fill, 0, LV_PCT(100));
      lv_obj_add_style(fill, &fill_style_for(item), 0);
      lv_obj_set_style_bg_opa(fill, LV_OPA_40, 0);
      fills_[i] = fill;
    }

    // The label over the sub-line, left; a chevron at the far edge for the row a tap opens.
    lv_obj_t *column = lv_obj_create(row);
    lv_obj_remove_style_all(column);
    lv_obj_remove_flag(column, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(column, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_height(column, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(column, 1);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(column, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(column, 0, 0);

    labels_[i] = lv_label_create(column);
    lv_label_set_text(labels_[i], system_menu::item_label(item));
    lv_obj_set_style_text_font(labels_[i], theme::font_normal(), 0);
    lv_label_set_long_mode(labels_[i], LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(labels_[i], LV_PCT(100));

    subs_[i] = lv_label_create(column);
    lv_label_set_text(subs_[i], "");
    lv_obj_set_style_text_font(subs_[i], theme::font_small(), 0);
    lv_label_set_long_mode(subs_[i], LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(subs_[i], LV_PCT(100));

    if (!system_menu::needs_hold(item)) {
      lv_obj_t *chevron = lv_label_create(row);
      lv_label_set_text(chevron, LV_SYMBOL_RIGHT);
      lv_obj_set_style_text_font(chevron, theme::font_small(), 0);
      lv_obj_set_style_text_color(chevron, theme::text_secondary(), 0);
    }
    rows_[i] = row;
  }

  // The firmware line, last: not a row, nothing to touch.
  footer_ = lv_label_create(list_);
  lv_label_set_text(footer_, "");
  lv_obj_set_style_text_font(footer_, theme::font_small(), 0);
  lv_obj_set_style_text_color(footer_, theme::text_secondary(), 0);
  lv_label_set_long_mode(footer_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(footer_, LV_PCT(100));
  lv_obj_set_style_pad_all(footer_, 12, 0);

  lv_obj_update_layout(overlay_);
}

void LVSystemMenu::set_listening(bool listening) {
  listening_ = listening;
  // A row is a touch target only while the menu is listening and the row is usable: before that
  // (the opening finger, the settle time) nothing under the finger even highlights.
  for (size_t i = 0; i < kItemCount; ++i) {
    if (rows_[i] == nullptr) {
      continue;
    }
    if (listening_ && model_.rows[i].enabled) {
      lv_obj_add_flag(rows_[i], LV_OBJ_FLAG_CLICKABLE);
    } else {
      lv_obj_remove_flag(rows_[i], LV_OBJ_FLAG_CLICKABLE);
    }
  }
  if (close_button_ != nullptr) {
    if (listening_) {
      lv_obj_add_flag(close_button_, LV_OBJ_FLAG_CLICKABLE);
    } else {
      lv_obj_remove_flag(close_button_, LV_OBJ_FLAG_CLICKABLE);
    }
  }
}

void LVSystemMenu::apply_model(const LVSystemMenuModel &model) {
  for (size_t i = 0; i < kItemCount; ++i) {
    model_.rows[i] = model.rows[i];
    // A row that is no longer busy is ready for another hold; one that became unusable lets go.
    if (!model.rows[i].busy && committed_[i]) {
      holds_[i].reset();
      committed_[i] = false;
    }
    if (!model.rows[i].enabled && active_ == i) {
      holds_[i].cancel();
      active_ = kItemCount;
    }
  }
  if (model.firmware != nullptr && model.firmware != firmware_) {
    std::snprintf(firmware_, sizeof(firmware_), "%s", model.firmware);
  }
  model_.firmware = firmware_;
  if (footer_ != nullptr) {
    if (std::strcmp(lv_label_get_text(footer_), firmware_) != 0) {
      lv_label_set_text(footer_, firmware_);
    }
    if (firmware_[0] == '\0') {
      lv_obj_add_flag(footer_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_remove_flag(footer_, LV_OBJ_FLAG_HIDDEN);
    }
  }
  set_listening(listening_);
  const uint32_t now = lv_tick_get();
  for (size_t i = 0; i < kItemCount; ++i) {
    render_row(i, now);
  }
}

void LVSystemMenu::update(const LVSystemMenuModel &model) {
  if (overlay_ == nullptr) {
    return;
  }
  apply_model(model);
}

void LVSystemMenu::render_row(size_t index, uint32_t now_ms) {
  if (rows_[index] == nullptr) {
    return;
  }
  const Item item = static_cast<Item>(index);
  const LVSystemMenuRow &row = model_.rows[index];
  const system_menu::HoldToConfirm &hold = holds_[index];

  // The sub-line: the owner's status if it gave one, else how to use the row, else (the fill
  // running) that the finger must stay.
  const char *text = row.status;
  if (text == nullptr) {
    text = hold.phase() == system_menu::HoldToConfirm::Phase::kFilling
               ? system_menu::item_holding_text(item)
               : system_menu::item_hint(item);
  }
  lv_obj_t *sub = subs_[index];
  if (std::strcmp(lv_label_get_text(sub), text) != 0) {
    lv_label_set_text(sub, text);
  }
  if (text[0] == '\0') {
    lv_obj_add_flag(sub, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(sub, LV_OBJ_FLAG_HIDDEN);
  }
  // The sub-line is quiet, except a tapped hold row (its hint flashes) and an action in progress.
  lv_color_t sub_color = theme::text_secondary();
  if (hint_flashing_[index]) {
    sub_color = theme::warning();
  } else if (row.busy) {
    sub_color = theme::text_primary();
  }
  lv_obj_set_style_text_color(sub, sub_color, 0);
  lv_obj_set_style_text_color(labels_[index],
                              row.enabled ? theme::text_primary() : theme::text_secondary(), 0);

  if (fills_[index] != nullptr) {
    const uint32_t permille =
        (row.busy || committed_[index]) ? 1000 : hold.progress_permille(now_ms);
    const int32_t width = lv_obj_get_width(rows_[index]) * static_cast<int32_t>(permille) / 1000;
    if (width != fill_px_[index]) {
      fill_px_[index] = width;
      lv_obj_set_width(fills_[index], width);
    }
  }
}

void LVSystemMenu::tick() {
  if (overlay_ == nullptr) {
    return;
  }
  const uint32_t now = lv_tick_get();
  const bool down = pointer_ != nullptr && lv_indev_get_state(pointer_) == LV_INDEV_STATE_PRESSED;
  if (down) {
    last_touch_ms_ = now;
  }
  guard_.sample(down);
  const bool accepting = guard_.accepting(now);
  if (accepting != listening_) {
    set_listening(accepting);
  }

  if (active_ < kItemCount) {
    const size_t index = active_;
    system_menu::HoldToConfirm &hold = holds_[index];
    if (!down) {
      hold.release();
    } else {
      lv_point_t point = {0, 0};
      lv_indev_get_point(pointer_, &point);
      hold.move(point.x, point.y);
      hold.tick(now);
    }
    if (hold.take_tapped()) {
      hint_flashing_[index] = true;
      hint_flash_until_ms_[index] = now + system_menu::kHintFlashMs;
    }
    const bool committed = hold.take_committed();
    if (committed) {
      committed_[index] = true;
    }
    if (!hold.pressed() || (!down && committed_[index])) {
      active_ = kItemCount;
    }
    render_row(index, now);
    if (committed && listener_.item != nullptr) {
      // May delete `this`: touch nothing of it afterwards.
      listener_.item(listener_.user, static_cast<Item>(index));
      return;
    }
  }

  for (size_t i = 0; i < kItemCount; ++i) {
    if (hint_flashing_[i] && static_cast<int32_t>(now - hint_flash_until_ms_[i]) >= 0) {
      hint_flashing_[i] = false;
      render_row(i, now);
    }
  }
}

bool LVSystemMenu::idle_expired() const {
  system_menu::IdleClose idle;
  idle.touch(last_touch_ms_);
  return idle.expired(lv_tick_get());
}

const char *LVSystemMenu::row_status_text(Item item) const {
  const lv_obj_t *sub = subs_[static_cast<size_t>(item)];
  return sub != nullptr && !lv_obj_has_flag(sub, LV_OBJ_FLAG_HIDDEN) ? lv_label_get_text(sub) : "";
}

int32_t LVSystemMenu::row_fill_width(Item item) const {
  return fill_px_[static_cast<size_t>(item)];
}

// ---- events -----------------------------------------------------------------

void LVSystemMenu::on_row_pressed(lv_event_t *e) {
  auto *self = static_cast<LVSystemMenu *>(lv_event_get_user_data(e));
  if (self == nullptr) {
    return;
  }
  const uint32_t now = lv_tick_get();
  self->last_touch_ms_ = now;
  if (!self->listening_ || self->active_ < kItemCount) {
    return;
  }
  lv_obj_t *row = lv_event_get_current_target_obj(e);
  const size_t index = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
  if (index >= kItemCount || !self->model_.rows[index].enabled) {
    return;
  }
  for (size_t i = 0; i < kItemCount; ++i) {
    if (self->committed_[i]) {
      return;  // an action is already on its way
    }
  }
  lv_point_t point = {0, 0};
  if (self->pointer_ != nullptr) {
    lv_indev_get_point(self->pointer_, &point);
  }
  self->active_ = index;
  self->holds_[index].press(now, point.x, point.y);
  self->render_row(index, now);
}

void LVSystemMenu::on_row_clicked(lv_event_t *e) {
  auto *self = static_cast<LVSystemMenu *>(lv_event_get_user_data(e));
  if (self == nullptr || !lv_click_guard_accept(e) || !self->listening_) {
    return;
  }
  lv_obj_t *row = lv_event_get_current_target_obj(e);
  const size_t index = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
  if (index >= kItemCount || !self->model_.rows[index].enabled) {
    return;
  }
  if (self->listener_.item != nullptr) {
    self->listener_.item(self->listener_.user, static_cast<Item>(index));  // may delete `self`
  }
}

void LVSystemMenu::on_close_clicked(lv_event_t *e) {
  auto *self = static_cast<LVSystemMenu *>(lv_event_get_user_data(e));
  if (self == nullptr || !lv_click_guard_accept(e) || !self->listening_) {
    return;
  }
  if (self->listener_.close != nullptr) {
    self->listener_.close(self->listener_.user);  // may delete `self`
  }
}

void LVSystemMenu::on_timer(lv_timer_t *timer) {
  auto *self = static_cast<LVSystemMenu *>(lv_timer_get_user_data(timer));
  if (self != nullptr) {
    self->tick();
  }
}

void LVSystemMenu::on_deleted(lv_event_t *e) {
  // The overlay is going away (our own destructor, or anyone cleaning the top layer): forget every
  // object that hung off it so nothing is touched afterwards.
  auto *self = static_cast<LVSystemMenu *>(lv_event_get_user_data(e));
  if (self == nullptr || lv_event_get_target(e) != self->overlay_) {
    return;
  }
  self->overlay_ = nullptr;
  self->header_ = nullptr;
  self->close_button_ = nullptr;
  self->list_ = nullptr;
  self->footer_ = nullptr;
  std::memset(self->rows_, 0, sizeof(self->rows_));
  std::memset(self->fills_, 0, sizeof(self->fills_));
  std::memset(self->labels_, 0, sizeof(self->labels_));
  std::memset(self->subs_, 0, sizeof(self->subs_));
}
