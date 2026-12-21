#include "nt4_handshake.h"

#include <stdio.h>
#include <string.h>

// Precomputed base64(sha1(NT4_WS_KEY + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
// per RFC 6455 4.2.2 -- see nt4_handshake.h for why this is a literal
// instead of a runtime SHA-1 computation.
static const char *const kExpectedAccept = "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=";

size_t nt4_build_upgrade_request(const char *client_name, const char *server_ip, uint16_t port,
                                 char *out, size_t out_size) {
  int written = snprintf(out, out_size,
                         "GET /nt/%s HTTP/1.1\r\n"
                         "Host: %s:%u\r\n"
                         "Upgrade: websocket\r\n"
                         "Connection: Upgrade\r\n"
                         "Sec-WebSocket-Key: %s\r\n"
                         "Sec-WebSocket-Version: 13\r\n"
                         "Sec-WebSocket-Protocol: %s\r\n"
                         "Origin: http://%s:%u\r\n"
                         "\r\n",
                         client_name, server_ip, (unsigned)port, NT4_WS_KEY, NT4_WS_PROTOCOL,
                         server_ip, (unsigned)port);
  if (written < 0 || (size_t)written >= out_size) {
    return 0;
  }
  return (size_t)written;
}

bool nt4_validate_upgrade_response(const char *response) {
  // The status line itself, not "101" somewhere in the headers or body.
  if (strncmp(response, "HTTP/1.1 101", 12) != 0 || (response[12] != ' ' && response[12] != '\r')) {
    return false;
  }

  const char *accept = strstr(response, "Sec-WebSocket-Accept:");
  if (accept == NULL) {
    return false;
  }

  accept = strchr(accept, ':');
  if (accept == NULL) {
    return false;
  }
  ++accept;
  while (*accept == ' ' || *accept == '\t') {
    ++accept;
  }

  const char *line_end = strchr(accept, '\r');
  if (line_end == NULL) {
    return false;
  }

  const size_t value_len = (size_t)(line_end - accept);
  return value_len == strlen(kExpectedAccept) && memcmp(accept, kExpectedAccept, value_len) == 0;
}
