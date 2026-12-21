// Fuzz harness: the WebSocket frame header decoder (src/ws_session/ws_frame.c), the same entry points
// tests/ws_session/test_ws_frame.c calls. Besides "no crash", it checks the invariants the transport relies on.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ws_session/ws_frame.h"

#define FUZZ_REQUIRE(cond) \
  do {                     \
    if (!(cond)) {         \
      abort();             \
    }                      \
  } while (0)

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  ws_frame_header_t header;
  memset(&header, 0, sizeof(header));
  const ws_parse_result_t result = ws_parse_header(data, size, &header);

  size_t frame_len = 0;
  size_t header_len = 0;
  const bool peeked = ws_peek_frame_len(data, size, &frame_len, &header_len);

  if (result == WS_PARSE_OK) {
    FUZZ_REQUIRE(header.payload_offset + header.payload_len == header.frame_len);
    FUZZ_REQUIRE(header.frame_len <= size);
    FUZZ_REQUIRE(header.payload_len <= WS_MAX_PAYLOAD_LEN);
    FUZZ_REQUIRE(peeked && frame_len == header.frame_len && header_len == header.payload_offset);

    // The receive path unmasks a masked payload in place: do it on an exact-size copy so a
    // payload that runs past the frame is an out-of-bounds write ASan can see.
    if (header.masked && header.payload_offset >= 4 && header.payload_len > 0) {
      uint8_t *payload = (uint8_t *)malloc(header.payload_len);
      FUZZ_REQUIRE(payload != NULL);
      memcpy(payload, data + header.payload_offset, header.payload_len);
      ws_unmask(payload, header.payload_len, data + header.payload_offset - 4);
      free(payload);
    }
  } else if (result == WS_PARSE_INVALID) {
    FUZZ_REQUIRE(!peeked);
  }
  if (peeked) {
    FUZZ_REQUIRE(header_len <= frame_len);
  }
  return 0;
}
