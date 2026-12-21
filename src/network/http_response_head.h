#pragma once

// The one reader of an HTTP/1.x response head in the firmware: the status code, Content-Length,
// whether a Transfer-Encoding other than identity frames the body, and where the headers end. Pure
// logic (no lwIP), fed the bytes in whatever pieces TCP delivers them, and it keeps no line buffer:
// the status line is matched byte by byte, Content-Length and Transfer-Encoding are matched as their
// lines go by, and every other header is skipped.
//
// HttpGet (http_get.h) feeds every one-shot exchange through it; log_fetch (which owns its own pcb)
// reads heads the same way through log_fetch_session.h's HeadCollector.
//
// Rules: the "HTTP/1." prefix is matched case-sensitively, a Content-Length past 32 bits saturates
// instead of failing the head, and any 2xx status counts as an answer.

#include <stddef.h>
#include <stdint.h>

namespace http_head {

enum class State : uint8_t {
  kStatusLine,  // reading "HTTP/1.x NNN"; the status is complete when this is left
  kHeaders,     // status known, reading up to the blank line
  kDone,        // the blank line has been consumed: what follows is body
  kBad,         // the first bytes are not an HTTP/1.x status line
};

struct Reader {
  State state = State::kStatusLine;
  // The two headers the reader looks for; `field` is the one the current line may be.
  enum class Field : uint8_t { kLength, kEncoding };
  // kStatusLine: how many bytes of the status line were seen. kHeaders: how far this line matches
  // its field's name (then "reading the value", or "some other header").
  uint8_t n = 0;
  uint8_t eol = 0;  // progress through the CR LF CR LF that ends the head
  Field field = Field::kLength;
  bool have_length = false;
  // A Transfer-Encoding other than identity: the body is framed (chunked, ...), and this reader does
  // not decode it, so Content-Length cannot say where the body ends and the bytes are not the payload.
  bool chunked = false;
  uint16_t status = 0;
  uint32_t content_length = 0;  // saturates at UINT32_MAX
};

// Consumes bytes up to and including the blank line that ends the headers (or the byte that shows the
// status line is not HTTP/1.x); returns how many were taken. The rest of `data`, when the state is
// kDone, is body. In kDone or kBad nothing is consumed.
size_t feed(Reader *r, const uint8_t *data, size_t len);

}  // namespace http_head
