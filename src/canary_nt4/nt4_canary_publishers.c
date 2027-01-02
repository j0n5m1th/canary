// This Board's own publishers (see the header). Cold code: it runs once per session and when
// something it reports changes, so it lives in flash.
#include "canary_nt4/nt4_canary_publishers.h"

#include <stddef.h>
#include <stdint.h>

#include "canary_nt4/nt4_status_topics.h"
#include "canary_nt4/nt4_topic_names.h"
#include "debug_log.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_publisher_client.h"
#include "nt4/nt4_topics.h"

// A lone Board (canary_nt4/nt4_solo.h) also serves the plain names a one-board robot program uses:
// /Canary/Status/* and /Canary/ActivePage.
// The debug log is published so debug_log_line() messages are visible from any NT4 client without
// serial access. The server keeps only the latest value; watch it live.
#define NT4_DEBUG_LOG_PUBUID NT4_CLIENT_PUBUID_FIRST
// The NT4_STATUS_* topics, in nt4_status_topic_t order: 101..104.
#define NT4_STATUS_PUBUID_BASE (NT4_DEBUG_LOG_PUBUID + 1u)
// The plain topics, in plain_topic() order: the debug log, the status topics, the active page.
#define NT4_PLAIN_PUBUID_BASE (NT4_STATUS_PUBUID_BASE + NT4_STATUS_TOPIC_COUNT)
#define NT4_PLAIN_COUNT (2 + NT4_STATUS_TOPIC_COUNT)
#define NT4_PLAIN_ACTIVE_PAGE (1 + NT4_STATUS_TOPIC_COUNT)  // its index among them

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

// The fixed publishers: bit 0 the debug log, then the status topics. A bit is set once that
// declaration went out (or can never go out); a release image has no debug log.
#define NT4_FIXED_PUBLISHERS (1 + NT4_STATUS_TOPIC_COUNT)
static uint32_t s_fixed_done;
#define FIXED_DECLARED() nt4_pub_complete(s_fixed_done, NT4_FIXED_PUBLISHERS)
_Static_assert(NT4_PLAIN_PUBUID_BASE == NT4_DEBUG_LOG_PUBUID + NT4_FIXED_PUBLISHERS,
               "send_fixed_publisher() derives the pubuid from the bit");
_Static_assert(NT4_PLAIN_PUBUID_BASE + NT4_PLAIN_COUNT <= NT4_DYNAMIC_PUBLISHER_PUBUID_BASE,
               "these pubuids must stay below the widgets'");

static bool s_watching_devices;

// A value goes out only once every fixed declaration has.
static bool send_string(uint32_t pubuid, const char *value) {
  return FIXED_DECLARED() && nt4_publisher_send_string(pubuid, value);
}

void nt4_status_topic_changed(nt4_status_topic_t topic) {
  s_status_dirty = (uint8_t)(s_status_dirty | (1u << topic));
  nt4_publisher_wake();
}

static size_t write_status_topic(uint8_t *out, size_t cap, const void *ctx, uint8_t *nt4_type) {
  return nt4_status_topic_value((nt4_status_topic_t)(uintptr_t)ctx, out, cap, nt4_type);
}

// Publishes every dirty status topic, once the clock is synced (a value must win
// "largest timestamp" -- see nt4_transport_timestamp_us()). A send that fails for TX
// backpressure stays dirty and is retried next poll.
static void publish_status_topics(void) {
  if (s_status_dirty == 0 || !nt4_clock_sync_has_offset() || !FIXED_DECLARED()) {
    return;
  }
  for (unsigned t = 0; t < NT4_STATUS_TOPIC_COUNT; ++t) {
    const void *which = (const void *)(uintptr_t)t;
    if ((s_status_dirty & (1u << t)) != 0 &&
        nt4_publisher_send(NT4_STATUS_PUBUID_BASE + t, write_status_topic, which) !=
            NT4_RECORD_FAILED &&
        ((s_plain_declared & (1u << (1 + t))) == 0 ||
         nt4_publisher_send(NT4_PLAIN_PUBUID_BASE + 1 + t, write_status_topic, which) !=
             NT4_RECORD_FAILED)) {
      s_status_dirty = (uint8_t)(s_status_dirty & ~(1u << t));
    }
  }
}

// One fixed publisher's declaration (see s_fixed_done for the bit order).
static nt4_pub_result_t send_fixed_publisher(unsigned bit) {
  const char *topic =
      device_topic(bit == 0 ? DEVICE_TOPIC_STATUS_DEBUG_LOG : kStatusTopics[bit - 1]);
  const char *type = bit == 0 ? "string" : kStatusTopicTypes[bit - 1];
  return nt4_publisher_declare(topic, NT4_DEBUG_LOG_PUBUID + bit, type);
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
        declared ? nt4_publisher_undeclare(NT4_PLAIN_PUBUID_BASE + i)
                 : nt4_publisher_declare(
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

void nt4_set_active_page(const char *key) {
  // Only a lone board writes the common ActivePage; with more than one, a swipe stays on its own
  // screen (pages/page_request.h).
  if (key == NULL || (s_plain_declared & (1u << NT4_PLAIN_ACTIVE_PAGE)) == 0) {
    return;
  }
  if (!send_string(NT4_PLAIN_PUBUID_BASE + NT4_PLAIN_ACTIVE_PAGE, key)) {
    debug_log_linef("[NT4] active-page value send failed for '%s' (state=%d)", key,
                    (int)nt4_state());
    return;
  }
  // ntcore never echoes a client's own value back, so mirror it locally: otherwise page_manager
  // would read a stale copy of the topic (NT4-CONN-005 in docs/internals/behavior.md).
  nt4_topics_set_string_local(NT4_ACTIVE_PAGE_TOPIC, "string", key);
}

// Beside the main and page subscriptions (nt4/nt4_subscriptions.h): names only, so it costs no
// values, and it is not one of the counted set.
#define NT4_DEVICES_SUBUID 3

bool nt4_watch_devices(void) {
  if (!s_watching_devices) {
    static const char *const kTopics[] = DEVICE_WATCHED_PREFIXES;
    s_watching_devices =
        nt4_subscribe_names(NT4_DEVICES_SUBUID, kTopics, sizeof(kTopics) / sizeof(kTopics[0]));
  }
  return s_watching_devices;
}

void nt4_set_plain_topics(bool on) {
  s_plain_wanted = on;
  s_plain_page_pending &= on;
  nt4_publisher_owe();
}

// --- the publishers' callbacks ------------------------------------------------------------------

// Every publisher is declared again (a declaration doesn't survive a reconnect), and every status
// topic goes out again.
static void session_opened(void) {
  s_watching_devices = false;  // a new session has none of the last one's subscriptions
  s_fixed_done = CANARY_RELEASE ? 1u : 0u;
  s_status_dirty = (uint8_t)((1u << NT4_STATUS_TOPIC_COUNT) - 1);
  s_plain_wanted = false;  // until nt4_solo.c has listened again
  s_plain_declared = 0;
  s_plain_page_pending = false;
}

static void session_closed(void) {
  s_plain_page_pending = false;
}

static bool declare(void) {
  const bool retry = nt4_pub_declare(&s_fixed_done, NT4_FIXED_PUBLISHERS, send_fixed_publisher);
  return declare_plain_topics() || retry;
}

static bool poll(void) {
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
  return s_plain_page_pending || s_status_dirty != 0;
}

static bool debug_log(const char *message) {
  if ((s_plain_declared & 1u) != 0) {
    (void)send_string(NT4_PLAIN_PUBUID_BASE, message);
  }
  return send_string(NT4_DEBUG_LOG_PUBUID, message);
}

void nt4_canary_publishers_init(void) {
  static const nt4_publisher_client_t kClient = {session_opened, session_closed, declare, poll,
                                                 debug_log};
  nt4_publisher_client_set(&kClient);
}
