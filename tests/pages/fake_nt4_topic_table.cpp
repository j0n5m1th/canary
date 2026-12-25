// Fake implementation of networktables_ws.h for host tests of the page
// loader, camera discovery and the auto-selectable search (test_page_loader,
// test_camera_pages, test_auto_selectable_discovery). Unlike tests/fakes/fake_networktables_ws.c
// (which returns "no value" for everything, to exercise widget pending
// states), this fake DELEGATES every read to the REAL src/nt4/nt4_topics.c
// table, so callers exercise the exact same find_by_name()/
// names_equal()/linear-scan code paths camera_pages_poll() hits on real
// hardware -- the only thing faked away is the lwIP/TinyUSB transport
// (subscribe/unsubscribe are counted no-ops, see bench_subscribe_count()
// below) and page_manager, which needs a live LVGL context.

#include "canary_nt4/nt4_canary_publishers.h"
#include "canary_nt4/nt4_status_topics.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_publish.h"

#include <stdio.h>
#include <string.h>

#include "nt4_subscriptions.h"
#include "nt4_topics.h"
#include "pages/page.h"

// page_manager_register_custom_pages() is declared (with C++ linkage) in
// pages/page_manager.h and called by page_loader.cpp; the real
// page_manager.cpp needs a live LVGL context, so the benchmark provides a
// no-op that just records the last registration. C++ linkage, NOT extern
// "C" -- matches page_manager.h's own declaration.
static int s_register_count = 0;

int bench_register_count(void) {
  return s_register_count;
}

static const PageDescriptor *s_custom_pages = nullptr;
static size_t s_custom_page_count = 0;

void page_manager_register_custom_pages(const PageDescriptor *pages, size_t page_count) {
  s_custom_pages = pages;
  s_custom_page_count = page_count;
  ++s_register_count;
}

// What the loader last registered (test_page_loader reads it back).
const PageDescriptor *fake_registered_custom_pages(size_t *count) {
  *count = s_custom_page_count;
  return s_custom_pages;
}

// The page "on screen", as far as the loader can tell (set by the test).
static char s_active_page_key[32] = "Pre-Match";
static int s_replace_count = 0;
static int s_replace_on_screen_count = 0;

void fake_page_manager_set_active(const char *key) {
  snprintf(s_active_page_key, sizeof(s_active_page_key), "%s", key);
}

void fake_page_manager_reset() {
  s_custom_pages = nullptr;
  s_custom_page_count = 0;
  s_replace_count = 0;
  s_replace_on_screen_count = 0;
  snprintf(s_active_page_key, sizeof(s_active_page_key), "%s", "Pre-Match");
}

int fake_page_manager_replace_count(bool on_screen_only) {
  return on_screen_only ? s_replace_on_screen_count : s_replace_count;
}

const char *page_manager_active_page_key() {
  return s_active_page_key;
}

void page_manager_replace_page(const char *key, void (*apply)()) {
  ++s_replace_count;
  if (strcmp(key, s_active_page_key) == 0) {
    ++s_replace_on_screen_count;
  }
  apply();
}

static int s_camera_register_count = 0;

int bench_camera_register_count() {
  return s_camera_register_count;
}

void page_manager_register_camera_pages(const PageDescriptor *pages, size_t page_count) {
  (void)pages;
  (void)page_count;
  ++s_camera_register_count;
}

extern "C" {

static int s_subscribe_count = 0;
static int s_unsubscribe_count = 0;
static int s_defer_depth = 0;
// Counts every nt4_name_at() call -- i.e. every topic the discovery scan
// actually looked at. A test can snapshot this around a batch of polls to
// directly observe the scan running (many calls/poll) vs being skipped
// (zero calls/poll), rather than inferring it from behavior.
static unsigned long long s_name_at_calls = 0;
static unsigned int s_string_array_count_ref_calls = 0;
static unsigned int s_string_array_element_ref_calls = 0;

int bench_subscribe_count(void) {
  return s_subscribe_count;
}
int bench_unsubscribe_count(void) {
  return s_unsubscribe_count;
}
unsigned long long bench_name_at_calls(void) {
  return s_name_at_calls;
}
void fake_nt4_reset_string_array_read_counters(void) {
  s_string_array_count_ref_calls = 0;
  s_string_array_element_ref_calls = 0;
}
unsigned int fake_nt4_string_array_count_ref_calls(void) {
  return s_string_array_count_ref_calls;
}
unsigned int fake_nt4_string_array_element_ref_calls(void) {
  return s_string_array_element_ref_calls;
}

void nt4_start(const char *server_ip, uint16_t port, const char *client_name) {
  (void)server_ip;
  (void)port;
  (void)client_name;
}

void nt4_poll(void) {}
void nt4_forget_unannounced(const char *name) {
  nt4_topics_drop_unannounced(name);
}

// Test-controllable, like fake_networktables_ws.c's fake_nt4_set_status()/
// fake_nt4_set_active_page() -- lets test_camera_pages.cpp exercise
// camera_pages.cpp's preferred-host URL selection (see
// camera_discovery_pick_stream_url()'s own comment) without a real NT4
// connection. Empty by default, matching "no preference" (falls back to
// the first mjpg: entry).
static char s_server_ip[32] = "";

void fake_nt4_set_server_ip(const char *ip) {
  snprintf(s_server_ip, sizeof(s_server_ip), "%s", ip);
}

const char *nt4_server_ip(void) {
  return s_server_ip;
}

void nt4_set_active_page(const char *key) {
  (void)key;
}

uint32_t nt4_publish_bool_start(const char *topic) {
  (void)topic;
  return 1;
}
bool nt4_publish_bool_set(uint32_t pubuid, bool value) {
  (void)pubuid;
  (void)value;
  return true;
}
void nt4_publish_bool_stop(uint32_t pubuid) {
  (void)pubuid;
}
uint32_t nt4_publish_string_start(const char *topic) {
  (void)topic;
  return 2;
}
bool nt4_publish_string_set(uint32_t pubuid, const char *value) {
  (void)pubuid;
  (void)value;
  return false;
}
void nt4_publish_string_stop(uint32_t pubuid) {
  (void)pubuid;
}
uint32_t nt4_publish_double_start(const char *topic) {
  (void)topic;
  return 3;
}
bool nt4_publish_double_set(uint32_t pubuid, double value) {
  (void)pubuid;
  (void)value;
  return false;
}
void nt4_publish_double_stop(uint32_t pubuid) {
  (void)pubuid;
}

const char *nt4_status(void) {
  return "Connected";
}

static bool s_connected = true;

void fake_nt4_set_connected(bool connected) {
  s_connected = connected;
}

bool nt4_is_connected(void) {
  return s_connected;
}

static int s_status_topic_changes[NT4_STATUS_TOPIC_COUNT] = {};

void nt4_status_topic_changed(nt4_status_topic_t topic) {
  ++s_status_topic_changes[topic];
}

int fake_status_topic_changes(nt4_status_topic_t topic) {
  return s_status_topic_changes[topic];
}

const char *nt4_diagnostics(void) {
  return "bench";
}

// Backed by the REAL nt4/nt4_subscriptions.c set (refcounting and the
// NT4_MAX_SUBSCRIPTIONS cap included), same as the transport, so a test
// can model the actual slot budget: a subscribe that the real set would
// reject is rejected here too.
static int s_subscribe_rejected_count = 0;

int bench_subscribe_rejected_count(void) {
  return s_subscribe_rejected_count;
}

// True if topic is currently in the real subscription set -- lets a test
// play "server" and announce only what some subscription covers, the way a
// real NT4 server does.
bool fake_is_subscribed(const char *topic) {
  return nt4_subscriptions_contains(topic);
}

bool nt4_subscribe(const char *topic) {
  if (!nt4_subscriptions_add(topic)) {
    ++s_subscribe_rejected_count;
    return false;
  }
  ++s_subscribe_count;
  return true;
}

bool nt4_subscribe_permanent(const char *topic) {
  if (!nt4_subscriptions_add_permanent(topic)) {
    ++s_subscribe_rejected_count;
    return false;
  }
  ++s_subscribe_count;
  return true;
}

void nt4_unsubscribe(const char *topic) {
  nt4_subscriptions_remove(topic);
  ++s_unsubscribe_count;
}

void nt4_subscribe_defer_begin(void) {
  ++s_defer_depth;
}
void nt4_subscribe_defer_end(void) {
  --s_defer_depth;
}

// Every read delegates straight to the real topic table -- this is the
// whole point: the benchmark measures the real scan/lookup cost.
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
bool nt4_get_string_ref(nt4_topic_ref_t *ref, const char *name, char *out, size_t out_size) {
  return nt4_topics_get_string_ref(ref, name, out, out_size);
}
bool nt4_get_raw(const char *name, uint8_t *out, size_t out_size, size_t *out_len) {
  return nt4_topics_get_raw(name, out, out_size, out_len);
}
bool nt4_has_value(const char *name) {
  return nt4_topics_has_value(name);
}
bool nt4_get_updated_ms(const char *name, uint32_t *out_updated_ms) {
  return nt4_topics_get_updated_ms(name, out_updated_ms);
}
bool nt4_get_source_timestamp_us(const char *name, uint64_t *out_us) {
  return nt4_topics_get_source_timestamp_us(name, out_us);
}
size_t nt4_topic_count(void) {
  return nt4_topics_count();
}
uint32_t nt4_revision(void) {
  return nt4_topics_revision();
}
const char *nt4_name_at(size_t index) {
  ++s_name_at_calls;
  return nt4_topics_name_at(index);
}
bool nt4_get_announced_type(const char *name, char *out, size_t out_size) {
  return nt4_topics_get_announced_type(name, out, out_size);
}
bool nt4_get_string_array_count(const char *name, size_t *out_count) {
  return nt4_topics_get_string_array_count(name, out_count);
}

uint32_t nt4_value_generation_ref(nt4_topic_ref_t *ref, const char *name) {
  return nt4_topics_generation_ref(ref, name);
}

bool nt4_get_string_array_count_ref(nt4_topic_ref_t *ref, const char *name, size_t *out_count) {
  ++s_string_array_count_ref_calls;
  return nt4_topics_get_string_array_count_ref(ref, name, out_count);
}

bool nt4_get_string_array_element(const char *name, size_t index, char *out, size_t out_size) {
  return nt4_topics_get_string_array_element(name, index, out, out_size);
}

bool nt4_get_string_array_element_ref(nt4_topic_ref_t *ref, const char *name, size_t index,
                                      char *out, size_t out_size) {
  ++s_string_array_element_ref_calls;
  return nt4_topics_get_string_array_element_ref(ref, name, index, out, out_size);
}
}  // extern "C"
