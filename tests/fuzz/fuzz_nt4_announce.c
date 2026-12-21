// Fuzz harness: the NT4 text-message parser (src/nt4/nt4_announce.c), called as the transport
// calls it: nt4_announce_apply_text_len() on the exact payload bytes, which are not NUL-terminated.

#include <stdint.h>

#include "nt4_announce.h"
#include "nt4_topics.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  nt4_topics_reset();
  (void)nt4_announce_apply_text_len((const char *)data, size);
  // A second pass over a table the first one populated: re-announces, unannounces, a full table.
  (void)nt4_announce_apply_text_len((const char *)data, size);
  return 0;
}
