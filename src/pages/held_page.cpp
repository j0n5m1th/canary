#include <cstring>

#include "pages/page_request.h"
#include "cstr_copy.h"
#include "nt4/networktables_ws.h"
#include "pages/active_page_decision.h"
#include "pages/page_manager.h"

// The Held page (CONTEXT.md): the diagnostics page, opened on purpose from the System menu and left
// by the user. Its own file, in flash, because it runs once per open or leave and page_manager.cpp
// runs from SRAM. Where leaving goes is pages/active_page_decision.h's.

namespace {

// The page diagnostics was opened over, so leaving it goes back there.
char s_return_key[PAGE_KEY_BUFFER_SIZE] = {};

}  // namespace

bool page_manager_diagnostics_open() {
  return page_key_is_held(page_manager_active_page_key());
}

void page_manager_show_diagnostics() {
  char opened_over[PAGE_KEY_BUFFER_SIZE];
  cstr_copy(opened_over, sizeof(opened_over), page_manager_active_page_key());
  if (page_manager_show_held_page(PAGE_MANAGER_DIAGNOSTICS_PAGE_KEY) &&
      !page_key_is_held(opened_over)) {
    cstr_copy(s_return_key, sizeof(s_return_key), opened_over);
  }
}

void page_manager_leave_diagnostics() {
  if (!page_manager_diagnostics_open()) {
    return;
  }
  const bool connected = nt4_is_connected();
  char requested[PAGE_KEY_BUFFER_SIZE] = {};
  PageRequestRefs refs = {};
  const bool has_request = connected && page_request_get(refs, requested, sizeof(requested));
  const ActivePageLeaveCandidates candidates =
      active_page_leave_candidates(connected, s_return_key, has_request ? requested : nullptr);
  // The candidates borrow s_return_key, so it is cleared only once one has been chosen.
  for (size_t i = 0; i < candidates.count; ++i) {
    if (page_manager_show_page(candidates.keys[i])) {
      break;
    }
  }
  s_return_key[0] = '\0';
  // The user's choice of where to go outranks whatever the robot asked for (or the page set did)
  // while they were reading: only later changes move the page again.
  page_manager_discard_pending_page_inputs();
}
