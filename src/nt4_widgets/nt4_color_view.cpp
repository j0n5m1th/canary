#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_color_view.h"

#include <cstdint>
#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"
#include "widgets/lv_color_view_format.h"
#include "widgets/lv_theme_canary.h"

namespace {

lv_color_t color_for_slot(lv_color_view::PaletteSlot slot) {
  switch (slot) {
    case lv_color_view::PaletteSlot::kGood:
      return lv_theme_canary::accent();
    case lv_color_view::PaletteSlot::kWarning:
      return lv_theme_canary::warning();
    case lv_color_view::PaletteSlot::kDanger:
      return lv_theme_canary::danger();
    case lv_color_view::PaletteSlot::kInfo:
      return lv_theme_canary::info();
    case lv_color_view::PaletteSlot::kPending:
      return lv_theme_canary::pending();
  }
  // No default: on the labels above: -Werror=switch fails the build if
  // PaletteSlot gains a value, so this line stays unreachable.
  return lv_theme_canary::pending();
}

}  // namespace

// ============================================================================
// Constructor
// ============================================================================

NT4ColorView::NT4ColorView(lv_obj_t *parent, const char *key, const char *topic, Options opts)
    : LVColorView(parent, key),
      gate_(opts.poll_rate_limit_ms),
      theme_generation_(lv_theme_canary::generation()) {
  gate_.set(topic);

  // LVColorView::create() already paints the LED pending() by default
  // -- invalidate_cached_color() just ensures the first real
  // set_color() call in poll() repaints it even if that first real
  // color happens to equal pending() by coincidence.
  invalidate_cached_color();
}

// ============================================================================
// Poll
// ============================================================================

void NT4ColorView::poll() {
  // Check if the accent theme generation has moved and re-apply
  // the last palette slot if one was applied.
  if (theme_generation_ != lv_theme_canary::generation()) {
    theme_generation_ = lv_theme_canary::generation();
    if (last_was_slot_) {
      set_color(color_for_slot(static_cast<lv_color_view::PaletteSlot>(last_slot_)));
    }
  }

  if (!gate_.ready()) {
    return;
  }

  char text[16];
  if (gate_.topic().get_string(text, sizeof(text))) {
    uint32_t rgb = 0;
    if (lv_color_view::parse_hex_color(text, &rgb)) {
      last_was_slot_ = false;
      set_color(lv_color_hex(rgb));
    }
    return;
  }

  int64_t state = 0;
  if (gate_.topic().get_int(&state)) {
    auto slot = lv_color_view::palette_slot_for_state(state);
    last_was_slot_ = true;
    last_slot_ = static_cast<int8_t>(slot);
    set_color(color_for_slot(slot));
  }
}
