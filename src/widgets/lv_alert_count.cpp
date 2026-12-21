#include "lv_alert_count.h"

#include <cstdio>
#include "nothrow_new.h"

#include "lv_click_guard.h"

namespace {

// The most recently constructed card's provider: provide() is the static
// LVPolledKeyValueProvider it hands out, which has no user data to carry one
// (the same shape as LVPolledKeyValue's other providers). One card per screen
// today, so like the fixed data source this replaces, the last construction wins.
LVAlertCountProvider s_provider = nullptr;

}  // namespace

bool LVAlertCount::provide(char *out, size_t out_size) {
  if (s_provider == nullptr) {
    return false;
  }
  std::snprintf(out, out_size, "%u", static_cast<unsigned>(s_provider()));
  return true;
}

LVAlertCount::LVAlertCount(lv_obj_t *parent, const char *key, TapCallback on_tap,
                           LVAlertCountProvider provider, uint32_t poll_rate_limit_ms)
    : value_(parent, key, &LVAlertCount::provide, false, false, poll_rate_limit_ms),
      on_tap_(on_tap) {
  s_provider = provider;  // before any poll(), which is what first calls provide().
  lv_obj_t *root = value_.object();
  lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
  lv_click_guard_attach(root);
  lv_obj_add_event_cb(root, &LVAlertCount::on_click, LV_EVENT_CLICKED, this);
}

LVAlertCount *LVAlertCount::create(lv_obj_t *parent, const char *key, TapCallback on_tap,
                                   LVAlertCountProvider provider) {
  return new (kNoThrow) LVAlertCount(parent, key, on_tap, provider);
}

void LVAlertCount::destroy(LVAlertCount *card) {
  delete card;
}

void LVAlertCount::poll() {
  value_.poll();
}

lv_obj_t *LVAlertCount::object() const {
  return value_.object();
}

void LVAlertCount::on_click(lv_event_t *e) {
  if (!lv_click_guard_accept(e)) {
    return;
  }
  auto *self = static_cast<LVAlertCount *>(lv_event_get_user_data(e));
  if (self != nullptr && self->on_tap_ != nullptr) {
    self->on_tap_();
  }
}
