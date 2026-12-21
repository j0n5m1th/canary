#include "widgets/page_modal.h"

// The one instance. Written by the overlay's view (open/close) and read by
// input/gesture_router.cpp's gesture handling; both run on the main loop.
namespace {
PageModalState s_modal;
}

void page_modal_note_opened() {
  s_modal.note_opened();
}

void page_modal_note_closed() {
  s_modal.note_closed();
}

bool page_modal_is_open() {
  return s_modal.open();
}

bool page_modal_active() {
  return s_modal.active();
}

bool page_modal_suppress_navigation(uint32_t now_ms) {
  return s_modal.suppress_navigation(now_ms);
}

void page_modal_reset() {
  s_modal.reset();
}
