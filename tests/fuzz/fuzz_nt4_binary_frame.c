// Fuzz harness: the NT4 binary value-frame decoder (src/nt4/nt4_binary_frame.c), which drives the
// MessagePack reader (nt4_msgpack.c) and stores into the topic table (nt4_topics.c). Topics of every
// wire type are announced first, so a record that decodes reaches a store, not just the id lookup.

#include <stdint.h>
#include <stdlib.h>

#include "nt4_binary_frame.h"
#include "nt4_topics.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static const char *const kTypes[] = {"boolean",  "int",       "float", "double",
                                     "string",   "boolean[]", "int[]", "float[]",
                                     "double[]", "string[]",  "raw"};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  nt4_topics_reset();
  char name[16];
  for (uint32_t i = 0; i < sizeof(kTypes) / sizeof(kTypes[0]); ++i) {
    name[0] = '/';
    name[1] = 't';
    name[2] = (char)('a' + i);
    name[3] = '\0';
    nt4_topics_announce(i + 1, name, kTypes[i]);
  }

  nt4_binary_frame_stats_t stats = {0};
  nt4_binary_frame_result_t result = NT4_BINARY_FRAME_COMPLETE;
  const size_t used = nt4_binary_frame_apply_prefix(data, size, &stats, &result);
  if (used > size) {
    abort();
  }
  nt4_binary_frame_stats_t whole = {0};
  (void)nt4_binary_frame_apply(data, size, &whole);
  return 0;
}
