#pragma once

// Pure, host-testable validation of a camera stream URL. The URL comes from
// NT4 (a publisher we don't trust) and is written straight into an HTTP
// request line and used as a TCP destination, so it is checked twice: when
// discovery picks it (camera_discovery_parser.c) and again right before
// connecting (camera_stream.cpp parse_url()).
//
// Accepts only "http://a.b.c.d[:port][/path...]" where
//   - no byte anywhere is a control character, a space or DEL (< 0x21, 0x7f):
//     CR/LF/space would inject header lines or requests into the GET line;
//   - the host is a plain dotted-decimal IPv4 literal in 10/8, 172.16/12,
//     192.168/16, 169.254/16 or 127/8. A robot network never has a camera
//     elsewhere, and a public address would let a publisher aim the board at
//     arbitrary hosts. Hostnames are not supported (the stream code resolves
//     with ip4addr_aton() only), so none are accepted here either.

#include <stdbool.h>
#include <stddef.h>

static inline bool camera_url_is_allowed(const char *url) {
  static const char kScheme[] = "http://";
  if (url == NULL) {
    return false;
  }
  for (const char *c = url; *c != '\0'; ++c) {
    const unsigned char b = (unsigned char)*c;
    if (b < 0x21 || b == 0x7f) {
      return false;
    }
  }
  for (size_t i = 0; i < sizeof(kScheme) - 1; ++i) {
    if (url[i] != kScheme[i]) {
      return false;
    }
  }
  const char *p = url + sizeof(kScheme) - 1;
  unsigned octet[4];
  for (int part = 0; part < 4; ++part) {
    unsigned value = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
      value = value * 10 + (unsigned)(*p - '0');
      ++p;
      if (++digits > 3) {
        return false;
      }
    }
    if (digits == 0 || value > 255) {
      return false;
    }
    octet[part] = value;
    if (part < 3) {
      if (*p != '.') {
        return false;
      }
      ++p;
    }
  }
  if (*p != '\0' && *p != ':' && *p != '/') {
    return false;
  }
  return octet[0] == 10 || octet[0] == 127 || (octet[0] == 172 && (octet[1] & 0xf0) == 16) ||
         (octet[0] == 192 && octet[1] == 168) || (octet[0] == 169 && octet[1] == 254);
}
