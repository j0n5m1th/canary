#pragma once

#include "lvgl.h"
#include "widgets/lv_text_fit.h"

// Elastic's "Command" widget: a button showing a command's name that,
// when tapped, requests running it.
//
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#command
//
// Purely presentational -- knows how to look like a button and how to
// show a "currently running" state, but has no idea what a "command" is
// or how tapping it should be handled; that's NT4CommandButton's job (see
// nt4_widgets/nt4_command_button.h), which owns one of these and supplies
// the tap callback. The whole card_style() card is the tappable target
// (LV_OBJ_FLAG_CLICKABLE on root_ itself, not a separate child lv_button)
// -- this is this project's first clickable widget; every other one
// explicitly removes clickability (see lv_radial_gauge.cpp) since they're
// plain readouts, not controls.
class LVCommandButton {
public:
  LVCommandButton(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb, void *click_user_data);

  ~LVCommandButton();

  LVCommandButton(const LVCommandButton &) = delete;

  LVCommandButton &operator=(const LVCommandButton &) = delete;

  // Recolors the card to show whether the command is currently running
  // (as last read back over NT4) -- distinct from any transient
  // "just tapped" feedback, which the owner applies separately. A no-op
  // if called with the same value as the last call.
  void set_running(bool running);

  lv_obj_t *object() const;

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;

  // The label follows the card's size: the largest font in which it fits, wrapping onto as many
  // lines as the card is tall.
  void update_layout();
  static void on_size_changed(lv_event_t *event);
  const lv_font_t *font_ = nullptr;
  int32_t laid_out_w_ = 0;
  int32_t laid_out_h_ = 0;

  bool running_ = false;
  bool has_running_ = false;

  void create(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb, void *click_user_data);
};
