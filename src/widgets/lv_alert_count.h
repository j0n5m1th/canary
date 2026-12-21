#pragma once

#include "lvgl.h"

#include "widgets/lv_polled_key_value.h"

// How many alerts are active right now, from the page wiring's data source
// (src/alerts/ for the real card; the widget itself knows no domain header).
using LVAlertCountProvider = size_t (*)();

// The Pre-Match page's "Alert Count": a key/value card whose value is the number
// of active Systemcore alerts (the provider above, whose real one counts the
// table fed by alerts_hub.h), and which is a button: a tap calls on_tap (the page
// manager passes a function that opens the "Alerts" page). Not NT4-bound, like
// LVAlertsList, so it costs no subscription slot.
//
// The card is the one place besides the command button / selectable where a
// widget is tappable, so its tap goes through lv_click_guard: a swipe that
// starts on it, or a touch that only woke a dark screen, is not a tap.
class LVAlertCount {
public:
  using TapCallback = void (*)();

  // One card per screen (today: the one Pre-Match page's): the provider is the
  // most recently constructed card's, exactly as the fixed data source was
  // before it became a parameter.
  LVAlertCount(lv_obj_t *parent, const char *key, TapCallback on_tap, LVAlertCountProvider provider,
               uint32_t poll_rate_limit_ms = kDefaultPollRateLimitMs);

  // The page manager lives in SRAM, so it creates and destroys this card through these
  // two out-of-line calls instead of inlining the allocation, construction and
  // destruction of a card into itself (see CLAUDE.md on SRAM headroom).
  static LVAlertCount *create(lv_obj_t *parent, const char *key, TapCallback on_tap,
                              LVAlertCountProvider provider);
  static void destroy(LVAlertCount *card);

  LVAlertCount(const LVAlertCount &) = delete;
  LVAlertCount &operator=(const LVAlertCount &) = delete;

  // Call once per main-loop iteration (the count is read at the polled
  // key/value's own rate limit).
  void poll();

  lv_obj_t *object() const;

  // The text the card shows for the provider's current count ("0", "3", ...).
  // Exposed for the unit test; also the card's LVPolledKeyValueProvider.
  static bool provide(char *out, size_t out_size);

private:
  static void on_click(lv_event_t *e);

  LVPolledKeyValue value_;
  TapCallback on_tap_;
};
