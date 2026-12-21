#pragma once

// Test-only control surface for fake_networktables_ws.c -- a minimal
// stand-in implementation of every function networktables_ws.h declares,
// so page_manager.cpp and the NT4-aware widgets it constructs (which all
// call straight into the real networktables_ws.h API) can be linked and
// run on the host without a real lwIP/NT4 connection. Never linked into
// the firmware itself.

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Controls what nt4_status() returns -- drives page_manager_poll()'s
// connect/disconnect page-switching logic exactly the way a real NT4
// connection state change would. Defaults to "Idle".
void fake_nt4_set_status(const char *status);

// Controls what nt4_get_string(NT4_ACTIVE_PAGE_TOPIC, ...) returns --
// drives which page page_manager_poll() switches to while "connected".
// Defaults to unset (nt4_get_string() returns false, no value).
void fake_nt4_set_active_page(const char *key);

// While nonzero, nt4_set_active_page() fails like a refused send: the value is not mirrored locally.
void fake_nt4_set_active_page_send_fails(int fails);

// Sets the one numeric topic exposed by this fake. Either representation
// can be enabled independently to exercise double-first fallback behavior.
void fake_nt4_set_numeric_values(const char *topic, bool has_double, double as_double, bool has_int,
                                 int64_t as_int);
void fake_nt4_clear_numeric_values(void);

// Sets the one raw (struct) value this fake serves for nt4_get_raw() under
// `topic` (e.g. the ControlWord). Cleared by default.
void fake_nt4_set_raw(const char *topic, const uint8_t *data, size_t length);
void fake_nt4_clear_raw(void);
// How many times nt4_get_raw_ref() has been called (a poll's read of a topic by reference).
unsigned fake_nt4_raw_ref_read_count(void);

// Sample values by topic name (up to 16), for tools that want a page to look populated: the web
// page builder's preview sets one per widget. nt4_get_double()/bool()/raw() fall back to them for a
// topic the one-topic slots above do not hold, and the topic's value generation is then 1. Empty by
// default; fake_nt4_clear_samples() empties it. (Strings and string[] topics: fake_nt4_set_string().)
void fake_nt4_set_sample_double(const char *topic, double value);
void fake_nt4_set_sample_bool(const char *topic, bool value);
void fake_nt4_set_sample_raw(const char *topic, const uint8_t *data, size_t length);
void fake_nt4_clear_samples(void);

// Distinct topic names currently in the (real, refcounted) subscription
// set that this fake's nt4_subscribe()/nt4_unsubscribe() drive.
size_t fake_nt4_subscription_count(void);

// Sets the one boolean topic this fake serves, as a robot update would: nt4_get_bool*() returns it
// and nt4_value_generation_ref() for that topic moves. Cleared by default.
void fake_nt4_set_bool(const char *topic, bool value);
void fake_nt4_clear_bool(void);

// How many boolean values the code under test has published (a command button's toggle), and the last.
unsigned fake_nt4_bool_publish_count(void);
bool fake_nt4_last_bool_published(void);
void fake_nt4_reset_bool_publishes(void);

// Double publishers (nt4_publish_double_*, the number slider): a pool of 8 like the real one that
// records what was published. A set while the status is not "Connected" is refused (false) and not
// counted. fake_nt4_set_double_publisher_pool_full(true) makes the next starts return NT4_INVALID_PUBUID.
void fake_nt4_set_double_publisher_pool_full(bool full);
unsigned fake_nt4_double_publish_count(void);
double fake_nt4_last_double_published(void);
const char *fake_nt4_last_double_published_topic(void);
unsigned fake_nt4_double_publisher_live_count(void);
unsigned fake_nt4_double_publisher_start_count(void);
unsigned fake_nt4_double_publisher_stop_count(void);
void fake_nt4_reset_double_publishes(void);

// String publishers (nt4_publish_string_*): the fake keeps a pool of 8 like the real one and records
// what was published. A set while the status is not "Connected" is refused (false) and not counted.
// fake_nt4_set_string_publisher_pool_full(true) makes the next starts return NT4_INVALID_PUBUID.
void fake_nt4_set_string_publisher_pool_full(bool full);
unsigned fake_nt4_string_publish_count(void);
const char *fake_nt4_last_string_published(void);
const char *fake_nt4_last_string_published_topic(void);
unsigned fake_nt4_string_publisher_live_count(void);
unsigned fake_nt4_string_publisher_start_count(void);
unsigned fake_nt4_string_publisher_stop_count(void);
void fake_nt4_reset_string_publishes(void);

// Settable string topics (up to 8: a Selectable's selected/value and default) and string[] topics
// (up to 4: its options). Every set moves that topic's value generation, like a robot update;
// clear_* makes it valueless (generation 0). Reset everything with fake_nt4_clear_all_strings().
void fake_nt4_set_string(const char *topic, const char *value);
void fake_nt4_clear_string(const char *topic);
void fake_nt4_set_string_array(const char *topic, const char *const *items, size_t count);
void fake_nt4_clear_string_array(const char *topic);
void fake_nt4_clear_all_strings(void);

#ifdef __cplusplus
}
#endif
