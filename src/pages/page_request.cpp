#include "pages/page_request.h"

#include <cstring>

#include "canary_nt4/nt4_canary_publishers.h"
#include "cstr_copy.h"
#include "page_keys.h"

uint32_t g_page_swipe_generation = 0;

namespace {

char s_swiped[PAGE_KEY_BUFFER_SIZE] = {};  // the user's choice, "" for none
char s_asked[PAGE_KEY_BUFFER_SIZE] = {};   // what the topics asked for when it was made

// What the topics ask for, without the user's choice.
bool topics_ask(PageRequestRefs &refs, char (&out)[PAGE_KEY_BUFFER_SIZE]) {
  return device_setting_get(refs, NT4_ACTIVE_PAGE_TOPIC, DEVICE_TOPIC_ACTIVE_PAGE, out,
                            sizeof(out));
}

}  // namespace

bool page_request_get(PageRequestRefs &refs, char *out, size_t out_size) {
  char asked[PAGE_KEY_BUFFER_SIZE] = {};
  const bool have = topics_ask(refs, asked);
  if (s_swiped[0] != '\0') {
    if (std::strcmp(asked, s_asked) == 0) {
      cstr_copy(out, out_size, s_swiped);
      return true;
    }
    s_swiped[0] = '\0';  // a new request ends the choice
  }
  if (have) {
    cstr_copy(out, out_size, asked);
  }
  return have;
}

void page_request_swipe(const char *key) {
  nt4_set_active_page(key);  // first: a lone board's write is then part of what the topics ask
  PageRequestRefs refs = {};
  topics_ask(refs, s_asked);
  cstr_copy(s_swiped, sizeof(s_swiped), key);
  ++g_page_swipe_generation;
}

void page_request_reset() {
  s_swiped[0] = '\0';
  s_asked[0] = '\0';
}
