// Fuzz harness: the custom-page JSON parser (src/pages/page_def_json.c), called as page_loader.cpp
// calls it: the exact text bytes (not NUL-terminated) and its length. Seed corpus: tests/data/pages/.

#include <stdint.h>
#include <string.h>

#include "page_def_json.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static page_def_t page;
  page_def_error_t err;
  const bool ok = page_def_parse((const char *)data, size, &page, &err);
  if (!ok) {
    char text[256];
    (void)page_def_error_format(&err, text, sizeof(text));
    (void)page_def_error_code_name(err.code);
  }
  // The key check takes a topic-name tail from the wire too.
  (void)page_def_check_key((const char *)data, size, &err);
  return 0;
}
