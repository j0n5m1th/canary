#include "lv_click_guard.h"

#include "touch_click_guard.h"

namespace {

// The press that is in progress. LVGL has one pointer, so one record serves every
// guarded object: a CLICKED always follows the PRESSED of the object it is sent to
// (LVGL only sends it to an object the press began on).
struct PressOrigin {
  int32_t x = 0;
  int32_t y = 0;
  bool valid = false;
};

PressOrigin s_press;
LVClickGuardDarkSource s_dark_source = nullptr;

void on_pressed(lv_event_t *e) {
  lv_indev_t *indev = lv_event_get_indev(e);
  if (indev == nullptr) {
    return;
  }
  lv_point_t point = {0, 0};
  lv_indev_get_point(indev, &point);
  s_press.x = point.x;
  s_press.y = point.y;
  s_press.valid = true;
}

}  // namespace

void lv_click_guard_attach(lv_obj_t *obj) {
  lv_obj_add_event_cb(obj, on_pressed, LV_EVENT_PRESSED, nullptr);
}

bool lv_click_guard_accept(lv_event_t *e) {
  lv_indev_t *indev = lv_event_get_indev(e);
  if (indev == nullptr) {
    return true;  // not from the pointer: nothing to judge
  }
  lv_point_t release = {0, 0};
  lv_indev_get_point(indev, &release);
  const bool dark = s_dark_source != nullptr && s_dark_source();
  const bool allowed =
      touch_click::click_may_act(s_press.valid, s_press.x, s_press.y, release.x, release.y, dark);
  s_press.valid = false;  // spent: a click never judges against a stale press
  return allowed;
}

bool lv_click_guard_touch_is_dark() {
  return s_dark_source != nullptr && s_dark_source();
}

void lv_click_guard_set_dark_touch_source(LVClickGuardDarkSource source) {
  s_dark_source = source;
}
