// PROMO COPY of tests/fakes/fake_nt4_real_table.cpp (see tools/promo/README.md): identical except that
// string publishers accept writes and record them (promo_published_*), so a tap on a selectable option
// is "sent" and the scripted robot can confirm it. Keep the rest in step with the original.
//
// networktables_ws.h served from the REAL topic table and subscription set --
// the transport-shaped hole in test_scripted_drive (tests/drive/). Everything
// the firmware does between the TCP socket and the widgets (announce parsing,
// binary-frame decoding, topic storage, generation counters, cached refs,
// eviction) is the real code; only what needs lwIP is replaced here:
//
//  - nt4_start()/nt4_poll(): no sockets.
//  - nt4_is_connected()/nt4_status(): a flag the test sets.
//  - subscribe/unsubscribe: kept (the subscription set is the real
//    refcounted one, cap included) but nothing is sent -- the test plays the
//    server and announces whatever the script says.
//  - publishers: no-ops, except nt4_set_active_page(), which mirrors the value
//    locally exactly as the real client does (networktables_ws.c).
//
// Unlike tests/pages/fake_nt4_topic_table.cpp this covers the WHOLE API the
// widgets use (double/int/raw refs, nt4_is_connected(), ...) so page_manager.cpp
// and every NT4-bound widget run unmodified.

#include "canary_nt4/nt4_canary_publishers.h"
#include "canary_nt4/nt4_status_topics.h"
#include "canary_nt4/nt4_topic_names.h"
#include "fake_nt4_real_table.h"

#include <stdio.h>
#include <string.h>

#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_publish.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"

uint64_t g_drive_clock_us = 0;

extern "C" {

static bool s_connected = false;
static int s_subscribe_rejected = 0;

void drive_fake_set_connected(bool connected) {
  s_connected = connected;
}
int drive_fake_subscribe_rejected_count(void) {
  return s_subscribe_rejected;
}
size_t drive_fake_subscription_count(void) {
  return nt4_subscriptions_count();
}

bool drive_fake_is_subscribed(const char *topic) {
  return nt4_subscriptions_contains(topic);
}

void nt4_start(const char *, uint16_t, const char *) {}
void nt4_poll(void) {}
void nt4_forget_unannounced(const char *name) {
  nt4_topics_drop_unannounced(name);
}

void nt4_set_active_page(const char *key) {
  if (key != nullptr) {
    nt4_topics_set_string_local(NT4_ACTIVE_PAGE_TOPIC, "string", key);
  }
}

static uint32_t s_next_pubuid = 110;
uint32_t nt4_publish_bool_start(const char *) {
  return s_next_pubuid++;
}
bool nt4_publish_bool_set(uint32_t, bool) {
  return true;
}
void nt4_publish_bool_stop(uint32_t) {}
uint32_t nt4_publish_double_start(const char *) {
  return s_next_pubuid++;
}
bool nt4_publish_double_set(uint32_t, double) {
  return false;
}
void nt4_publish_double_stop(uint32_t) {}
static char s_pub_topic[64][96];
static char s_last_topic[96];
static char s_last_value[64];
static unsigned s_publish_count = 0;
uint32_t nt4_publish_string_start(const char *topic) {
  const uint32_t id = s_next_pubuid++;
  if (topic != nullptr) {
    strncpy(s_pub_topic[id & 63], topic, sizeof(s_pub_topic[0]) - 1);
  }
  return id;
}
bool nt4_publish_string_set(uint32_t id, const char *value) {
  if (value == nullptr) {
    return true;
  }
  strncpy(s_last_topic, s_pub_topic[id & 63], sizeof(s_last_topic) - 1);
  strncpy(s_last_value, value, sizeof(s_last_value) - 1);
  ++s_publish_count;
  return true;
}
void nt4_publish_string_stop(uint32_t) {}

// Promo hooks: how many string writes a widget has made, and the last one.
unsigned promo_published_count(void) {
  return s_publish_count;
}
const char *promo_published_topic(void) {
  return s_last_topic;
}
const char *promo_published_value(void) {
  return s_last_value;
}

const char *nt4_status(void) {
  return s_connected ? "Connected" : "Idle";
}
bool nt4_is_connected(void) {
  return s_connected;
}

const char *nt4_server_ip(void) {
  return "10.0.0.2";
}
const char *nt4_diagnostics(void) {
  return "scripted-drive";
}

bool nt4_subscribe(const char *topic) {
  if (!nt4_subscriptions_add(topic)) {
    ++s_subscribe_rejected;
    return false;
  }
  return true;
}
bool nt4_subscribe_permanent(const char *topic) {
  if (!nt4_subscriptions_add_permanent(topic)) {
    ++s_subscribe_rejected;
    return false;
  }
  return true;
}
void nt4_unsubscribe(const char *topic) {
  nt4_subscriptions_remove(topic);
}

void nt4_status_topic_changed(nt4_status_topic_t) {}
void nt4_subscribe_defer_begin(void) {}
void nt4_subscribe_defer_end(void) {}

bool nt4_get_bool(const char *name, bool *value) {
  return nt4_topics_get_bool(name, value);
}
bool nt4_get_double(const char *name, double *value) {
  return nt4_topics_get_double(name, value);
}
bool nt4_get_int(const char *name, int64_t *value) {
  return nt4_topics_get_int(name, value);
}
bool nt4_get_string(const char *name, char *out, size_t out_size) {
  return nt4_topics_get_string(name, out, out_size);
}
bool nt4_get_bool_ref(nt4_topic_ref_t *ref, const char *name, bool *value) {
  return nt4_topics_get_bool_ref(ref, name, value);
}
bool nt4_get_double_ref(nt4_topic_ref_t *ref, const char *name, double *value) {
  return nt4_topics_get_double_ref(ref, name, value);
}
bool nt4_get_int_ref(nt4_topic_ref_t *ref, const char *name, int64_t *value) {
  return nt4_topics_get_int_ref(ref, name, value);
}
bool nt4_get_string_ref(nt4_topic_ref_t *ref, const char *name, char *out, size_t out_size) {
  return nt4_topics_get_string_ref(ref, name, out, out_size);
}
bool nt4_get_raw(const char *name, uint8_t *out, size_t out_size, size_t *out_len) {
  return nt4_topics_get_raw(name, out, out_size, out_len);
}
bool nt4_get_raw_ref(nt4_topic_ref_t *ref, const char *name, uint8_t *out, size_t out_size,
                     size_t *out_len) {
  return nt4_topics_get_raw_ref(ref, name, out, out_size, out_len);
}
uint32_t nt4_value_generation_ref(nt4_topic_ref_t *ref, const char *name) {
  return nt4_topics_generation_ref(ref, name);
}
bool nt4_get_string_array_count(const char *name, size_t *out_count) {
  return nt4_topics_get_string_array_count(name, out_count);
}
bool nt4_get_string_array_count_ref(nt4_topic_ref_t *ref, const char *name, size_t *out_count) {
  return nt4_topics_get_string_array_count_ref(ref, name, out_count);
}
bool nt4_get_string_array_element(const char *name, size_t index, char *out, size_t out_size) {
  return nt4_topics_get_string_array_element(name, index, out, out_size);
}
bool nt4_get_string_array_element_ref(nt4_topic_ref_t *ref, const char *name, size_t index,
                                      char *out, size_t out_size) {
  return nt4_topics_get_string_array_element_ref(ref, name, index, out, out_size);
}
bool nt4_has_value(const char *name) {
  return nt4_topics_has_value(name);
}
bool nt4_get_updated_ms(const char *name, uint32_t *out) {
  return nt4_topics_get_updated_ms(name, out);
}
bool nt4_get_source_timestamp_us(const char *name, uint64_t *out) {
  return nt4_topics_get_source_timestamp_us(name, out);
}
size_t nt4_topic_count(void) {
  return nt4_topics_count();
}
uint32_t nt4_revision(void) {
  return nt4_topics_revision();
}
const char *nt4_name_at(size_t index) {
  return nt4_topics_name_at(index);
}
bool nt4_get_announced_type(const char *name, char *out, size_t out_size) {
  return nt4_topics_get_announced_type(name, out, out_size);
}
}  // extern "C"
