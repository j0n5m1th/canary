#include "pages/active_page_decision.h"

#include <cstring>

#include "cstr_copy.h"
#include "debug_log.h"
#include "pages/swipe_tiers.h"

const char *active_page_decide(ActivePageMemory &memory, const ActivePageInputs &inputs) {
  const char *requested = inputs.requested;
  // A failed lookup is forgotten once the request moves on (to the page up, or to nothing) or the
  // connection changes, so asking for that page again later, once it exists, is looked up afresh.
  if (inputs.just_disconnected || inputs.just_connected || requested == nullptr ||
      std::strcmp(requested, inputs.active_key) == 0) {
    memory.unresolved_key[0] = '\0';
  }
  if (inputs.just_disconnected) {
    return PAGE_KEY_CONNECTING;
  }
  if (inputs.just_connected) {
    return requested != nullptr && swipe_tiers_find(requested) != nullptr ? requested
                                                                          : PAGE_KEY_DEFAULT;
  }
  if (requested == nullptr || std::strcmp(requested, inputs.active_key) == 0) {
    return nullptr;
  }
  // A request already known to name no page is not looked up again until a page was added since; a
  // new custom page set is retried once (docs/internals/pages.md, "Switching pages").
  const bool known_unresolved = std::strcmp(requested, memory.unresolved_key) == 0;
  if (known_unresolved && !inputs.page_set_changed) {
    return nullptr;
  }
  if (swipe_tiers_find(requested) != nullptr) {
    memory.unresolved_key[0] = '\0';
    return requested;
  }
  if (!known_unresolved) {
    // Once per distinct key, not per poll (tens of thousands a second). Normal for a moment after
    // selecting a custom page, whose definition arrives asynchronously.
    debug_log_linef("[PageManager] requested page '%s' not found (yet) -- staying on '%s'\n",
                    requested, inputs.active_key);
    cstr_copy(memory.unresolved_key, sizeof(memory.unresolved_key), requested);
  }
  return nullptr;
}

ActivePageLeaveCandidates active_page_leave_candidates(bool connected, const char *return_key,
                                                       const char *requested) {
  ActivePageLeaveCandidates out = {};
  auto add = [&out](const char *key) {
    if (key != nullptr && key[0] != '\0' && !page_key_is_held(key)) {
      out.keys[out.count++] = key;
    }
  };
  if (connected) {
    // Not back to the splash it was opened over: a connection has come up since.
    if (return_key != nullptr && std::strcmp(return_key, PAGE_KEY_CONNECTING) != 0) {
      add(return_key);
    }
    add(requested);
    add(PAGE_KEY_DEFAULT);
  }
  add(PAGE_KEY_CONNECTING);
  return out;
}

const char *active_page_vanished_fallback(size_t tier, const char *vanished_key) {
  const char *fallback = swipe_tiers_first_key(tier);
  if (fallback == nullptr) {
    fallback = PAGE_KEY_DEFAULT;
  }
  debug_log_linef("[PageManager] active page '%s' vanished, showing '%s' until it is back\n",
                  vanished_key, fallback);
  return fallback;
}
