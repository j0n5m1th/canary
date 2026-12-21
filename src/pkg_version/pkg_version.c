#include "pkg_version.h"

#include <stdio.h>
#include <string.h>

#include "nt4/nt4_msgpack.h"

static bool parse_number(const char **p, unsigned *out) {
  const char *s = *p;
  if (*s < '0' || *s > '9') {
    return false;
  }
  unsigned value = 0;
  while (*s >= '0' && *s <= '9') {
    if (value > 100000) {
      return false;
    }
    value = value * 10 + (unsigned)(*s - '0');
    ++s;
  }
  *out = value;
  *p = s;
  return true;
}

bool pkg_semver_parse(const char *text, pkg_semver_t *out) {
  if (text == NULL || out == NULL) {
    return false;
  }
  const char *p = text;
  if (*p == 'v') {
    ++p;
  }
  pkg_semver_t v;
  if (!parse_number(&p, &v.major) || *p++ != '.' || !parse_number(&p, &v.minor) || *p++ != '.' ||
      !parse_number(&p, &v.patch)) {
    return false;
  }
  if (*p != '\0' && *p != '-' && *p != '+') {
    return false;
  }
  *out = v;
  return true;
}

pkg_mismatch_t pkg_semver_mismatch(const pkg_semver_t *a, const pkg_semver_t *b) {
  if (a->major != b->major) {
    return PKG_MISMATCH_MAJOR;
  }
  if (a->minor != b->minor || a->patch != b->patch) {
    return PKG_MISMATCH_MINOR;
  }
  return PKG_MISMATCH_NONE;
}

pkg_response_t pkg_version_classify_body(const char *body, size_t len, char *out, size_t out_size) {
  if (body == NULL || out == NULL || out_size == 0) {
    return PKG_RESPONSE_UNKNOWN;
  }
  const char *end = body + len;
  static const char kKey[] = "\"version\"";
  for (const char *p = body; p + sizeof(kKey) - 1 <= end; ++p) {
    if (memcmp(p, kKey, sizeof(kKey) - 1) != 0) {
      continue;
    }
    p += sizeof(kKey) - 1;
    while (p < end && (*p == ' ' || *p == '\t')) {
      ++p;
    }
    if (p >= end) {
      return PKG_RESPONSE_UNKNOWN;
    }
    if (*p != ':') {
      return PKG_RESPONSE_NOT_PACKAGE;
    }
    ++p;
    while (p < end && (*p == ' ' || *p == '\t')) {
      ++p;
    }
    if (p >= end) {
      return PKG_RESPONSE_UNKNOWN;
    }
    if (*p != '"') {
      return PKG_RESPONSE_NOT_PACKAGE;  // "version" is not a string
    }
    ++p;
    size_t n = 0;
    while (p + n < end && p[n] != '"') {
      if (p[n] == '\\' || n + 1 >= out_size) {
        return PKG_RESPONSE_NOT_PACKAGE;  // an escape, or a version this board has no room for
      }
      ++n;
    }
    if (p + n >= end) {
      return PKG_RESPONSE_UNKNOWN;  // the string is cut off
    }
    if (n == 0) {
      return PKG_RESPONSE_NOT_PACKAGE;
    }
    memcpy(out, p, n);
    out[n] = '\0';
    return PKG_RESPONSE_VERSION;
  }
  // A body that is all here and has no "version": a different server answering on the port.
  return PKG_RESPONSE_NOT_PACKAGE;
}

void pkg_version_alert(const char *package, const char *firmware, pkg_alert_t *out) {
  memset(out, 0, sizeof(*out));
  pkg_semver_t pkg, fw;
  if (package == NULL || firmware == NULL || !pkg_semver_parse(package, &pkg) ||
      !pkg_semver_parse(firmware, &fw)) {
    return;
  }
  const pkg_mismatch_t mismatch = pkg_semver_mismatch(&pkg, &fw);
  if (mismatch == PKG_MISMATCH_NONE) {
    return;
  }
  out->active = true;
  out->level = mismatch == PKG_MISMATCH_MAJOR ? PKG_ALERT_LEVEL_MEDIUM : PKG_ALERT_LEVEL_LOW;
  // The versions are the numbers as given (a suffix such as -rc.1 is shown), cut to fit if need be.
  snprintf(out->text, sizeof(out->text), "Page builder package %s differs from firmware %s",
           package, firmware);
}

size_t pkg_alert_id(char *out, size_t out_size, const char *board_id) {
  const int n = (board_id != NULL && board_id[0] != '\0')
                    ? snprintf(out, out_size, PKG_ALERT_ID ".%s", board_id)
                    : snprintf(out, out_size, PKG_ALERT_ID);
  return n > 0 && (size_t)n < out_size ? (size_t)n : 0;
}

size_t pkg_alert_topic(char *out, size_t out_size, int level, const char *board_id,
                       pkg_leaf_t leaf) {
  char id[PKG_ALERT_ID_MAX];
  if (pkg_alert_id(id, sizeof(id), board_id) == 0) {
    return 0;
  }
  const int n = snprintf(out, out_size, "/Netcomm/Alerts/" PKG_ALERT_GROUP "/%d/%s/%s", level, id,
                         leaf == PKG_LEAF_ACTIVE ? "active" : "text");
  return n > 0 && (size_t)n < out_size ? (size_t)n : 0;
}

void pkg_hub_clock_pong(pkg_hub_clock_t *clock, uint64_t server_time_us, uint64_t echoed_local_us,
                        uint64_t now_local_us) {
  if (now_local_us < echoed_local_us || now_local_us - echoed_local_us > 10000000ull) {
    return;  // a pong from before this connection, or one that took far too long to be a measurement
  }
  const uint64_t rtt = now_local_us - echoed_local_us;
  clock->offset_us = (int64_t)server_time_us - (int64_t)(echoed_local_us + rtt / 2);
  clock->have = true;
}

uint64_t pkg_hub_clock_to_server(const pkg_hub_clock_t *clock, uint64_t local_us) {
  const int64_t t = (int64_t)local_us + (clock->have ? clock->offset_us : 0);
  return t > 0 ? (uint64_t)t : 1;
}

size_t pkg_wire_clock_ping(uint8_t *out, size_t out_size, uint64_t local_us) {
  if (out_size < 1 + 1 + 1 + 1 + 9) {
    return 0;
  }
  size_t pos = 0;
  out[pos++] = 0x94;
  out[pos++] = 0xFF;  // topic id -1, a negative fixint: NT4's reserved id for the time exchange
  out[pos++] = 0x00;  // timestamp 0: the server fills in its own
  out[pos++] = 0x02;  // type int
  pos += nt4_msgpack_write_uint(local_us, out + pos, out_size - pos);
  return pos;
}

bool pkg_wire_clock_pong(const uint8_t *data, size_t len, uint64_t *server_time_us,
                         uint64_t *echoed_local_us, size_t *consumed) {
  if (len < 4 || data[0] != 0x94 || data[1] != 0xFF) {
    return false;
  }
  size_t pos = 2;
  uint64_t type = 0;
  int64_t echoed =
      0;  // a server may write the echoed local time as a signed integer even when it is positive
  int64_t server = 0;
  if (!nt4_msgpack_read_int(data, len, &pos, &server) || server < 0 ||
      !nt4_msgpack_read_uint(data, len, &pos, &type) || type != 2 ||
      !nt4_msgpack_read_int(data, len, &pos, &echoed) || echoed < 0) {
    return false;
  }
  *server_time_us = (uint64_t)server;
  *echoed_local_us = (uint64_t)echoed;
  *consumed = pos;
  return true;
}

void pkg_hub_plan(const pkg_alert_t *want, const pkg_hub_state_t *state, pkg_hub_plan_t *out) {
  memset(out, 0, sizeof(*out));
  bool declared = state->declared;
  if (declared && (!want->active || state->declared_level != want->level)) {
    out->unpublish_old = true;
    out->old_level = state->declared_level;
    declared = false;
  }
  if (!want->active) {
    return;
  }
  if (!declared) {
    out->publish = true;
  } else if (strcmp(state->sent_text, want->text) != 0) {
    out->send_text = true;
  }
}

void pkg_hub_state_after(const pkg_hub_plan_t *plan, const pkg_alert_t *want,
                         pkg_hub_state_t *state) {
  if (plan->unpublish_old) {
    state->declared = false;
  }
  if (plan->publish) {
    state->declared = true;
    state->declared_level = want->level;
  }
  if (plan->publish || plan->send_text) {
    memcpy(state->sent_text, want->text, sizeof(state->sent_text));
  }
}

size_t pkg_wire_publish(char *out, size_t out_size, const char *topic, const char *type,
                        uint32_t pubuid) {
  const int n = snprintf(
      out, out_size,
      "[{\"method\":\"publish\",\"params\":{\"name\":\"%s\",\"type\":\"%s\",\"pubuid\":%u}}]",
      topic, type, (unsigned)pubuid);
  return n > 0 && (size_t)n < out_size ? (size_t)n : 0;
}

size_t pkg_wire_unpublish(char *out, size_t out_size, uint32_t pubuid) {
  const int n = snprintf(out, out_size, "[{\"method\":\"unpublish\",\"params\":{\"pubuid\":%u}}]",
                         (unsigned)pubuid);
  return n > 0 && (size_t)n < out_size ? (size_t)n : 0;
}

// The start of every value message: a 4-element array, then the publisher id, the timestamp and the type.
static size_t value_head(uint8_t *out, size_t out_size, uint32_t pubuid, uint64_t timestamp_us,
                         uint8_t type) {
  if (out_size < 1 + 9 + 9 + 1 || timestamp_us == 0) {
    return 0;
  }
  size_t pos = 0;
  out[pos++] = 0x94;
  pos += nt4_msgpack_write_uint(pubuid, out + pos, out_size - pos);
  pos += nt4_msgpack_write_uint(timestamp_us, out + pos, out_size - pos);
  out[pos++] = type;
  return pos;
}

size_t pkg_wire_int_value(uint8_t *out, size_t out_size, uint32_t pubuid, uint64_t timestamp_us,
                          uint64_t value) {
  const size_t head = value_head(out, out_size, pubuid, timestamp_us, 2);
  if (head == 0) {
    return 0;
  }
  const size_t n = nt4_msgpack_write_uint(value, out + head, out_size - head);
  return n == 0 ? 0 : head + n;
}

size_t pkg_wire_string_value(uint8_t *out, size_t out_size, uint32_t pubuid, uint64_t timestamp_us,
                             const char *value) {
  const size_t head = value_head(out, out_size, pubuid, timestamp_us, 4);
  if (head == 0) {
    return 0;
  }
  const size_t n = nt4_msgpack_write_string(value, strlen(value), out + head, out_size - head);
  return n == 0 ? 0 : head + n;
}
