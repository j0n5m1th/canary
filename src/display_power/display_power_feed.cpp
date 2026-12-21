#include "display_power/display_power_feed.h"

#include "board/board.h"
#include "pages/page_manager.h"
#include "robot_contact/robot_contact.h"

namespace {

// The page side of the screen inputs (the policy itself is display_power/display_power_policy.h): a
// page becoming active is activity that wakes a dimmed screen, and the page on screen says whether
// the screen is held on -- a camera view the user is watching rather than touching. Both reads are
// plain loads, so they run every iteration: a swipe must wake the panel at once whatever the
// ControlWord is doing, and leaving a camera view must stop holding it on at once.
void feed_page_inputs() {
  static uint32_t s_seen_page_changes;
  const uint32_t page_changes = page_manager_page_change_count();
  if (page_changes != s_seen_page_changes) {
    // Any change is one wake, even several pages' worth between two iterations.
    s_seen_page_changes = page_changes;
    canary_board_note_activity();
  }
  canary_board_set_display_held_on(page_manager_active_page_keeps_display_awake());
}

}  // namespace

void display_power_feed_poll() {
  canary_board_set_robot_state(robot_contact::state());
  feed_page_inputs();
}
