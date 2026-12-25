// The publishing half of the NT4 client: the board's own publishers (the debug log, a lone board's plain topics and the
// NT4_STATUS_* topics), the pool behind nt4_publish_*_start(), and everything that decides when a declaration or a
// value may go out (the connection is open, the clock is synced, the send queue has room; the Robot-contact lock
// does not hold values back: it drops touch input instead, ADR 0007). It runs once per page change
// or user write, not per received message, so it lives apart from the
// SRAM-resident transport (networktables_ws.c), which it reaches only through the nt4_transport_*() functions in
// nt4_publishers.h.
#include "nt4/nt4_publishers.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "canary_nt4/nt4_status_topics.h"
#include "canary_nt4/nt4_topic_names.h"
#include "pico/stdlib.h"

#include "lwip/err.h"

#include "compiler_attrs.h"
#include "debug_log.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_msgpack.h"
#include "nt4/nt4_publish.h"
#include "nt4/nt4_publisher_declare.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
#include "ws_session/ws_frame.h"
#include "ws_session/ws_session.h"

// Everything the board publishes on its own account is under its own /Canary/Devices/<id>/
// (identity/device_identity.h), so several boards on one robot never write the same topic. A lone
// board (canary_nt4/nt4_solo.h) also serves the plain names a one-board robot program uses:
// /Canary/Status/* and /Canary/ActivePage.
// The debug log is published so debug_log_line() messages are visible from any NT4 client without
// serial access. The server keeps only the latest value; watch it live.
// Arbitrary but distinct and < 128: a pubuid is written as a raw positive-fixint byte.
#define NT4_DEBUG_LOG_PUBUID 100
// The NT4_STATUS_* topics, in nt4_status_topic_t order: 101..104.
#define NT4_STATUS_PUBUID_BASE 101
// The plain topics, in plain_topic() order: the debug log, the status topics, the active page.
#define NT4_PLAIN_PUBUID_BASE 105
#define NT4_PLAIN_COUNT (2 + NT4_STATUS_TOPIC_COUNT)
#define NT4_PLAIN_ACTIVE_PAGE (1 + NT4_STATUS_TOPIC_COUNT)  // its index among them
// Runtime publishers (nt4_publish_*_start()) take pubuids from this range, sized by
// NT4_DYNAMIC_PUBLISHER_MAX; still < 128 for the positive-fixint encoding.
#define NT4_DYNAMIC_PUBLISHER_PUBUID_BASE (NT4_PLAIN_PUBUID_BASE + NT4_PLAIN_COUNT)

// The NT4_STATUS_* topics (canary_nt4/nt4_status_topics.h), in nt4_status_topic_t order.
static const device_topic_t kStatusTopics[NT4_STATUS_TOPIC_COUNT] = {
    DEVICE_TOPIC_STATUS_INFO, DEVICE_TOPIC_STATUS_CURRENT_PAGE, DEVICE_TOPIC_STATUS_PAGE_KEYS,
    DEVICE_TOPIC_STATUS_PAGES};
static const char *const kStatusTopicTypes[NT4_STATUS_TOPIC_COUNT] = {"json", "string", "string[]",
                                                                      "json"};
// Bit (1 << topic): publish its current value on the next chance.
static uint8_t s_status_dirty;

// Whether the plain topics are wanted (nt4_set_plain_topics()), and which are declared on this
// connection, one bit per plain topic.
static bool s_plain_wanted;
static uint32_t s_plain_declared;
// A lone board's ActivePage gets a value once, as it is declared, if nothing has given it one.
static bool s_plain_page_pending;

// Pool behind nt4_publish_bool/string/double_start(), indexed by pubuid minus
// NT4_DYNAMIC_PUBLISHER_PUBUID_BASE. `type` says how a slot is declared (send_publish_dynamic_topic())
// and is one of NT4_VALUE_BOOLEAN / _STRING / _DOUBLE (nt4/nt4_topics.h): the enum whose values
// ARE the NT4 wire type tags, so the declaration name, the retained property and the set-value
// frame all derive from it -- one numbering, no parallel table (nt4/nt4_publish.h's three kinds).
// Every in_use slot is re-declared on each fresh connection (ws_on_open()); a reconnect
// leaves the topic itself untouched.
typedef struct {
  bool in_use;
  bool declared;  // its "publish" is on the wire on THIS connection
  // The owner let go but the "unpublish" is still to be sent (TX backpressure), and the
  // slot is not free until it has been (its pubuid must not name another topic meanwhile).
  bool unpublish_pending;
  nt4_value_type_t type;
  char topic[NT4_TOPIC_NAME_MAX];
} dynamic_bool_publisher_t;
static dynamic_bool_publisher_t s_dynamic_bool_publishers[NT4_DYNAMIC_PUBLISHER_MAX];

// The fixed publishers: bit 0 the debug log, then the status topics. A bit is set once that
// declaration went out (or can never go out); a release image has no debug log.
#define NT4_FIXED_PUBLISHERS (1 + NT4_STATUS_TOPIC_COUNT)
static uint32_t s_fixed_done;
static absolute_time_t s_publisher_retry_at;
#define FIXED_DECLARED() nt4_pub_complete(s_fixed_done, NT4_FIXED_PUBLISHERS)
_Static_assert(NT4_STATUS_PUBUID_BASE == NT4_DEBUG_LOG_PUBUID + 1 &&
                   NT4_PLAIN_PUBUID_BASE == NT4_DEBUG_LOG_PUBUID + NT4_FIXED_PUBLISHERS,
               "send_fixed_publisher() derives the pubuid from the bit");
// The send paths write pubuids as msgpack positive fixints -- a raw (uint8_t)
// cast with no room check (send_publish_typed_topic(), send_publish_dynamic_
// topic()). The '< 128 by construction' prose above means these must hold.
_Static_assert(NT4_DEBUG_LOG_PUBUID + NT4_FIXED_PUBLISHERS <= 128,
               "fixed pubuids must stay positive fixints");
_Static_assert(NT4_DYNAMIC_PUBLISHER_PUBUID_BASE + NT4_DYNAMIC_PUBLISHER_MAX <= 128,
               "dynamic pubuids must stay positive fixints");
// declare_publishers() has something to do (a fresh connection, a new or released publisher).
static bool s_publisher_work;

// True while any of the owed-work state above is set, so nt4_poll() (every main-loop pass) calls
// nt4_publishers_poll() only when it has something to do, not once per pass for nothing. Set wherever work
// becomes owed; recomputed at the end of every nt4_publishers_poll().
bool g_nt4_publishers_busy;
#define PUBLISHERS_IDLE() (!s_publisher_work && !s_plain_page_pending && s_status_dirty == 0)

static void owe_work(void) {
  s_publisher_work = true;
  g_nt4_publishers_busy = true;
}

// How one declaration's send ended, for nt4_pub_declare(): ERR_MEM is worth another try, anything
// else is final and logged (the topic is then not published on this connection, which carries on).
static nt4_pub_result_t publish_outcome(err_t err, const char *what) {
  if (err == ERR_OK) {
    return NT4_PUB_SENT;
  }
  if (err == ERR_MEM) {
    return NT4_PUB_RETRY;
  }
  debug_log_uart_printf("[NT4] %s send failed (continuing without it)\n", what);
  return NT4_PUB_FAILED;
}

// Declares topic as ours to publish (string-typed), under pubuid, once
// per fresh connection -- a publisher declaration doesn't survive a
// reconnect any more than a subscription does. Callers don't wait for
// the server to acknowledge it before sending values via
// send_string_value(): simple servers accept a publisher's binary value
// frames immediately.
static nt4_pub_result_t send_publish_typed_topic(const char *topic, uint32_t pubuid,
                                                 const char *type) {
  char payload[192];
  const int written =
      snprintf(payload, sizeof(payload),
               "[{\"method\":\"publish\",\"params\":{\"name\":\"%s\",\"pubuid\":%lu,"
               "\"type\":\"%s\"}}]",
               topic, (unsigned long)pubuid, type);
  const bool fits = written > 0 && (size_t)written < sizeof(payload);
  return publish_outcome(fits ? nt4_transport_send_ws_text(payload) : ERR_VAL, topic);
}

// Writes one value, msgpack-encoded, into out[0, cap) and its NT4 type code into
// *nt4_type; returns its length, or 0 for nothing to send (absent, or too long).
typedef size_t (*value_writer_t)(uint8_t *out, size_t cap, const void *ctx, uint8_t *nt4_type);

typedef enum { RECORD_SENT, RECORD_NOTHING, RECORD_FAILED } record_result_t;

// Sends [pubuid, now, type, value] as an NT4 binary value-update record for a
// publisher declared earlier, the value written by write_value. One buffer: the
// record is written after room for the WebSocket header, which
// ws_finish_binary_frame_in_place() then fills in front of it (masking in
// place), instead of a second copy of the whole value.
static record_result_t send_record(uint32_t pubuid, value_writer_t write_value, const void *ctx) {
  // Only the fixed publishers send through here (the dynamic ones use send_scalar_value()).
  if (!nt4_transport_open() || !FIXED_DECLARED()) {
    return RECORD_FAILED;
  }
  uint8_t frame[WS_CLIENT_FRAME_OVERHEAD_MAX + 16 + NT4_PUBLISH_VALUE_MAX];
  uint8_t *record = frame + WS_CLIENT_FRAME_OVERHEAD_MAX;
  const size_t capacity = sizeof(frame) - WS_CLIENT_FRAME_OVERHEAD_MAX;
  size_t pos = 0;

  // [pubuid, timestamp, type, value] as a msgpack fixarray of 4. pubuid
  // is < 128 by construction (see NT4_DEBUG_LOG_PUBUID/
  // NT4_PLAIN_PUBUID_BASE/NT4_DYNAMIC_PUBLISHER_PUBUID_BASE), written
  // directly as a positive fixint (a fixint IS just the literal byte); the
  // type codes used here are fixints too. timestamp must NOT be the literal
  // fixint 0 -- see nt4_transport_timestamp_us()'s own comment for why.
  record[pos++] = 0x94;
  record[pos++] = (uint8_t)pubuid;
  pos += nt4_msgpack_write_uint(nt4_transport_timestamp_us(), record + pos, capacity - pos);
  const size_t type_at = pos++;
  uint8_t nt4_type = 0;
  const size_t value_len = write_value(record + pos, capacity - pos, ctx, &nt4_type);
  if (value_len == 0) {
    return RECORD_NOTHING;
  }
  record[type_at] = nt4_type;
  pos += value_len;

  size_t frame_offset = 0;
  const size_t frame_len = ws_finish_binary_frame_in_place(frame, pos, &frame_offset);
  if (frame_len == 0) {
    return RECORD_NOTHING;
  }
  return nt4_transport_send_bytes(frame + frame_offset, frame_len) == ERR_OK ? RECORD_SENT
                                                                             : RECORD_FAILED;
}

static size_t write_string(uint8_t *out, size_t cap, const void *ctx, uint8_t *nt4_type) {
  const char *value = (const char *)ctx;
  const size_t len = strlen(value);
  if (len > NT4_STRING_PUBLISH_MAX) {
    return 0;
  }
  *nt4_type = NT4_VALUE_STRING;
  return nt4_msgpack_write_string(value, len, out, cap);
}

// Sends a string value for a string-typed publisher declared via
// send_publish_typed_topic(). False while not connected, or for a value
// longer than NT4_STRING_PUBLISH_MAX.
static bool send_string_value(uint32_t pubuid, const char *value) {
  return value != NULL && send_record(pubuid, write_string, value) == RECORD_SENT;
}

// --- the NT4_STATUS_* topics (see networktables_ws.h) ---

void nt4_status_topic_changed(nt4_status_topic_t topic) {
  s_status_dirty = (uint8_t)(s_status_dirty | (1u << topic));
  g_nt4_publishers_busy = true;
}

static size_t write_status_topic(uint8_t *out, size_t cap, const void *ctx, uint8_t *nt4_type) {
  return nt4_status_topic_value((nt4_status_topic_t)(uintptr_t)ctx, out, cap, nt4_type);
}

// Publishes every dirty status topic, once the clock is synced (a value must win
// "largest timestamp" -- see nt4_transport_timestamp_us()). A send that fails for TX
// backpressure stays dirty and is retried next poll.
static void publish_status_topics(void) {
  if (s_status_dirty == 0 || !nt4_clock_sync_has_offset()) {
    return;
  }
  for (unsigned t = 0; t < NT4_STATUS_TOPIC_COUNT; ++t) {
    const void *which = (const void *)(uintptr_t)t;
    if ((s_status_dirty & (1u << t)) != 0 &&
        send_record(NT4_STATUS_PUBUID_BASE + t, write_status_topic, which) != RECORD_FAILED &&
        ((s_plain_declared & (1u << (1 + t))) == 0 ||
         send_record(NT4_PLAIN_PUBUID_BASE + 1 + t, write_status_topic, which) != RECORD_FAILED)) {
      s_status_dirty = (uint8_t)(s_status_dirty & ~(1u << t));
    }
  }
}

// The JSON type name a dynamic publisher is declared as -- the pool's three kinds
// (nt4/nt4_publish.h). NULL is any other nt4_value_type_t: never stored in a slot, and it
// refuses the declaration rather than print a garbage name.
static const char *dynamic_publisher_type_name(nt4_value_type_t type) {
  switch (type) {
    case NT4_VALUE_BOOLEAN:
      return "boolean";
    case NT4_VALUE_DOUBLE:
      return "double";
    case NT4_VALUE_STRING:
      return "string";
    default:
      return NULL;
  }
}

// Same declare-as-ours-to-publish step as send_publish_typed_topic(), for the
// runtime-determined publishers: boolean-typed (nt4_publish_bool_start()), double-typed
// (nt4_publish_double_start()), or a string with the property {"retained":true}
// (nt4_publish_string_start(): what Elastic and Glass declare for a Selectable's
// "selected/tune", so the choice survives the server's own restarts). One function for
// all keeps this SRAM-resident file small.
static nt4_pub_result_t send_publish_dynamic_topic(const char *topic, uint32_t pubuid,
                                                   nt4_value_type_t type) {
  const char *type_name = dynamic_publisher_type_name(type);
  char payload[224];
  const int written =
      type_name == NULL
          ? 0
          : snprintf(payload, sizeof(payload),
                     "[{\"method\":\"publish\",\"params\":{\"name\":\"%s\","
                     "\"pubuid\":%lu,\"type\":\"%s\"%s}}]",
                     topic, (unsigned long)pubuid, type_name,
                     type == NT4_VALUE_STRING ? ",\"properties\":{\"retained\":true}" : "");
  const bool fits = written > 0 && (size_t)written < sizeof(payload);
  return publish_outcome(fits ? nt4_transport_send_ws_text(payload) : ERR_VAL, topic);
}

// Sends [pubuid, now, nt_type, value] for a scalar publisher; `raw` is the value already
// msgpack-encoded (bool: 0xc3/0xc2; double: 0xcb + 8 big-endian bytes). nt_type is the value's
// nt4_value_type_t, whose numbers ARE the wire tags, so it goes out cast straight (bool: 0;
// double: 1). One builder for both keeps this SRAM-resident file small; the timestamp is never
// 0 (nt4_transport_timestamp_us()).
static bool send_scalar_value(uint32_t pubuid, nt4_value_type_t nt_type, const uint8_t *raw,
                              size_t raw_len) {
  if (!nt4_transport_open()) {
    return false;
  }
  const uint32_t slot = pubuid - NT4_DYNAMIC_PUBLISHER_PUBUID_BASE;
  if (slot >= NT4_DYNAMIC_PUBLISHER_MAX || !s_dynamic_bool_publishers[slot].declared) {
    return false;  // its declaration has not gone out
  }

  uint8_t msgpack_value[32];
  size_t pos = 0;
  msgpack_value[pos++] = 0x94;
  msgpack_value[pos++] = (uint8_t)pubuid;
  pos += nt4_msgpack_write_uint(nt4_transport_timestamp_us(), msgpack_value + pos,
                                sizeof(msgpack_value) - pos);
  msgpack_value[pos++] = (uint8_t)nt_type;
  memcpy(msgpack_value + pos, raw, raw_len);  // at most 9 bytes after a timestamp of at most 9
  pos += raw_len;

  uint8_t frame[sizeof(msgpack_value) + 16];
  const size_t frame_len = ws_build_binary_frame(msgpack_value, pos, frame, sizeof(frame));
  if (frame_len == 0) {
    return false;
  }
  return nt4_transport_send_bytes(frame, frame_len) == ERR_OK;
}

// Tells the server this client is done publishing pubuid -- the
// counterpart to send_publish_bool_topic()/send_publish_typed_topic(),
// needed before a dynamic publisher's pool slot (see
// s_dynamic_bool_publishers) can be safely reassigned to a different
// topic; the fixed publishers above never unpublish since they live for
// the process's whole lifetime.
static nt4_pub_result_t send_unpublish(uint32_t pubuid) {
  char payload[64];
  const int written =
      snprintf(payload, sizeof(payload), "[{\"method\":\"unpublish\",\"params\":{\"pubuid\":%lu}}]",
               (unsigned long)pubuid);
  const bool fits = written > 0 && (size_t)written < sizeof(payload);
  return publish_outcome(fits ? nt4_transport_send_ws_text(payload) : ERR_VAL, "unpublish");
}

// One fixed publisher's declaration (see s_fixed_done for the bit order).
static nt4_pub_result_t send_fixed_publisher(unsigned bit) {
  const char *topic =
      device_topic(bit == 0 ? DEVICE_TOPIC_STATUS_DEBUG_LOG : kStatusTopics[bit - 1]);
  const char *type = bit == 0 ? "string" : kStatusTopicTypes[bit - 1];
  return send_publish_typed_topic(topic, NT4_DEBUG_LOG_PUBUID + bit, type);
}

static const char *plain_topic(unsigned i) {
  static const char *const kStatus[NT4_STATUS_TOPIC_COUNT] = {
      "/Canary/Status/Info", "/Canary/Status/CurrentPage", "/Canary/Status/PageKeys",
      "/Canary/Status/Pages"};
  if (i == NT4_PLAIN_ACTIVE_PAGE) {
    return NT4_ACTIVE_PAGE_TOPIC;
  }
#if !CANARY_RELEASE
  if (i == 0) {
    return "/Canary/Status/DebugLog";
  }
#endif
  return i == 0 ? NULL : kStatus[i - 1];
}

// Declares or withdraws the plain topics to match s_plain_wanted. True if a send must be retried.
static bool declare_plain_topics(void) {
  bool retry = false;
  for (unsigned i = 0; i < NT4_PLAIN_COUNT; ++i) {
    const bool declared = (s_plain_declared & (1u << i)) != 0;
    if (declared == s_plain_wanted || plain_topic(i) == NULL) {
      continue;
    }
    const nt4_pub_result_t result =
        declared ? send_unpublish(NT4_PLAIN_PUBUID_BASE + i)
                 : send_publish_typed_topic(
                       plain_topic(i), NT4_PLAIN_PUBUID_BASE + i,
                       i == 0 || i == NT4_PLAIN_ACTIVE_PAGE ? "string" : kStatusTopicTypes[i - 1]);
    if (!nt4_pub_settled(result)) {
      retry = true;
      continue;
    }
    s_plain_declared ^= 1u << i;
    if (!declared) {
      s_status_dirty = (uint8_t)((1u << NT4_STATUS_TOPIC_COUNT) - 1);
      s_plain_page_pending |= i == NT4_PLAIN_ACTIVE_PAGE;
    }
  }
  return retry;
}

// Puts on the wire every publisher declaration (and release) that is owed, unless the board is
// not connected, in which case it stays owed (s_publisher_work) for the next call.
// A send lwIP could not queue stays owed too and is retried WS_SESSION_SEND_RETRY_MS later.
static void declare_publishers(void) {
  if (!s_publisher_work || !nt4_transport_open() ||
      absolute_time_diff_us(get_absolute_time(), s_publisher_retry_at) > 0) {
    return;
  }
  s_publisher_work = false;

  bool retry = nt4_pub_declare(&s_fixed_done, NT4_FIXED_PUBLISHERS, send_fixed_publisher);
  retry |= declare_plain_topics();
  for (size_t i = 0; i < NT4_DYNAMIC_PUBLISHER_MAX; ++i) {
    dynamic_bool_publisher_t *slot = &s_dynamic_bool_publishers[i];
    const uint32_t pubuid = NT4_DYNAMIC_PUBLISHER_PUBUID_BASE + (uint32_t)i;
    if (slot->unpublish_pending) {
      slot->unpublish_pending = !nt4_pub_settled(send_unpublish(pubuid));
      retry |= slot->unpublish_pending;
    }
    if (slot->in_use && !slot->declared) {
      slot->declared = nt4_pub_settled(send_publish_dynamic_topic(slot->topic, pubuid, slot->type));
      retry |= !slot->declared;
    }
  }
  if (retry) {
    owe_work();
    s_publisher_retry_at = make_timeout_time_ms(WS_SESSION_SEND_RETRY_MS);
  }
}

void nt4_set_active_page(const char *key) {
  // Only a lone board writes the common ActivePage; with more than one, a swipe stays on its own
  // screen (pages/page_request.h).
  if (key == NULL || (s_plain_declared & (1u << NT4_PLAIN_ACTIVE_PAGE)) == 0) {
    return;
  }
  if (!send_string_value(NT4_PLAIN_PUBUID_BASE + NT4_PLAIN_ACTIVE_PAGE, key)) {
    debug_log_linef("[NT4] active-page value send failed for '%s' (state=%d)", key,
                    (int)nt4_state());
    return;
  }
  // ntcore never echoes a client's own value back, so mirror it locally: otherwise page_manager
  // would read a stale copy of the topic (NT4-CONN-005 in docs/internals/behavior.md).
  nt4_topics_set_string_local(NT4_ACTIVE_PAGE_TOPIC, "string", key);
}

// Shared by nt4_publish_{bool,string,double}_start(): claims a free
// pool slot for topic, declares it at once if connected (a no-op send otherwise;
// ws_on_open() re-declares every live slot on the next connection) and returns
// its pubuid, or NT4_INVALID_PUBUID if the pool is full or topic doesn't fit.
// noinline: inlined into each of the three public wrappers it was 296 bytes of SRAM apiece.
CANARY_NOINLINE static uint32_t start_dynamic_publisher(const char *topic, nt4_value_type_t type) {
  if (!nt4_topic_name_is_safe(topic) || strlen(topic) >= NT4_TOPIC_NAME_MAX) {
    return NT4_INVALID_PUBUID;
  }
  for (size_t i = 0; i < NT4_DYNAMIC_PUBLISHER_MAX; ++i) {
    if (s_dynamic_bool_publishers[i].in_use || s_dynamic_bool_publishers[i].unpublish_pending) {
      continue;
    }
    s_dynamic_bool_publishers[i].in_use = true;
    s_dynamic_bool_publishers[i].declared = false;
    s_dynamic_bool_publishers[i].type = type;
    strncpy(s_dynamic_bool_publishers[i].topic, topic, NT4_TOPIC_NAME_MAX - 1);
    s_dynamic_bool_publishers[i].topic[NT4_TOPIC_NAME_MAX - 1] = '\0';

    const uint32_t pubuid = NT4_DYNAMIC_PUBLISHER_PUBUID_BASE + (uint32_t)i;
    // Declare immediately if a connection already exists -- ws_on_open()
    // only re-declares slots that were already in_use *before* it ran, so
    // a widget constructed after connect (the normal case: page activation
    // happens well after nt4_start()) would otherwise never get declared
    // at all.
    owe_work();
    declare_publishers();
    return pubuid;
  }
  debug_log_linef("[NT4] dynamic publisher pool full (%d), dropping '%s'",
                  NT4_DYNAMIC_PUBLISHER_MAX, topic);
  return NT4_INVALID_PUBUID;
}

// The live slot for pubuid if it is of the given type, else NULL.
static dynamic_bool_publisher_t *find_dynamic_publisher(uint32_t pubuid, nt4_value_type_t type) {
  if (pubuid < NT4_DYNAMIC_PUBLISHER_PUBUID_BASE ||
      pubuid - NT4_DYNAMIC_PUBLISHER_PUBUID_BASE >= NT4_DYNAMIC_PUBLISHER_MAX) {
    return NULL;
  }
  dynamic_bool_publisher_t *slot =
      &s_dynamic_bool_publishers[pubuid - NT4_DYNAMIC_PUBLISHER_PUBUID_BASE];
  return slot->in_use && slot->type == type ? slot : NULL;
}

CANARY_NOINLINE static void stop_dynamic_publisher(uint32_t pubuid, nt4_value_type_t type) {
  dynamic_bool_publisher_t *slot = find_dynamic_publisher(pubuid, type);
  if (slot == NULL) {
    return;
  }
  if (slot->declared && nt4_transport_open()) {
    // The release is a write too (retried after ERR_MEM): the slot stays taken until it has been sent.
    slot->unpublish_pending = true;
    owe_work();
    declare_publishers();
  }
  slot->in_use = false;
  slot->declared = false;
  slot->type = NT4_VALUE_BOOLEAN;
  slot->topic[0] = '\0';
}

uint32_t nt4_publish_bool_start(const char *topic) {
  return start_dynamic_publisher(topic, NT4_VALUE_BOOLEAN);
}

bool nt4_publish_bool_set(uint32_t pubuid, bool value) {
  if (find_dynamic_publisher(pubuid, NT4_VALUE_BOOLEAN) == NULL) {
    debug_log_linef("[NT4] publish_bool_set: pubuid=%lu not a live bool publisher, ignoring",
                    (unsigned long)pubuid);
    return false;
  }
  const uint8_t raw = value ? 0xc3 : 0xc2;
  return send_scalar_value(pubuid, NT4_VALUE_BOOLEAN, &raw, 1);
}

void nt4_publish_bool_stop(uint32_t pubuid) {
  stop_dynamic_publisher(pubuid, NT4_VALUE_BOOLEAN);
}

uint32_t nt4_publish_string_start(const char *topic) {
  return start_dynamic_publisher(topic, NT4_VALUE_STRING);
}

bool nt4_publish_string_set(uint32_t pubuid, const char *value) {
  const dynamic_bool_publisher_t *slot = find_dynamic_publisher(pubuid, NT4_VALUE_STRING);
  return slot != NULL && slot->declared && send_string_value(pubuid, value);
}

void nt4_publish_string_stop(uint32_t pubuid) {
  stop_dynamic_publisher(pubuid, NT4_VALUE_STRING);
}

uint32_t nt4_publish_double_start(const char *topic) {
  return start_dynamic_publisher(topic, NT4_VALUE_DOUBLE);
}

bool nt4_publish_double_set(uint32_t pubuid, double value) {
  if (find_dynamic_publisher(pubuid, NT4_VALUE_DOUBLE) == NULL) {
    return false;
  }
  uint64_t bits;
  memcpy(&bits, &value, sizeof(bits));
  uint8_t raw[9] = {0xcb};  // msgpack float64, big-endian
  for (int i = 1; i < 9; ++i) {
    raw[i] = (uint8_t)(bits >> (8 * (8 - i)));
  }
  return send_scalar_value(pubuid, NT4_VALUE_DOUBLE, raw, sizeof(raw));
}

void nt4_publish_double_stop(uint32_t pubuid) {
  stop_dynamic_publisher(pubuid, NT4_VALUE_DOUBLE);
}

// --- the other Boards' topic names ---------------------------------------------------------------

// Beside the main and page subscriptions (nt4/nt4_subscriptions.h): names only, so it costs no
// values, and it is not one of the counted set.
#define NT4_DEVICES_SUBUID 3

static bool s_watching_devices;

bool nt4_watch_devices(void) {
  if (s_watching_devices || !nt4_transport_open()) {
    return s_watching_devices;
  }
  static const char *const kTopics[] = DEVICE_WATCHED_PREFIXES;
  char payload[160];
  const size_t len = nt4_subscribe_payload_build(
      kTopics, sizeof(kTopics) / sizeof(kTopics[0]), NT4_DEVICES_SUBUID,
      "{\"prefix\":true,\"topicsonly\":true}", payload, sizeof(payload));
  s_watching_devices = len != 0 && nt4_transport_send_ws_text(payload) == ERR_OK;
  return s_watching_devices;
}

void nt4_set_plain_topics(bool on) {
  s_plain_wanted = on;
  s_plain_page_pending &= on;
  owe_work();
  declare_publishers();
}

// --- called by the transport -------------------------------------------------------------------------

// The connection is gone.
void nt4_publishers_session_reset(void) {
  s_publisher_retry_at = get_absolute_time();
  s_plain_page_pending = false;
}

// The upgrade finished: every publisher is declared again (a declaration doesn't survive a reconnect), and
// every status topic goes out again.
void nt4_publishers_session_opened(void) {
  s_watching_devices = false;  // a new session has none of the last one's subscriptions
  s_fixed_done = CANARY_RELEASE ? 1u : 0u;
  for (size_t i = 0; i < NT4_DYNAMIC_PUBLISHER_MAX; ++i) {
    s_dynamic_bool_publishers[i].declared = false;
    s_dynamic_bool_publishers[i].unpublish_pending = false;  // the old connection took them with it
  }
  s_status_dirty = (uint8_t)((1u << NT4_STATUS_TOPIC_COUNT) - 1);
  s_plain_wanted = false;  // until nt4_solo.c has listened again
  s_plain_declared = 0;
  s_plain_page_pending = false;
  owe_work();
  declare_publishers();
}

// Called by nt4_poll() on every pass while the connection is open.
void nt4_publishers_poll(void) {
  declare_publishers();

  // A value for a lone board's ActivePage, so that clients can see and edit the topic before any
  // swipe. Not over one a robot program has written (it has arrived by now: the board listened for
  // NT4_SOLO_SETTLE_MS first).
  if (s_plain_page_pending && FIXED_DECLARED()) {
    s_plain_page_pending = false;
    if (!nt4_topics_has_value(NT4_ACTIVE_PAGE_TOPIC)) {
      nt4_set_active_page("");
    }
  }

  publish_status_topics();
  g_nt4_publishers_busy = !PUBLISHERS_IDLE();
}

// The debug_log_line() primary sink: a no-op while not connected.
bool nt4_publishers_debug_log(const char *message) {
  if ((s_plain_declared & 1u) != 0) {
    (void)send_string_value(NT4_PLAIN_PUBUID_BASE, message);
  }
  return send_string_value(NT4_DEBUG_LOG_PUBUID, message);
}
