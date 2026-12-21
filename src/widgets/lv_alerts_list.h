#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"

#include "widgets/lv_key_value.h"
#include "widgets/lv_pool_allocated.h"
#include "poll_rate_limiter.h"

// Severity, as the provider hands it over -- the widget's own vocabulary, not
// the alerts table's enum. kUnknown is anything the data source cannot rank
// (a PATH message not yet received, or a level value it doesn't know), shown
// as "?" in the plain secondary tone; anything outside the named values maps
// to it.
enum class LVAlertsListLevel : int8_t {
  kUnknown = -1,
  kHigh = 0,
  kMedium = 1,
  kLow = 2,
};

// One alert to show: its severity plus what to print. The strings are borrowed:
// they must stay valid until the provider is next called (the LVSystemMenuRow
// contract) -- poll() copies them into the row's own buffers meanwhile.
struct LVAlertsListRow {
  LVAlertsListLevel level = LVAlertsListLevel::kUnknown;
  const char *id = nullptr;    // e.g. "pigeon" -- the row key reads "[HIGH] pigeon"
  const char *text = nullptr;  // the message shown as the row's value
};

// Fills `out` with up to `max` active alerts, most severe first (the ordering
// rule lives with the data source, not here -- see src/alerts/), and returns
// how many it wrote.
using LVAlertsListProvider = size_t (*)(LVAlertsListRow *out, size_t max);

// Renders the currently-active alerts (the Systemcore's diagnostics hub feed,
// src/alerts/) as a scrollable, one-row-per-alert list -- the "whole page"
// widget for the built-in "Alerts" page, the same full-page role NT4Field
// plays for "Field" (see mounted_page.cpp's mount(), which stretches this
// the same two ways). Not NT4-bound -- like LVPolledKeyValue, this has no NT4
// topic at all, since the alerts come from the Systemcore's diagnostics hub
// (src/alerts/alerts_hub.h), not from this board's own NetworkTables
// connection. Where they come from is the provider's business (the page
// wiring passes the alerts table's, see src/alerts/alerts_providers.h), so
// this widget builds and runs on the host against any provider.
//
// Pool-allocated (LVPoolAllocated): its poll scratch and row key labels add up
// to a few KB, and the C heap is the SRAM headroom, so they are paid only
// while an alerts page is open.
class LVAlertsList : public LVPoolAllocated {
public:
  explicit LVAlertsList(lv_obj_t *parent, LVAlertsListProvider provider,
                        uint32_t poll_rate_limit_ms = kDefaultPollRateLimitMs);

  ~LVAlertsList();

  LVAlertsList(const LVAlertsList &) = delete;

  LVAlertsList &operator=(const LVAlertsList &) = delete;

  // Call once per main-loop iteration. Calls the provider (the alerts page
  // passes the alerts table's, src/alerts/alerts_providers.h) and, at most
  // once every poll_rate_limit_ms, rebuilds which rows are shown/hidden and
  // what each says -- alerts
  // change occasionally (a robot restart, a sensor fault clearing), not
  // every tick, so there's no reason to touch LVGL more often than that.
  void poll();

  lv_obj_t *object() const;

private:
  // Rows are a lazily-grown pool: rows_[i] starts null and is only
  // constructed the first time poll() actually needs slot i, then kept
  // (just hidden via LV_OBJ_FLAG_HIDDEN, never destroyed) once made --
  // see poll()'s own comment for why this matters. This bounds the
  // WORST CASE at kMaxRows widgets' worth of LVGL memory, but typical
  // cost tracks however many alerts have actually been active
  // simultaneously so far, not this constant. Sized past what's been
  // observed in practice (a handful of vendor-library alerts plus a
  // robot program's own) with headroom; an active count beyond this
  // many is simply not all shown, rather than growing further at
  // runtime out of LVGL's fixed, non-growing memory pool.
  static constexpr size_t kMaxRows = 12;

  lv_obj_t *root_ = nullptr;
  LVKeyValue *rows_[kMaxRows] = {};

  // Backing storage for each row's key label ("[LEVEL] id"), bound with
  // lv_label_set_text_static() instead of lv_label_set_text() -- the
  // same zero-allocation-on-update reasoning as LVKeyValue's own
  // value_text_ (see lv_key_value.h): a row slot's text changes whenever
  // a different alert sorts into it, and LVGL never copies or frees a
  // static label's text, so updating it any other way would mean every
  // change either allocates+frees against LVGL's fixed, non-growing
  // memory pool (the exact resource this page's whole redesign is about
  // not exhausting) or, done via plain lv_label_set_text(), always
  // allocates. It also doubles as the "what's on screen now" baseline
  // poll() diffs against, so an unchanged row costs LVGL nothing.
  static constexpr size_t kKeyTextMax = 96;
  char key_text_[kMaxRows][kKeyTextMax] = {};

  // The level whose color each row's key label currently has -- poll()
  // only calls lv_obj_set_style_text_color() when it changes (see
  // poll()'s comment on why repeating it is not free).
  LVAlertsListLevel row_level_[kMaxRows] = {};
  bool row_level_known_[kMaxRows] = {};

  lv_obj_t *placeholder_ = nullptr;  // "No active alerts" label, shown when nothing is.

  PollRateLimiter rate_limiter_;
  LVAlertsListProvider provider_;

  // poll()'s scratch for the provider's rows: a member, not a stack local, because
  // poll() already runs deep in the main loop's and LVGL's call chain.
  LVAlertsListRow shown_[kMaxRows];
};
