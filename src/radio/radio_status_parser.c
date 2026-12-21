#include "radio_status_parser.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// A tiny hand-rolled JSON reader, deliberately minimal: it understands
// just enough of the grammar to walk the radio's status object and pull
// the handful of scalar members the page uses, skipping everything else
// (including nested objects/arrays it doesn't recognize) without
// interpreting it. No allocation, no recursion beyond the fixed object/
// array nesting a status body actually has. Returns distinguish "ran out
// of bytes" (feed more and retry) from "malformed" (give up), the same
// split mjpeg_stream.c draws for its HTTP parse.

#define J_OK 1
#define J_INCOMPLETE 0
#define J_ERROR (-1)

typedef struct {
  const char *p;
  const char *end;
  int depth;  // open arrays/objects; bounded so hostile nesting can't blow the stack
} cur_t;

// The real status body nests two deep (top object -> band object); allow some
// slack for unknown members. The body is untrusted and the stack is 4 KB.
#define JSON_MAX_DEPTH 8

static void skip_ws(cur_t *c) {
  while (c->p < c->end) {
    const char ch = *c->p;
    if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
      break;
    }
    ++c->p;
  }
}

// Parses a string token (cursor on the opening quote). out==NULL discards
// the contents (skip mode); otherwise writes at most cap-1 bytes and a
// NUL, truncating silently rather than failing -- a truncated SSID is
// still worth showing. Advances past the closing quote.
static int json_string(cur_t *c, char *out, size_t cap) {
  if (c->p >= c->end) {
    return J_INCOMPLETE;
  }
  if (*c->p != '"') {
    return J_ERROR;
  }
  ++c->p;
  size_t i = 0;
  for (;;) {
    if (c->p >= c->end) {
      return J_INCOMPLETE;
    }
    char ch = *c->p++;
    if (ch == '"') {
      if (out != NULL && cap > 0) {
        out[i] = '\0';
      }
      return J_OK;
    }
    if (ch == '\\') {
      if (c->p >= c->end) {
        return J_INCOMPLETE;
      }
      const char e = *c->p++;
      switch (e) {
        case '"':
          ch = '"';
          break;
        case '\\':
          ch = '\\';
          break;
        case '/':
          ch = '/';
          break;
        case 'b':
          ch = '\b';
          break;
        case 'f':
          ch = '\f';
          break;
        case 'n':
          ch = '\n';
          break;
        case 'r':
          ch = '\r';
          break;
        case 't':
          ch = '\t';
          break;
        case 'u':
          // The radio only puts ASCII in the fields we read; a \uXXXX is
          // consumed (4 hex digits) and replaced with a placeholder so the
          // scan stays in sync without a full UTF-8 encoder.
          for (int k = 0; k < 4; ++k) {
            if (c->p >= c->end) {
              return J_INCOMPLETE;
            }
            ++c->p;
          }
          ch = '?';
          break;
        default:
          return J_ERROR;
      }
    }
    if (out != NULL && i + 1 < cap) {
      out[i++] = ch;
    }
  }
}

static int json_number(cur_t *c, double *out) {
  const char *start = c->p;
  while (c->p < c->end) {
    const char ch = *c->p;
    const bool is_num =
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == '.' || ch == 'e' || ch == 'E';
    if (!is_num) {
      break;
    }
    ++c->p;
  }
  if (c->p == start) {
    return J_ERROR;  // no digits where a number was expected
  }
  // strtod wants a NUL-terminated buffer; the token is short (a rate or a
  // byte count), so a fixed scratch buffer is plenty.
  char buf[48];
  size_t n = (size_t)(c->p - start);
  if (n >= sizeof(buf)) {
    n = sizeof(buf) - 1;
  }
  memcpy(buf, start, n);
  buf[n] = '\0';
  if (out != NULL) {
    *out = strtod(buf, NULL);
  }
  return J_OK;
}

static int json_bool(cur_t *c, bool *out) {
  if ((size_t)(c->end - c->p) < 4) {
    // Could still be "true"/"false" if the buffer just ends -- check the
    // prefix we do have, and only call it incomplete if it's consistent.
    const size_t left = (size_t)(c->end - c->p);
    if (strncmp(c->p, "true", left) == 0 || strncmp(c->p, "false", left) == 0) {
      return J_INCOMPLETE;
    }
    return J_ERROR;
  }
  if (strncmp(c->p, "true", 4) == 0) {
    c->p += 4;
    if (out != NULL) {
      *out = true;
    }
    return J_OK;
  }
  if (strncmp(c->p, "false", 5) == 0) {
    c->p += 5;
    if (out != NULL) {
      *out = false;
    }
    return J_OK;
  }
  return J_ERROR;
}

static int json_null(cur_t *c) {
  const size_t left = (size_t)(c->end - c->p);
  if (left < 4) {
    return strncmp(c->p, "null", left) == 0 ? J_INCOMPLETE : J_ERROR;
  }
  if (strncmp(c->p, "null", 4) != 0) {
    return J_ERROR;
  }
  c->p += 4;
  return J_OK;
}

// Forward declaration: skip_value and json_foreach_member recurse.
static int json_value(cur_t *c, char *out, size_t cap, bool capture_string);
static int json_array(cur_t *c);
static int json_foreach_member_body(cur_t *c, void *user, int (*cb)(void *, const char *, cur_t *));
static int json_foreach_member(cur_t *c, void *user, int (*cb)(void *, const char *, cur_t *));

// Consumes the elements of an array whose '[' has already been consumed.
static int json_array(cur_t *c) {
  skip_ws(c);
  if (c->p >= c->end) {
    return J_INCOMPLETE;
  }
  if (*c->p == ']') {
    ++c->p;
    return J_OK;
  }
  for (;;) {
    const int r = json_value(c, NULL, 0, false);
    if (r != J_OK) {
      return r;
    }
    skip_ws(c);
    if (c->p >= c->end) {
      return J_INCOMPLETE;
    }
    if (*c->p == ',') {
      ++c->p;
      continue;
    }
    if (*c->p == ']') {
      ++c->p;
      return J_OK;
    }
    return J_ERROR;
  }
}

// Consumes one value of any type. When capture_string is true and the
// value is a string, its contents go into out/cap; otherwise the value is
// parsed only to advance the cursor (numbers/bools are validated but
// discarded here -- callers that want them call json_number/json_bool
// directly instead).
static int json_value(cur_t *c, char *out, size_t cap, bool capture_string) {
  skip_ws(c);
  if (c->p >= c->end) {
    return J_INCOMPLETE;
  }
  const char ch = *c->p;
  if (ch == '{') {
    ++c->p;
    return json_foreach_member(c, NULL, NULL);
  }
  if (ch == '[') {
    ++c->p;
    if (++c->depth > JSON_MAX_DEPTH) {
      return J_ERROR;
    }
    const int r = json_array(c);
    --c->depth;
    return r;
  }
  if (ch == '"') {
    return json_string(c, capture_string ? out : NULL, cap);
  }
  if (ch == 't' || ch == 'f') {
    return json_bool(c, NULL);
  }
  if (ch == 'n') {
    return json_null(c);
  }
  if ((ch >= '0' && ch <= '9') || ch == '-') {
    return json_number(c, NULL);
  }
  return J_ERROR;
}

// Iterates the members of an object whose '{' has already been consumed.
// For each member, parses the key into a short buffer, consumes the ':',
// then calls cb(user, key, cursor_at_value). The callback MUST consume
// exactly one value. cb==NULL (used by the skip path) discards each value
// instead. Returns J_OK once the matching '}' is consumed.
static int json_foreach_member_body(cur_t *c, void *user,
                                    int (*cb)(void *, const char *, cur_t *)) {
  skip_ws(c);
  if (c->p >= c->end) {
    return J_INCOMPLETE;
  }
  if (*c->p == '}') {
    ++c->p;
    return J_OK;
  }
  for (;;) {
    skip_ws(c);
    char key[32];
    const int kr = json_string(c, key, sizeof(key));
    if (kr == J_INCOMPLETE) {
      return J_INCOMPLETE;  // the body ended mid-key: feed more and retry
    }
    if (kr != J_OK) {
      return J_ERROR;  // a member key must be a string
    }
    skip_ws(c);
    if (c->p >= c->end) {
      return J_INCOMPLETE;
    }
    if (*c->p != ':') {
      return J_ERROR;
    }
    ++c->p;
    int r;
    if (cb != NULL) {
      r = cb(user, key, c);
    } else {
      r = json_value(c, NULL, 0, false);
    }
    if (r != J_OK) {
      return r;
    }
    skip_ws(c);
    if (c->p >= c->end) {
      return J_INCOMPLETE;
    }
    if (*c->p == ',') {
      ++c->p;
      continue;
    }
    if (*c->p == '}') {
      ++c->p;
      return J_OK;
    }
    return J_ERROR;
  }
}

static int json_foreach_member(cur_t *c, void *user, int (*cb)(void *, const char *, cur_t *)) {
  if (++c->depth > JSON_MAX_DEPTH) {
    return J_ERROR;
  }
  const int r = json_foreach_member_body(c, user, cb);
  --c->depth;
  return r;
}

// --- field extraction -------------------------------------------------------

// Each of the capture helpers below MUST leave the cursor exactly one
// value past where it started, whatever the value turns out to be -- a
// member whose type isn't what this firmware expects (a renamed field,
// a future firmware that sends a rate as a string) has to be skipped
// cleanly rather than left half-consumed, or every later member of the
// object is read against the wrong key.

// Consumes one value, capturing it as a number. Sets *have only when the
// value really was a number.
static void capture_number(cur_t *c, bool *have, double *dst) {
  skip_ws(c);
  if (c->p < c->end && (*c->p == '-' || (*c->p >= '0' && *c->p <= '9'))) {
    double d;
    if (json_number(c, &d) == J_OK) {
      *dst = d;
      *have = true;
      return;
    }
  }
  (void)json_value(c, NULL, 0, false);  // not a number: skip it whole
}

static void capture_int(cur_t *c, bool *have, int32_t *dst) {
  double d = 0.0;
  bool got = false;
  capture_number(c, &got, &d);
  if (got) {
    // A number from the network can be anything a JSON number can say (1.7e20): converting one that does not fit
    // is undefined, so saturate.
    if (d >= 2147483647.0) {
      *dst = INT32_MAX;
    } else if (d <= -2147483648.0) {
      *dst = INT32_MIN;
    } else {
      *dst = (int32_t)d;
    }
    *have = true;
  }
}

static void capture_bool(cur_t *c, bool *have, bool *dst) {
  skip_ws(c);
  if (c->p < c->end && (*c->p == 't' || *c->p == 'f')) {
    bool b = false;
    if (json_bool(c, &b) == J_OK) {
      *dst = b;
      *have = true;
      return;
    }
  }
  (void)json_value(c, NULL, 0, false);
}

// Consumes one value, capturing it as a string. Returns the json_* status
// so an incomplete read still propagates (a truncated body must be
// retried, not silently treated as "field absent").
static int capture_string(cur_t *c, bool *have, char *dst, size_t cap) {
  skip_ws(c);
  if (c->p < c->end && *c->p == '"') {
    const int r = json_string(c, dst, cap);
    if (r == J_OK) {
      *have = true;
    }
    return r;
  }
  return json_value(c, NULL, 0, false);
}

static int band_member(void *user, const char *key, cur_t *c) {
  radio_band_t *band = (radio_band_t *)user;
  if (strcmp(key, "ssid") == 0) {
    return capture_string(c, &band->have_ssid, band->ssid, sizeof(band->ssid));
  }
  if (strcmp(key, "isLinked") == 0) {
    capture_bool(c, &band->have_is_linked, &band->is_linked);
    return J_OK;
  }
  if (strcmp(key, "signalDbm") == 0) {
    capture_int(c, &band->have_signal_dbm, &band->signal_dbm);
    return J_OK;
  }
  if (strcmp(key, "noiseDbm") == 0) {
    capture_int(c, &band->have_noise_dbm, &band->noise_dbm);
    return J_OK;
  }
  if (strcmp(key, "signalNoiseRatio") == 0) {
    capture_int(c, &band->have_snr, &band->signal_noise_ratio);
    return J_OK;
  }
  if (strcmp(key, "rxRateMbps") == 0) {
    capture_number(c, &band->have_rx_rate, &band->rx_rate_mbps);
    return J_OK;
  }
  if (strcmp(key, "txRateMbps") == 0) {
    capture_number(c, &band->have_tx_rate, &band->tx_rate_mbps);
    return J_OK;
  }
  if (strcmp(key, "bandwidthUsedMbps") == 0) {
    capture_number(c, &band->have_bandwidth, &band->bandwidth_used_mbps);
    return J_OK;
  }
  if (strcmp(key, "dataAgeMs") == 0) {
    capture_int(c, &band->have_data_age, &band->data_age_ms);
    return J_OK;
  }
  // Any other member (isEnabled, hashedWpaKey, wpaKeySalt, macAddress,
  // connectionQuality, ...): consume and ignore.
  return json_value(c, NULL, 0, false);
}

static int parse_band(cur_t *c, radio_band_t *band) {
  skip_ws(c);
  if (c->p >= c->end) {
    return J_INCOMPLETE;
  }
  if (*c->p != '{') {
    return json_value(c, NULL, 0, false);  // not an object (e.g. null): skip
  }
  ++c->p;
  const int r = json_foreach_member(c, band, band_member);
  if (r == J_OK) {
    band->present = true;
  }
  return r;
}

static int top_member(void *user, const char *key, cur_t *c) {
  radio_status_t *st = (radio_status_t *)user;
  if (strcmp(key, "status") == 0) {
    return capture_string(c, &st->have_status, st->status, sizeof(st->status));
  }
  if (strcmp(key, "version") == 0) {
    return capture_string(c, &st->have_version, st->version, sizeof(st->version));
  }
  if (strcmp(key, "teamNumber") == 0) {
    capture_int(c, &st->have_team_number, &st->team_number);
    return J_OK;
  }
  if (strcmp(key, "networkStatus24") == 0) {
    const int r = parse_band(c, &st->band24);
    if (r == J_OK) {
      st->have_band24 = true;
    }
    return r;
  }
  if (strcmp(key, "networkStatus6") == 0) {
    const int r = parse_band(c, &st->band6);
    if (r == J_OK) {
      st->have_band6 = true;
    }
    return r;
  }
  // mode, channel, ssidSuffix, sixGhzBypassed, qosEnabled,
  // systemcoreEnabled, ...: consume and ignore.
  return json_value(c, NULL, 0, false);
}

void radio_status_parse_reset(radio_status_t *out) {
  if (out != NULL) {
    memset(out, 0, sizeof(*out));
  }
}

radio_status_parse_result_t radio_status_parse(const char *json, size_t len, radio_status_t *out) {
  if (out == NULL) {
    return RADIO_STATUS_PARSE_ERROR;
  }
  radio_status_parse_reset(out);
  cur_t c = {json, json + len, 0};
  skip_ws(&c);
  if (c.p >= c.end) {
    return RADIO_STATUS_PARSE_INCOMPLETE;
  }
  if (*c.p != '{') {
    return RADIO_STATUS_PARSE_ERROR;
  }
  ++c.p;
  const int r = json_foreach_member(&c, out, top_member);
  if (r == J_OK) {
    return RADIO_STATUS_PARSE_OK;
  }
  return r == J_INCOMPLETE ? RADIO_STATUS_PARSE_INCOMPLETE : RADIO_STATUS_PARSE_ERROR;
}

bool radio_status_usable_when_truncated(const radio_status_t *st) {
  return st != NULL && st->have_status;
}

bool radio_derive_ip_from_eth0(const char *eth0_ip, char *out, size_t out_size) {
  if (eth0_ip == NULL || out == NULL || out_size == 0) {
    return false;
  }
  unsigned a = 0, b = 0, cc = 0, d = 0;
  char tail = 0;
  // Exactly four dot-separated octets and nothing after them.
  if (sscanf(eth0_ip, "%3u.%3u.%3u.%3u%c", &a, &b, &cc, &d, &tail) != 4) {
    return false;
  }
  if (a > 255 || b > 255 || cc > 255 || d > 255) {
    return false;
  }
  if (a != 10) {
    return false;  // not an FRC 10.x.x.x segment
  }
  if (snprintf(out, out_size, "10.%u.%u.1", b, cc) >= (int)out_size) {
    return false;
  }
  return true;
}

const radio_band_t *radio_status_active_band(const radio_status_t *st) {
  if (st == NULL) {
    return NULL;
  }
  if (st->have_band24 && st->band24.have_is_linked && st->band24.is_linked) {
    return &st->band24;
  }
  if (st->have_band6 && st->band6.have_is_linked && st->band6.is_linked) {
    return &st->band6;
  }
  return st->have_band24 ? &st->band24 : (st->have_band6 ? &st->band6 : NULL);
}

const char *radio_status_active_band_label(const radio_status_t *st) {
  if (st != NULL && st->have_band24 && st->band24.have_is_linked && st->band24.is_linked) {
    return "2.4GHz";
  }
  if (st != NULL && st->have_band6 && st->band6.have_is_linked && st->band6.is_linked) {
    return "6GHz";
  }
  return "none";
}
