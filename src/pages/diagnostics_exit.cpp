#include "pages/diagnostics_exit.h"

#include <cstdint>

#include "pages/page_manager.h"
#include "widgets/page_modal.h"
#include "widgets/lv_exit_button.h"

namespace {

LVExitButton *s_button = nullptr;
PageModalHold s_modal;  // the navigation gate, held while the exit button is shown
// The page change count last looked at; the page is only compared when it moves.
uint32_t s_seen_change = UINT32_MAX;

void on_exit(void *) {
  // The next poll sees the page change and takes the X down.
  page_manager_leave_diagnostics();
}

}  // namespace

void diagnostics_exit_poll() {
  const uint32_t change = page_manager_page_change_count();
  if (change == s_seen_change) {
    return;
  }
  s_seen_change = change;
  const bool on_diagnostics = page_manager_diagnostics_open();
  if (on_diagnostics && s_button == nullptr) {
    s_button = new LVExitButton(PAGE_MANAGER_SAFE_AREA_INSET_PX, on_exit, nullptr);
    if (s_button != nullptr) {
      s_modal.acquire();
    }
  } else if (!on_diagnostics && s_button != nullptr) {
    delete s_button;
    s_button = nullptr;
    s_modal.release();
  }
}

bool diagnostics_exit_try_consume_gesture(BoardGesture gesture) {
  if (s_button != nullptr && gesture == BoardGesture::kSwipeRight) {
    page_manager_leave_diagnostics();
    return true;
  }
  return false;
}
