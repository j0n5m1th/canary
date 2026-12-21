#include "input/hold_decision.h"

#include "pages/page_manager.h"
#include "widgets/page_modal.h"

bool hold_opens_menu_now() {
  HoldFacts facts;
  facts.modal_open = page_modal_is_open();
  // Only asked when no modal is open: the hit test matters only for a hold that could open the menu.
  facts.on_long_press_owner = !facts.modal_open && page_manager_last_touch_is_on_long_press_owner();
  facts.camera_view_up = page_manager_active_page_keeps_display_awake();
  return hold_opens_menu(facts);
}
