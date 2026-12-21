// Runtime benchmark for page_def_parse(): the time to parse and validate one
// page definition near the 8,000-byte limit (8 widgets, pretty-printed and padded
// with whitespace). Not a ctest test: it exits 0 unless the page does not parse.
//
// Build & run (same host toolchain as the unit tests):
//   cmake -S tests -B tests/build && cmake --build tests/build --config Release --target bench_page_def_json
//   tests/build/Release/bench_page_def_json[.exe]
//
// The RP2350 runs this same C at 150 MHz against the host's ~3-4 GHz, so the
// absolute number scales by roughly the clock ratio (and the board's flash cache):
// compare before/after on the same host, not host against board.

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "page_def_json.h"

#define ITERATIONS 20000

int main(void) {
  static char doc[PAGE_DEF_MAX_BYTES + 1];
  size_t n = 0;
  n += (size_t)snprintf(doc + n, sizeof(doc) - n,
                        "{\n  \"version\": 1,\n  \"order\": 10,\n  \"hidden\": false,\n"
                        "  \"landscape\": { \"grid\": [8, 4] },\n"
                        "  \"portrait\": { \"grid\": [4, 8] },\n  \"widgets\": [\n");
  for (int i = 0; i < 8; ++i) {
    n += (size_t)snprintf(
        doc + n, sizeof(doc) - n,
        "%s    {\n      \"type\": \"numeric\",\n      \"topic\": \"/Robot/Subsystem%d/Distance\",\n"
        "      \"label\": \"Distance %d\",\n      \"decimals\": 2,\n      \"unit\": \" m\",\n"
        "      \"landscape\": { \"at\": [%d, %d], \"size\": [2, 1] },\n"
        "      \"portrait\": { \"at\": [%d, %d], \"size\": [2, 1] }\n    }",
        i ? ",\n" : "", i, i, (i % 4) * 2, i / 4, (i % 2) * 2, i / 2);
  }
  n += (size_t)snprintf(doc + n, sizeof(doc) - n, "\n  ]\n}");
  // Pad with trailing whitespace up to the limit.
  while (n < PAGE_DEF_MAX_BYTES) {
    doc[n] = (n % 80 == 0) ? '\n' : ' ';
    ++n;
  }
  doc[n] = '\0';

  static page_def_t page;
  page_def_error_t err;
  if (!page_def_parse(doc, n, &page, &err)) {
    char line[128];
    page_def_error_format(&err, line, sizeof(line));
    printf("the benchmark page does not parse: %s\n", line);
    return 1;
  }

  clock_t start = clock();
  for (int i = 0; i < ITERATIONS; ++i) {
    if (!page_def_parse(doc, n, &page, &err)) {
      return 1;
    }
  }
  double us = (double)(clock() - start) * 1e6 / CLOCKS_PER_SEC / ITERATIONS;
  printf("page_def_parse: %zu bytes, %d widgets: %.2f us per parse (%d iterations)\n", n,
         (int)page.widget_count, us, ITERATIONS);
  return 0;
}
