#pragma once

#include "lvgl.h"
#include "lv_toggle_switch_layout.h"

// A toggle switch: a key label and an on/off switch on the raised card every
// widget shares, in the style of Elastic's "Toggle Switch"
// (https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#toggle-switch).
//
// Purely presentational, like LVCommandButton: it knows how to look on, off or
// not yet known, and has no idea what a tap does; NT4ToggleSwitch (see
// nt4_widgets/nt4_toggle_switch.h) owns one, supplies the tap callback and drives
// set_state(). The whole card is the tappable target (LV_OBJ_FLAG_CLICKABLE on
// the card, the switch inside is only a picture), so a finger does not have to
// find a 14 px thumb. The layout follows the card's size (lv_toggle_switch_layout.h).
class LVToggleSwitch {
public:
  LVToggleSwitch(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb, void *click_user_data);

  ~LVToggleSwitch();

  LVToggleSwitch(const LVToggleSwitch &) = delete;

  LVToggleSwitch &operator=(const LVToggleSwitch &) = delete;

  // What to draw: `known` false (nothing seen yet) draws the switch dimmed in its
  // off position; otherwise it shows `on`. A no-op for the same arguments.
  void set_state(bool known, bool on);

  lv_obj_t *object() const;

  // For tests: the switch picture.
  lv_obj_t *switch_object() const {
    return switch_;
  }
  lv_obj_t *key_label() const {
    return key_label_;
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *switch_ = nullptr;

  bool known_ = false;
  bool on_ = false;
  bool has_state_ = false;

  lv_toggle_switch_layout::Plan plan_{};
  bool has_plan_ = false;
  void update_layout();
  void apply_layout(const lv_toggle_switch_layout::Plan &plan);
  static void on_size_changed(lv_event_t *event);

  void create(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb, void *click_user_data);
};
