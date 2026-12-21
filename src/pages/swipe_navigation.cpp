#include "pages/swipe_navigation.h"

#include <cstring>

#include "cstr_copy.h"
#include "nt4/networktables_ws.h"
#include "pages/page_manager.h"
#include "pages/swipe_tiers.h"

// What a swipe leaves behind: the page it requested (the navigation position a second swipe steps
// from) and the direction it slides in from. Its own file, in flash, because it runs once per
// swipe and page_manager.cpp runs from SRAM.

namespace {

// The page the last swipe requested, and the page change count at that moment: it is the navigation
// position until any page change (the request landing, or anything else) makes the page on screen
// the position again.
char s_requested_key[PAGE_KEY_BUFFER_SIZE] = {};
uint32_t s_requested_at_change = 0;

// The direction of the swipe that is about to change the page, and when it was requested.
page_transition::Direction s_pending_slide = page_transition::Direction::kNone;
uint32_t s_pending_slide_ms = 0;

}  // namespace

const char *page_manager_navigation_key() {
  if (s_requested_key[0] != '\0' && page_manager_page_change_count() == s_requested_at_change) {
    return s_requested_key;
  }
  // The page on screen is where the user is, and so the page last shown in its Swipe tier.
  swipe_tiers_remember(page_manager_active_page_key());
  return page_manager_active_page_key();
}

void page_manager_request_page(const char *key, page_transition::Direction direction) {
  nt4_set_active_page(key);
  // The send can fail (no value mirrored locally): then no request is outstanding, the page will
  // not move, and the next swipe must step from the page on screen, not from this one.
  char mirrored[PAGE_KEY_BUFFER_SIZE];
  if (!nt4_get_string(PAGE_MANAGER_ACTIVE_PAGE_TOPIC, mirrored, sizeof(mirrored)) ||
      std::strcmp(mirrored, key) != 0) {
    return;
  }
  s_pending_slide = direction;
  s_pending_slide_ms = lv_tick_get();
  cstr_copy(s_requested_key, sizeof(s_requested_key), key);
  s_requested_at_change = page_manager_page_change_count();
  swipe_tiers_remember(key);
}

page_transition::Direction swipe_navigation_take_slide() {
  const page_transition::Direction direction = s_pending_slide;
  s_pending_slide = page_transition::Direction::kNone;
  return lv_tick_get() - s_pending_slide_ms > page_transition::kHintValidMs
             ? page_transition::Direction::kNone
             : direction;
}
