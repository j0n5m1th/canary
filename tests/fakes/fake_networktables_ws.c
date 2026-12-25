// Test-only fake implementation of networktables_ws.h -- see
// fake_networktables_ws.h. Every NT4-aware widget (src/nt4_widgets/*.cpp)
// and page_manager.cpp itself call directly into this API; this file lets
// them link and run on the host with no real NT4 connection at all. Every
// "get" function returns false (no value) unless a test explicitly wired
// one up here, matching the real client's own "no value yet" contract
// (widgets show a neutral "pending" indicator, not a
// guessed value, until their topic's first value arrives) -- so
// constructing every widget kind against an NT4 session that never
// delivers any values is itself a real, intended state, not a test
// artifact.

#include "canary_nt4/nt4_canary_publishers.h"
#include "canary_nt4/nt4_status_topics.h"
#include "canary_nt4/nt4_topic_names.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_publish.h"

#include <string.h>

#include "nt4/nt4_subscriptions.h"

#define FAKE_STATUS_MAX 32
#define FAKE_ACTIVE_PAGE_MAX 32

static char s_status[FAKE_STATUS_MAX] = "Idle";
static char s_active_page[FAKE_ACTIVE_PAGE_MAX] = "";
static int s_has_active_page = 0;
static int s_active_page_send_fails = 0;
// Moves on every store, like the real topic table's value generation.
static uint32_t s_active_page_generation = 0;
// This board's own ActivePage (a swipe's request), beside the common one above.
static char s_device_page[FAKE_ACTIVE_PAGE_MAX] = "";
static int s_has_device_page = 0;
static uint32_t s_device_page_generation = 0;

static char s_numeric_topic[NT4_TOPIC_NAME_MAX] = "";
static int s_has_numeric_double = 0;
static double s_numeric_double = 0.0;
static int s_has_numeric_int = 0;
static uint32_t s_numeric_generation =
    0;  // moves on every fake_nt4_set_numeric_values(): a "robot update"
static int64_t s_numeric_int = 0;

// One settable raw (struct) value, e.g. the DriverStation ControlWord. Unset by
// default, so every "get raw" returns no value unless a test wires one up.
#define FAKE_RAW_MAX 64  // a swerve module-states array (4 x 16 bytes) fits
static char s_raw_topic[NT4_TOPIC_NAME_MAX] = "";
static uint8_t s_raw_bytes[FAKE_RAW_MAX];
static size_t s_raw_length = 0;
static int s_has_raw = 0;
static uint32_t s_raw_generation = 0;  // bumped by each fake_nt4_set_raw(), like a stored value

void fake_nt4_set_raw(const char *topic, const uint8_t *data, size_t length) {
  strncpy(s_raw_topic, topic != NULL ? topic : "", sizeof(s_raw_topic) - 1);
  s_raw_topic[sizeof(s_raw_topic) - 1] = '\0';
  s_raw_length = length < FAKE_RAW_MAX ? length : FAKE_RAW_MAX;
  memcpy(s_raw_bytes, data, s_raw_length);
  s_has_raw = 1;
  ++s_raw_generation;
}

void fake_nt4_clear_raw(void) {
  s_has_raw = 0;
  s_raw_length = 0;
}

void fake_nt4_set_status(const char *status) {
  strncpy(s_status, status, sizeof(s_status) - 1);
  s_status[sizeof(s_status) - 1] = '\0';
}

void fake_nt4_set_active_page(const char *key) {
  strncpy(s_active_page, key, sizeof(s_active_page) - 1);
  s_active_page[sizeof(s_active_page) - 1] = '\0';
  s_has_active_page = 1;
  ++s_active_page_generation;
}

void fake_nt4_set_numeric_values(const char *topic, bool has_double, double as_double, bool has_int,
                                 int64_t as_int) {
  strncpy(s_numeric_topic, topic != NULL ? topic : "", sizeof(s_numeric_topic) - 1);
  s_numeric_topic[sizeof(s_numeric_topic) - 1] = '\0';
  s_has_numeric_double = has_double;
  s_numeric_double = as_double;
  s_has_numeric_int = has_int;
  s_numeric_int = as_int;
  ++s_numeric_generation;
}

void fake_nt4_clear_numeric_values(void) {
  s_numeric_topic[0] = '\0';
  s_has_numeric_double = 0;
  s_numeric_double = 0.0;
  s_has_numeric_int = 0;
  s_numeric_int = 0;
}

void nt4_start(const char *server_ip, uint16_t port, const char *client_name) {
  (void)server_ip;
  (void)port;
  (void)client_name;
}

void nt4_poll(void) {}
void nt4_forget_unannounced(const char *name) {
  (void)name;
}

void fake_nt4_set_active_page_send_fails(int fails) {
  s_active_page_send_fails = fails;
}

void nt4_set_active_page(const char *key) {
  if (key == NULL || s_active_page_send_fails) {
    return;  // a failed send mirrors nothing locally, like the real client
  }
  // Mirrors the value locally, exactly like the real client does
  // (nt4_canary_publishers.c's nt4_set_active_page()): a real ntcore server
  // does NOT echo this client's own publish back to its own subscription,
  // so page_manager_poll() must see a firmware-originated switch (a
  // swipe, or the vanished-page fallback) through the same read path a
  // robot-originated one arrives on.
  fake_nt4_set_active_page(key);
}

static uint32_t s_next_pubuid = 110;

uint32_t nt4_publish_bool_start(const char *topic) {
  (void)topic;
  return s_next_pubuid++;
}

// String publishers (the Selectable's selected/tune): a bounded pool
// like the real one (FAKE_STRING_PUBLISHER_MAX live at once, NT4_INVALID_PUBUID
// when it is exhausted or forced full), a record of what was started and
// stopped, and a record of every string actually "sent". Like the real
// nt4_publish_string_set(), a set while the status is not "Connected" sends
// nothing and returns false.
#define FAKE_STRING_PUBLISHER_MAX 8
typedef struct {
  int live;
  char topic[NT4_TOPIC_NAME_MAX];
} fake_string_publisher_t;
static fake_string_publisher_t s_string_publishers[FAKE_STRING_PUBLISHER_MAX];
static int s_string_publisher_pool_full = 0;
static unsigned s_string_publishes = 0;
static char s_last_string_published[256] = "";
static char s_last_string_published_topic[NT4_TOPIC_NAME_MAX] = "";
static unsigned s_string_publisher_starts = 0;
static unsigned s_string_publisher_stops = 0;

uint32_t nt4_publish_string_start(const char *topic) {
  if (topic == NULL || strlen(topic) >= NT4_TOPIC_NAME_MAX || s_string_publisher_pool_full) {
    return NT4_INVALID_PUBUID;
  }
  for (int i = 0; i < FAKE_STRING_PUBLISHER_MAX; ++i) {
    if (!s_string_publishers[i].live) {
      s_string_publishers[i].live = 1;
      strncpy(s_string_publishers[i].topic, topic, sizeof(s_string_publishers[i].topic) - 1);
      s_string_publishers[i].topic[sizeof(s_string_publishers[i].topic) - 1] = '\0';
      ++s_string_publisher_starts;
      return 200u + (uint32_t)i;
    }
  }
  return NT4_INVALID_PUBUID;
}

bool nt4_publish_string_set(uint32_t pubuid, const char *value) {
  if (pubuid < 200u || pubuid >= 200u + FAKE_STRING_PUBLISHER_MAX || value == NULL ||
      !s_string_publishers[pubuid - 200u].live || strcmp(s_status, "Connected") != 0) {
    return false;
  }
  ++s_string_publishes;
  strncpy(s_last_string_published, value, sizeof(s_last_string_published) - 1);
  s_last_string_published[sizeof(s_last_string_published) - 1] = '\0';
  strncpy(s_last_string_published_topic, s_string_publishers[pubuid - 200u].topic,
          sizeof(s_last_string_published_topic) - 1);
  s_last_string_published_topic[sizeof(s_last_string_published_topic) - 1] = '\0';
  return true;
}

void nt4_publish_string_stop(uint32_t pubuid) {
  if (pubuid < 200u || pubuid >= 200u + FAKE_STRING_PUBLISHER_MAX ||
      !s_string_publishers[pubuid - 200u].live) {
    return;
  }
  s_string_publishers[pubuid - 200u].live = 0;
  s_string_publishers[pubuid - 200u].topic[0] = '\0';
  ++s_string_publisher_stops;
}

void fake_nt4_set_string_publisher_pool_full(bool full) {
  s_string_publisher_pool_full = full ? 1 : 0;
}
unsigned fake_nt4_string_publish_count(void) {
  return s_string_publishes;
}
const char *fake_nt4_last_string_published(void) {
  return s_last_string_published;
}
const char *fake_nt4_last_string_published_topic(void) {
  return s_last_string_published_topic;
}
unsigned fake_nt4_string_publisher_live_count(void) {
  unsigned n = 0;
  for (int i = 0; i < FAKE_STRING_PUBLISHER_MAX; ++i) {
    n += s_string_publishers[i].live ? 1u : 0u;
  }
  return n;
}
unsigned fake_nt4_string_publisher_start_count(void) {
  return s_string_publisher_starts;
}
unsigned fake_nt4_string_publisher_stop_count(void) {
  return s_string_publisher_stops;
}
void fake_nt4_reset_string_publishes(void) {
  s_string_publishes = 0;
  s_last_string_published[0] = '\0';
  s_last_string_published_topic[0] = '\0';
}

static unsigned s_bool_publishes = 0;
static bool s_last_bool_published = false;

bool nt4_publish_bool_set(uint32_t pubuid, bool value) {
  (void)pubuid;
  ++s_bool_publishes;
  s_last_bool_published = value;
  return true;
}

unsigned fake_nt4_bool_publish_count(void) {
  return s_bool_publishes;
}
bool fake_nt4_last_bool_published(void) {
  return s_last_bool_published;
}
void fake_nt4_reset_bool_publishes(void) {
  s_bool_publishes = 0;
  s_last_bool_published = false;
}

void nt4_publish_bool_stop(uint32_t pubuid) {
  (void)pubuid;
}

// Double publishers (the number slider's write-back): a bounded pool like the real one.
// A set while the status is not "Connected" is refused (false) and not counted.
#define FAKE_DOUBLE_PUBLISHER_MAX 8
#define FAKE_DOUBLE_PUBUID_BASE 300u
typedef struct {
  int live;
  char topic[NT4_TOPIC_NAME_MAX];
} fake_double_publisher_t;
static fake_double_publisher_t s_double_publishers[FAKE_DOUBLE_PUBLISHER_MAX];
static int s_double_publisher_pool_full = 0;
static unsigned s_double_publishes = 0;
static double s_last_double_published = 0.0;
static char s_last_double_published_topic[NT4_TOPIC_NAME_MAX] = "";
static unsigned s_double_publisher_starts = 0;
static unsigned s_double_publisher_stops = 0;

uint32_t nt4_publish_double_start(const char *topic) {
  if (topic == NULL || strlen(topic) >= NT4_TOPIC_NAME_MAX || s_double_publisher_pool_full) {
    return NT4_INVALID_PUBUID;
  }
  for (unsigned i = 0; i < FAKE_DOUBLE_PUBLISHER_MAX; ++i) {
    if (!s_double_publishers[i].live) {
      s_double_publishers[i].live = 1;
      strncpy(s_double_publishers[i].topic, topic, sizeof(s_double_publishers[i].topic) - 1);
      s_double_publishers[i].topic[sizeof(s_double_publishers[i].topic) - 1] = '\0';
      ++s_double_publisher_starts;
      return FAKE_DOUBLE_PUBUID_BASE + i;
    }
  }
  return NT4_INVALID_PUBUID;
}

bool nt4_publish_double_set(uint32_t pubuid, double value) {
  if (pubuid < FAKE_DOUBLE_PUBUID_BASE ||
      pubuid - FAKE_DOUBLE_PUBUID_BASE >= FAKE_DOUBLE_PUBLISHER_MAX ||
      !s_double_publishers[pubuid - FAKE_DOUBLE_PUBUID_BASE].live ||
      strcmp(s_status, "Connected") != 0) {
    return false;
  }
  ++s_double_publishes;
  s_last_double_published = value;
  strncpy(s_last_double_published_topic,
          s_double_publishers[pubuid - FAKE_DOUBLE_PUBUID_BASE].topic,
          sizeof(s_last_double_published_topic) - 1);
  s_last_double_published_topic[sizeof(s_last_double_published_topic) - 1] = '\0';
  return true;
}

void nt4_publish_double_stop(uint32_t pubuid) {
  if (pubuid < FAKE_DOUBLE_PUBUID_BASE ||
      pubuid - FAKE_DOUBLE_PUBUID_BASE >= FAKE_DOUBLE_PUBLISHER_MAX ||
      !s_double_publishers[pubuid - FAKE_DOUBLE_PUBUID_BASE].live) {
    return;
  }
  s_double_publishers[pubuid - FAKE_DOUBLE_PUBUID_BASE].live = 0;
  s_double_publishers[pubuid - FAKE_DOUBLE_PUBUID_BASE].topic[0] = '\0';
  ++s_double_publisher_stops;
}

void fake_nt4_set_double_publisher_pool_full(bool full) {
  s_double_publisher_pool_full = full ? 1 : 0;
}
unsigned fake_nt4_double_publish_count(void) {
  return s_double_publishes;
}
double fake_nt4_last_double_published(void) {
  return s_last_double_published;
}
const char *fake_nt4_last_double_published_topic(void) {
  return s_last_double_published_topic;
}
unsigned fake_nt4_double_publisher_live_count(void) {
  unsigned n = 0;
  for (unsigned i = 0; i < FAKE_DOUBLE_PUBLISHER_MAX; ++i) {
    n += s_double_publishers[i].live ? 1u : 0u;
  }
  return n;
}
unsigned fake_nt4_double_publisher_start_count(void) {
  return s_double_publisher_starts;
}
unsigned fake_nt4_double_publisher_stop_count(void) {
  return s_double_publisher_stops;
}
void fake_nt4_reset_double_publishes(void) {
  s_double_publishes = 0;
  s_last_double_published = 0.0;
  s_last_double_published_topic[0] = '\0';
}

const char *nt4_status(void) {
  return s_status;
}

bool nt4_is_connected(void) {
  return strcmp(s_status, "Connected") == 0;
}

const char *nt4_server_ip(void) {
  return "127.0.0.1";
}

const char *nt4_diagnostics(void) {
  return "F0 T0 B0 A0 V0 U0 E0 K0/256 X0 S0/12";
}

// Backed by the REAL refcounted nt4/nt4_subscriptions.c set (NT4_MAX_
// SUBSCRIPTIONS cap included), same as the real transport, so a test can
// check that page_manager and the widgets it constructs take and release
// references in balance (see fake_nt4_subscription_count()).
bool nt4_subscribe(const char *topic) {
  return nt4_subscriptions_add(topic);
}

bool nt4_subscribe_permanent(const char *topic) {
  return nt4_subscriptions_add_permanent(topic);
}

void nt4_unsubscribe(const char *topic) {
  nt4_subscriptions_remove(topic);
}

size_t fake_nt4_subscription_count(void) {
  return nt4_subscriptions_count();
}

void nt4_status_topic_changed(nt4_status_topic_t topic) {
  (void)topic;
}

void nt4_subscribe_defer_begin(void) {}

void nt4_subscribe_defer_end(void) {}

// Sample values for tools that want a page to look populated (the web page builder's preview): a
// small table of numeric, boolean and raw values by topic name, consulted after the one-topic slots
// above and below. Empty by default, so nothing changes for the tests. Its generation is always 1:
// widgets gate their reads on a nonzero generation, as with a topic that has received a value.
#define FAKE_SAMPLES 16
typedef struct {
  int used;
  int kind;  // 0 double, 1 bool, 2 raw
  char name[NT4_TOPIC_NAME_MAX];
  double number;
  bool flag;
  uint8_t raw[FAKE_RAW_MAX];
  size_t raw_length;
} fake_sample_t;
static fake_sample_t s_samples[FAKE_SAMPLES];

static fake_sample_t *sample_slot(const char *topic, int kind, int create) {
  if (topic == NULL) {
    return NULL;
  }
  for (int i = 0; i < FAKE_SAMPLES; ++i) {
    if (s_samples[i].used && s_samples[i].kind == kind && strcmp(s_samples[i].name, topic) == 0) {
      return &s_samples[i];
    }
  }
  if (!create) {
    return NULL;
  }
  for (int i = 0; i < FAKE_SAMPLES; ++i) {
    if (!s_samples[i].used) {
      memset(&s_samples[i], 0, sizeof(s_samples[i]));
      s_samples[i].used = 1;
      s_samples[i].kind = kind;
      strncpy(s_samples[i].name, topic, sizeof(s_samples[i].name) - 1);
      return &s_samples[i];
    }
  }
  return NULL;
}

void fake_nt4_set_sample_double(const char *topic, double value) {
  fake_sample_t *s = sample_slot(topic, 0, 1);
  if (s != NULL) {
    s->number = value;
  }
}

void fake_nt4_set_sample_bool(const char *topic, bool value) {
  fake_sample_t *s = sample_slot(topic, 1, 1);
  if (s != NULL) {
    s->flag = value;
  }
}

void fake_nt4_set_sample_raw(const char *topic, const uint8_t *data, size_t length) {
  fake_sample_t *s = sample_slot(topic, 2, 1);
  if (s != NULL && length <= sizeof(s->raw)) {
    memcpy(s->raw, data, length);
    s->raw_length = length;
  }
}

void fake_nt4_clear_samples(void) {
  memset(s_samples, 0, sizeof(s_samples));
}

// One settable boolean topic with a generation counter, like the real topic
// table's: each fake_nt4_set_bool() is a "robot update" and moves the
// generation, which is what change-gated widgets (NT4CommandButton) key on.
static char s_bool_topic[NT4_TOPIC_NAME_MAX] = "";
static int s_has_bool = 0;
static bool s_bool_value = false;
static uint32_t s_bool_generation = 0;

void fake_nt4_set_bool(const char *topic, bool value) {
  strncpy(s_bool_topic, topic != NULL ? topic : "", sizeof(s_bool_topic) - 1);
  s_bool_topic[sizeof(s_bool_topic) - 1] = '\0';
  s_has_bool = 1;
  s_bool_value = value;
  ++s_bool_generation;
}

void fake_nt4_clear_bool(void) {
  s_has_bool = 0;
  s_bool_value = false;
  s_bool_topic[0] = '\0';
}

bool nt4_get_bool(const char *name, bool *value) {
  if (name == NULL || value == NULL) {
    return false;
  }
  if (!s_has_bool || strcmp(name, s_bool_topic) != 0) {
    const fake_sample_t *s = sample_slot(name, 1, 0);
    if (s == NULL) {
      return false;
    }
    *value = s->flag;
    return true;
  }
  *value = s_bool_value;
  return true;
}

bool nt4_get_double(const char *name, double *value) {
  if (name == NULL || value == NULL) {
    return false;
  }
  if (strcmp(name, s_numeric_topic) != 0 || !s_has_numeric_double) {
    const fake_sample_t *s = sample_slot(name, 0, 0);
    if (s == NULL) {
      return false;
    }
    *value = s->number;
    return true;
  }
  *value = s_numeric_double;
  return true;
}

bool nt4_get_int(const char *name, int64_t *value) {
  if (name == NULL || value == NULL || strcmp(name, s_numeric_topic) != 0 || !s_has_numeric_int) {
    return false;
  }
  *value = s_numeric_int;
  return true;
}

bool nt4_get_double_ref(nt4_topic_ref_t *ref, const char *name, double *value) {
  (void)ref;
  return nt4_get_double(name, value);
}

bool nt4_get_int_ref(nt4_topic_ref_t *ref, const char *name, int64_t *value) {
  (void)ref;
  return nt4_get_int(name, value);
}

// A few settable string topics (a Selectable's selected/value and default) and
// string[] topics (its options), each with a generation counter that moves on
// every set, like the real topic table's.
#define FAKE_STRING_TOPICS 24
#define FAKE_ARRAY_TOPICS 8
#define FAKE_ARRAY_ELEMENTS 16
#define FAKE_ARRAY_ELEMENT_MAX 40
typedef struct {
  int used;
  char name[NT4_TOPIC_NAME_MAX];
  char value[FAKE_ARRAY_ELEMENT_MAX * 4];
  uint32_t generation;
  int has_value;
} fake_string_topic_t;
typedef struct {
  int used;
  char name[NT4_TOPIC_NAME_MAX];
  char items[FAKE_ARRAY_ELEMENTS][FAKE_ARRAY_ELEMENT_MAX];
  size_t count;
  uint32_t generation;
  int has_value;
} fake_array_topic_t;
static fake_string_topic_t s_string_topics[FAKE_STRING_TOPICS];
static fake_array_topic_t s_array_topics[FAKE_ARRAY_TOPICS];
static uint32_t s_next_generation = 1000;
// Bumped whenever a string topic is added or the table cleared: the fake's nt4_revision().
static uint32_t s_names_revision = 1;

static fake_string_topic_t *find_string_topic(const char *name, int create) {
  if (name == NULL)
    return NULL;
  for (int i = 0; i < FAKE_STRING_TOPICS; ++i) {
    if (s_string_topics[i].used && strcmp(s_string_topics[i].name, name) == 0)
      return &s_string_topics[i];
  }
  if (!create)
    return NULL;
  for (int i = 0; i < FAKE_STRING_TOPICS; ++i) {
    if (!s_string_topics[i].used) {
      s_string_topics[i].used = 1;
      strncpy(s_string_topics[i].name, name, sizeof(s_string_topics[i].name) - 1);
      ++s_names_revision;
      return &s_string_topics[i];
    }
  }
  return NULL;
}

static fake_array_topic_t *find_array_topic(const char *name, int create) {
  if (name == NULL)
    return NULL;
  for (int i = 0; i < FAKE_ARRAY_TOPICS; ++i) {
    if (s_array_topics[i].used && strcmp(s_array_topics[i].name, name) == 0)
      return &s_array_topics[i];
  }
  if (!create)
    return NULL;
  for (int i = 0; i < FAKE_ARRAY_TOPICS; ++i) {
    if (!s_array_topics[i].used) {
      s_array_topics[i].used = 1;
      strncpy(s_array_topics[i].name, name, sizeof(s_array_topics[i].name) - 1);
      return &s_array_topics[i];
    }
  }
  return NULL;
}

void fake_nt4_set_string(const char *topic, const char *value) {
  fake_string_topic_t *t = find_string_topic(topic, 1);
  if (t == NULL)
    return;
  strncpy(t->value, value != NULL ? value : "", sizeof(t->value) - 1);
  t->value[sizeof(t->value) - 1] = '\0';
  t->has_value = 1;
  t->generation = ++s_next_generation;
}

void fake_nt4_clear_string(const char *topic) {
  fake_string_topic_t *t = find_string_topic(topic, 0);
  if (t != NULL) {
    t->has_value = 0;
    t->generation = 0;
  }
}

void fake_nt4_set_string_array(const char *topic, const char *const *items, size_t count) {
  fake_array_topic_t *t = find_array_topic(topic, 1);
  if (t == NULL)
    return;
  t->count = count < FAKE_ARRAY_ELEMENTS ? count : FAKE_ARRAY_ELEMENTS;
  for (size_t i = 0; i < t->count; ++i) {
    strncpy(t->items[i], items[i], FAKE_ARRAY_ELEMENT_MAX - 1);
    t->items[i][FAKE_ARRAY_ELEMENT_MAX - 1] = '\0';
  }
  t->has_value = 1;
  t->generation = ++s_next_generation;
}

void fake_nt4_clear_string_array(const char *topic) {
  fake_array_topic_t *t = find_array_topic(topic, 0);
  if (t != NULL) {
    t->has_value = 0;
    t->generation = 0;
    t->count = 0;
  }
}

void fake_nt4_clear_all_strings(void) {
  memset(s_string_topics, 0, sizeof(s_string_topics));
  ++s_names_revision;
  memset(s_array_topics, 0, sizeof(s_array_topics));
}

bool nt4_get_string(const char *name, char *out, size_t out_size) {
  if (strcmp(name, NT4_ACTIVE_PAGE_TOPIC) == 0 && s_has_active_page) {
    strncpy(out, s_active_page, out_size - 1);
    out[out_size - 1] = '\0';
    return true;
  }
  if (strcmp(name, device_topic(DEVICE_TOPIC_ACTIVE_PAGE)) == 0 && s_has_device_page) {
    strncpy(out, s_device_page, out_size - 1);
    out[out_size - 1] = '\0';
    return true;
  }
  const fake_string_topic_t *t = find_string_topic(name, 0);
  if (t != NULL && t->has_value && out != NULL && out_size > 0 && strlen(t->value) < out_size) {
    strcpy(out, t->value);
    return true;
  }
  return false;
}

// The cached-reference getters behave exactly like the by-name ones here
// (this fake has no topic table for a reference to cache into).
bool nt4_get_bool_ref(nt4_topic_ref_t *ref, const char *name, bool *value) {
  (void)ref;
  return nt4_get_bool(name, value);
}

bool nt4_get_string_ref(nt4_topic_ref_t *ref, const char *name, char *out, size_t out_size) {
  (void)ref;
  return nt4_get_string(name, out, out_size);
}

bool nt4_get_raw(const char *name, uint8_t *out, size_t out_size, size_t *out_len) {
  if (name != NULL && (!s_has_raw || strcmp(name, s_raw_topic) != 0)) {
    const fake_sample_t *s = sample_slot(name, 2, 0);
    if (s == NULL) {
      return false;
    }
    const size_t copy = s->raw_length < out_size ? s->raw_length : out_size;
    memcpy(out, s->raw, copy);
    if (out_len != NULL) {
      *out_len = s->raw_length;
    }
    return true;
  }
  if (!s_has_raw || name == NULL || strcmp(name, s_raw_topic) != 0) {
    return false;
  }
  const size_t copy = s_raw_length < out_size ? s_raw_length : out_size;
  memcpy(out, s_raw_bytes, copy);
  if (out_len != NULL) {
    *out_len = s_raw_length;
  }
  return true;
}

static unsigned s_raw_ref_reads;
unsigned fake_nt4_raw_ref_read_count(void) {
  return s_raw_ref_reads;
}

bool nt4_get_raw_ref(nt4_topic_ref_t *ref, const char *name, uint8_t *out, size_t out_size,
                     size_t *out_len) {
  (void)ref;
  ++s_raw_ref_reads;
  return nt4_get_raw(name, out, out_size, out_len);
}

bool nt4_get_string_array_count_ref(nt4_topic_ref_t *ref, const char *name, size_t *out_count) {
  (void)ref;
  return nt4_get_string_array_count(name, out_count);
}

bool nt4_get_string_array_element_ref(nt4_topic_ref_t *ref, const char *name, size_t index,
                                      char *out, size_t out_size) {
  (void)ref;
  return nt4_get_string_array_element(name, index, out, out_size);
}

uint32_t nt4_value_generation_ref(nt4_topic_ref_t *ref, const char *name) {
  (void)ref;
  if (s_has_active_page && name != NULL && strcmp(name, NT4_ACTIVE_PAGE_TOPIC) == 0) {
    return s_active_page_generation;
  }
  if (s_has_device_page && name != NULL &&
      strcmp(name, device_topic(DEVICE_TOPIC_ACTIVE_PAGE)) == 0) {
    return s_device_page_generation;
  }
  if (s_has_bool && name != NULL && strcmp(name, s_bool_topic) == 0) {
    return s_bool_generation;
  }
  if (s_has_raw && name != NULL && strcmp(name, s_raw_topic) == 0) {
    return s_raw_generation;
  }
  if ((s_has_numeric_double || s_has_numeric_int) && name != NULL &&
      strcmp(name, s_numeric_topic) == 0) {
    return s_numeric_generation;
  }
  if (sample_slot(name, 0, 0) != NULL || sample_slot(name, 1, 0) != NULL ||
      sample_slot(name, 2, 0) != NULL) {
    return 1;
  }
  const fake_string_topic_t *st = find_string_topic(name, 0);
  if (st != NULL && st->has_value)
    return st->generation;
  const fake_array_topic_t *at = find_array_topic(name, 0);
  if (at != NULL && at->has_value)
    return at->generation;
  return 0;  // like nt4_get_raw() above: never any value
}

bool nt4_has_value(const char *name) {
  (void)name;
  return false;
}

bool nt4_get_updated_ms(const char *name, uint32_t *out_updated_ms) {
  (void)name;
  (void)out_updated_ms;
  return false;
}

bool nt4_get_source_timestamp_us(const char *name, uint64_t *out_us) {
  (void)name;
  (void)out_us;
  return false;
}

size_t nt4_topic_count(void) {
  return 0;
}

// The fake's topic names are the string topics fake_nt4_set_string() created -- enough for
// auto_selectable/auto_selectable_discovery.cpp, which scans names for "<base>/.type" Selectable markers.
uint32_t nt4_revision(void) {
  return s_names_revision;
}

const char *nt4_name_at(size_t index) {
  size_t seen = 0;
  for (int i = 0; i < FAKE_STRING_TOPICS; ++i) {
    if (s_string_topics[i].used) {
      if (seen == index)
        return s_string_topics[i].name;
      ++seen;
    }
  }
  return NULL;
}

bool nt4_get_announced_type(const char *name, char *out, size_t out_size) {
  (void)name;
  (void)out;
  (void)out_size;
  return false;
}

bool nt4_get_string_array_count(const char *name, size_t *out_count) {
  const fake_array_topic_t *t = find_array_topic(name, 0);
  if (t == NULL || !t->has_value || out_count == NULL)
    return false;
  *out_count = t->count;
  return true;
}

bool nt4_get_string_array_element(const char *name, size_t index, char *out, size_t out_size) {
  const fake_array_topic_t *t = find_array_topic(name, 0);
  if (t == NULL || !t->has_value || out == NULL || out_size == 0 || index >= t->count ||
      strlen(t->items[index]) >= out_size) {
    return false;
  }
  strcpy(out, t->items[index]);
  return true;
}
