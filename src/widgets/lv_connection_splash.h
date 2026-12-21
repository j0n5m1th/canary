#pragma once

#include <cstdint>

#include "lvgl.h"

#include "widgets/lv_connection_splash_format.h"
#include "widgets/lv_pool_allocated.h"
#include "poll_rate_limiter.h"

// Fills `out` with what to show right now. The page wiring gets it from the
// diagnostics layer (src/diagnostics/); the widget never includes a domain
// header, so it builds and runs on the host with any provider.
using LVConnectionSplashProvider = void (*)(LVConnectionSplashModel *out);

// The "Connecting" page's one widget, shown from boot until the first NT4
// connection and again whenever a connection drops ("Reconnecting"): a spinner,
// the title and one line of detail, the servers the board is looking for (with the
// one being tried marked), the attempt counter and a hint that a long press opens
// the diagnostics page. The wording is lv_connection_splash_format.h's; the data is
// the LVConnectionSplashModel there, fetched from the provider at 4 Hz.
//
// It fills whatever cell it is given. In a wide (landscape) cell the server rows are
// name on the left and address on the right; in a narrow (portrait) one the address
// goes under the name, and the fonts step down, so it fits the 260 px page; the
// layout follows a rotation (LV_EVENT_SIZE_CHANGED) without being rebuilt.
//
// Lives in LVGL's pool (LVPoolAllocated) and in flash, like every cold widget: it is
// built once per page change, never per main-loop pass.
class LVConnectionSplash : public LVPoolAllocated {
public:
  explicit LVConnectionSplash(lv_obj_t *parent, LVConnectionSplashProvider provider,
                              uint32_t poll_rate_limit_ms = 250);
  ~LVConnectionSplash();

  // The page manager lives in SRAM, so it builds and deletes the splash through these two
  // out-of-line calls rather than inlining the allocation and destruction into itself (see
  // CLAUDE.md on SRAM headroom), as LVAlertCount does.
  static LVConnectionSplash *create(lv_obj_t *parent, LVConnectionSplashProvider provider);
  static void destroy(LVConnectionSplash *splash);

  LVConnectionSplash(const LVConnectionSplash &) = delete;
  LVConnectionSplash &operator=(const LVConnectionSplash &) = delete;

  // Call once per main-loop iteration; does its work at the rate limit.
  void poll();

  lv_obj_t *object() const {
    return root_;
  }

  // The widest cell (px) that still gets the stacked (portrait) form.
  static constexpr int32_t kStackedMaxWidthPx = 330;

  // The pure placement rule, exposed for the unit test.
  static bool is_stacked(int32_t width_px) {
    return width_px < kStackedMaxWidthPx;
  }

private:
  static constexpr size_t kMaxRows = 1;

  struct Row {
    lv_obj_t *row = nullptr;
    lv_obj_t *name = nullptr;
    lv_obj_t *address = nullptr;
    bool current = false;
    bool shown = false;
  };

  void apply_layout();
  void show(const LVConnectionSplashModel &model);
  static void on_size_changed(lv_event_t *e);

  lv_obj_t *root_ = nullptr;
  lv_obj_t *head_ = nullptr;
  lv_obj_t *spinner_ = nullptr;
  lv_obj_t *text_column_ = nullptr;
  lv_obj_t *title_ = nullptr;
  lv_obj_t *detail_ = nullptr;
  lv_obj_t *rows_box_ = nullptr;
  lv_obj_t *attempt_ = nullptr;
  lv_obj_t *hint_ = nullptr;
  Row rows_[kMaxRows];
  bool stacked_ = false;
  PollRateLimiter rate_limiter_;
  LVConnectionSplashProvider provider_;
};
