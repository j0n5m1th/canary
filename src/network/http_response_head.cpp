#include "network/http_response_head.h"

namespace http_head {

namespace {

constexpr char kLengthName[] = "content-length:";
constexpr char kEncodingName[] = "transfer-encoding:";
constexpr uint8_t kValue = 0xFE;    // the name matched: reading its value
constexpr uint8_t kOther = 0xFF;    // some other header
constexpr uint8_t kStatusLen = 12;  // "HTTP/1.x NNN"

bool is_digit(char c) {
  return c >= '0' && c <= '9';
}

void status_byte(Reader *r, char c) {
  static const char kPrefix[] = "HTTP/1.";
  bool ok;
  if (r->n < sizeof(kPrefix) - 1) {
    ok = c == kPrefix[r->n];
  } else if (r->n == 7) {
    ok = is_digit(c);  // the minor version
  } else if (r->n == 8) {
    ok = c == ' ';
  } else {
    ok = is_digit(c);
    r->status = static_cast<uint16_t>(r->status * 10 + (c - '0'));
  }
  if (!ok) {
    r->state = State::kBad;
    r->status = 0;
  } else if (++r->n == kStatusLen) {
    r->state = State::kHeaders;
    r->n = kOther;  // the rest of the status line is not a header
  }
}

char lower_case(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
}

// One byte of a header name: the first byte picks which of the two headers this line may be.
void name_byte(Reader *r, char c) {
  const char lower = lower_case(c);
  if (r->n == 0) {
    r->field = lower == 'c' ? Reader::Field::kLength : Reader::Field::kEncoding;
  }
  const char *name = r->field == Reader::Field::kLength ? kLengthName : kEncodingName;
  if (lower != name[r->n]) {
    r->n = kOther;
  } else if (name[++r->n] == '\0') {
    r->n = kValue;
    if (r->field == Reader::Field::kLength) {
      r->have_length = false;  // the last Content-Length line wins
      r->content_length = 0;
    }
  }
}

void value_byte(Reader *r, char c) {
  if (r->field == Reader::Field::kLength) {
    if (is_digit(c)) {
      const uint32_t digit = static_cast<uint32_t>(c - '0');
      r->content_length = r->content_length > (UINT32_MAX - digit) / 10
                              ? UINT32_MAX
                              : r->content_length * 10 + digit;
      r->have_length = true;
    } else if (r->have_length) {
      r->n = kOther;  // the digits ended: "12 34" is 12, not 1234
    }
  } else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
    // The first letter of the coding decides: anything but "identity" is framing the client would
    // otherwise take for body.
    r->chunked = lower_case(c) != 'i';
    r->n = kOther;
  }
}

void header_byte(Reader *r, char c) {
  if (r->n == kValue) {
    value_byte(r, c);
  } else if (r->n != kOther) {
    name_byte(r, c);
  }
  if (c == '\r') {
    r->eol = r->eol == 2 ? 3 : 1;
  } else if (c == '\n') {
    r->eol = r->eol == 1 ? 2 : (r->eol == 3 ? 4 : 0);
  } else {
    r->eol = 0;
  }
  if (r->eol == 2) {
    r->n = 0;  // a new line starts
  } else if (r->eol == 4) {
    r->state = State::kDone;
  }
}

}  // namespace

size_t feed(Reader *r, const uint8_t *data, size_t len) {
  size_t i = 0;
  for (; i < len && (r->state == State::kStatusLine || r->state == State::kHeaders); ++i) {
    const char c = static_cast<char>(data[i]);
    if (r->state == State::kStatusLine) {
      status_byte(r, c);
    } else {
      header_byte(r, c);
    }
  }
  return i;
}

}  // namespace http_head
