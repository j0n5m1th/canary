#include "nt4_announce.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "debug_log.h"
#include "nt4_router.h"
#include "nt4_topics.h"

static bool skip_ws(const char **cursor, const char *end) {
  while (*cursor < end &&
         (**cursor == ' ' || **cursor == '\t' || **cursor == '\r' || **cursor == '\n')) {
    ++*cursor;
  }
  return *cursor < end;
}

// A JSON object key including its surrounding quotes, plus its length --
// built at compile time so a field lookup never has to snprintf() the
// quoted key per call (four lookups per announce object).
typedef struct {
  const char *text;
  size_t len;
} json_key_t;

#define JSON_KEY(name) {"\"" name "\"", sizeof("\"" name "\"") - 1}

static const json_key_t kKeyMethod = JSON_KEY("method");
static const json_key_t kKeyId = JSON_KEY("id");
static const json_key_t kKeyName = JSON_KEY("name");
static const json_key_t kKeyType = JSON_KEY("type");

// Finds "field": within [s, s+len), tolerating whitespace around the
// colon, and returns a cursor positioned just past it, or NULL if the key
// isn't present or isn't followed by a colon.
static const char *find_field_value(const char *s, size_t len, const json_key_t *key) {
  static const json_key_t kKeyProperties = JSON_KEY("properties");
  const char *end = s + len;
  // The value of a "properties" key is client-supplied (the publisher chose
  // it), so a "type"/"name"/"id" inside it must never be taken for the
  // announce's own, even when a server lists "properties" first. Its value
  // is skipped whole: skip_depth is the depth inside it (0 = not skipping).
  int depth = 0;
  int skip_depth = 0;
  bool props_pending = false;
  for (const char *p = s; p < end; ++p) {
    const char c = *p;
    if (c == '{' || c == '[') {
      ++depth;
      if (props_pending && skip_depth == 0) {
        skip_depth = depth;
      }
      props_pending = false;
    } else if (c == ',') {
      props_pending = false;
    } else if (c == '}' || c == ']') {
      if (depth == skip_depth) {
        skip_depth = 0;
      }
      --depth;
    } else if (c == '"') {
      const char *str_end = p + 1;
      while (str_end < end && *str_end != '"') {
        str_end += (*str_end == '\\' && str_end + 1 < end) ? 2 : 1;
      }
      if (skip_depth == 0) {
        const size_t room = (size_t)(end - p);
        if (room >= kKeyProperties.len && memcmp(p, kKeyProperties.text, kKeyProperties.len) == 0) {
          props_pending = true;
        } else if (room >= key->len && memcmp(p, key->text, key->len) == 0) {
          const char *cursor = p + key->len;
          if (skip_ws(&cursor, end) && *cursor == ':') {
            ++cursor;
            return skip_ws(&cursor, end) ? cursor : NULL;
          }
        }
      }
      p = str_end;  // the closing quote (or end)
    }
  }
  return NULL;
}

static bool bounded_field_string(const char *s, size_t len, const json_key_t *field, char *out,
                                 size_t out_size) {
  const char *end = s + len;
  const char *cursor = find_field_value(s, len, field);
  if (cursor == NULL || cursor >= end || *cursor != '"') {
    return false;
  }
  ++cursor;
  // Decodes the handful of JSON escapes an NT4 topic/type name can
  // plausibly contain, rather than storing escape sequences raw --
  // ntcore's own JSON writer escapes every forward slash (`\/`) in topic
  // names, so a raw copy would store "\/FMSInfo\/IsRedAlliance" and never
  // match a clean "/FMSInfo/IsRedAlliance" lookup.
  size_t out_len = 0;
  while (cursor < end && *cursor != '"') {
    char c = *cursor;
    if (c == '\\' && cursor + 1 < end) {
      switch (cursor[1]) {
        case '"':
          c = '"';
          break;
        case '\\':
          c = '\\';
          break;
        case '/':
          c = '/';
          break;
        case 'b':
          c = '\b';
          break;
        case 'f':
          c = '\f';
          break;
        case 'n':
          c = '\n';
          break;
        case 'r':
          c = '\r';
          break;
        case 't':
          c = '\t';
          break;
        default:
          c = cursor[1];
          break;
      }
      cursor += 2;
    } else {
      ++cursor;
    }
    if (out_len + 1 >= out_size) {
      return false;
    }
    out[out_len++] = c;
  }
  if (cursor >= end) {
    return false;
  }
  out[out_len] = '\0';
  return true;
}

static bool bounded_field_uint(const char *s, size_t len, const json_key_t *field,
                               uint32_t *value) {
  const char *end = s + len;
  const char *cursor = find_field_value(s, len, field);
  if (cursor == NULL) {
    return false;
  }
  uint64_t parsed = 0;
  bool any_digit = false;
  while (cursor < end && *cursor >= '0' && *cursor <= '9') {
    parsed = parsed * 10 + (uint64_t)(*cursor - '0');
    if (parsed > UINT32_MAX) {
      return false;  // would wrap and alias a smaller id
    }
    ++cursor;
    any_digit = true;
  }
  if (!any_digit) {
    return false;
  }
  *value = (uint32_t)parsed;
  return true;
}

static void process_announce_object(const char *obj, size_t obj_len, size_t *applied) {
  char method[16];
  if (!bounded_field_string(obj, obj_len, &kKeyMethod, method, sizeof(method))) {
    return;
  }
  uint32_t id = 0;
  char name[NT4_TOPIC_NAME_MAX];
  if (strcmp(method, "unannounce") == 0) {
    // Not counted in *applied (that counts announces). Malformed ones are
    // ignored: an unannounce we can't match is harmless.
    if (bounded_field_uint(obj, obj_len, &kKeyId, &id) &&
        bounded_field_string(obj, obj_len, &kKeyName, name, sizeof(name))) {
      const nt4_router_t *router = nt4_router_get();
      const nt4_route_t route =
          router != NULL ? router->classify(name, /*announcing=*/false) : NT4_ROUTE_TABLE;
      if (route == NT4_ROUTE_CLAIM) {
        router->unannounce(id, name);
      } else {
        (void)nt4_topics_unannounce(id, name);
      }
    }
    return;
  }
  if (strcmp(method, "announce") != 0) {
    return;
  }

  char type[NT4_TOPIC_TYPE_MAX];
  if (bounded_field_uint(obj, obj_len, &kKeyId, &id) &&
      bounded_field_string(obj, obj_len, &kKeyName, name, sizeof(name)) &&
      bounded_field_string(obj, obj_len, &kKeyType, type, sizeof(type))) {
    // A topic another module claims never takes a table slot.
    const nt4_router_t *router = nt4_router_get();
    const nt4_route_t route =
        router != NULL ? router->classify(name, /*announcing=*/true) : NT4_ROUTE_TABLE;
    if (route == NT4_ROUTE_CLAIM) {
      router->announce(id, name, type);
    } else {
      nt4_topics_announce(id, name, type);
    }
    ++*applied;
  } else {
    // Low-frequency (once per topic per connection at most) and exactly
    // the kind of failure that's silently fatal to a topic ever working
    // (see NT4_TOPIC_TYPE_MAX's comment for a real example) -- worth
    // seeing without serial access, not just DEBUG_LOG_TRACE's chatty tracing.
    // Trace channel: the primary one blocks ~8 ms per line on the UART.
    debug_log_trace_linef(
        "[DriverStation] unable to parse announce object (missing field, or name/type "
        "longer than %d/%d chars): %.*s\n",
        NT4_TOPIC_NAME_MAX - 1, NT4_TOPIC_TYPE_MAX - 1, (int)obj_len, obj);
  }
}

size_t nt4_announce_apply_text(const char *payload) {
  return nt4_announce_apply_text_len(payload, strlen(payload));
}

size_t nt4_announce_apply_text_len(const char *payload, size_t len) {
  size_t applied = 0;
  int depth = 0;
  size_t obj_start = 0;
  bool in_string = false;

  for (size_t i = 0; i < len; ++i) {
    const char c = payload[i];
    if (in_string) {
      if (c == '\\') {
        if (i + 1 < len)
          ++i;
      } else if (c == '"') {
        in_string = false;
      }
      continue;
    }

    switch (c) {
      case '"':
        in_string = true;
        break;
      case '{':
        if (depth == 1) {
          obj_start = i;
        }
        ++depth;
        break;
      case '[':
        ++depth;
        break;
      case '}':
        --depth;
        if (depth == 1) {
          process_announce_object(payload + obj_start, i - obj_start + 1, &applied);
        }
        if (depth < 0) {
          depth = 0;  // a stray close -- don't let it misalign every object after it
        }
        break;
      case ']':
        --depth;
        if (depth < 0) {
          depth = 0;
        }
        break;
      default:
        break;
    }
  }

  if (applied == 0) {
    DEBUG_LOG_TRACE("[DriverStation] no announce messages found in: %.*s\n", (int)len, payload);
  }
  return applied;
}
