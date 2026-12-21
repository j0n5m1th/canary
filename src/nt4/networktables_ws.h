#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nt4/nt4_topic_names.h"          // the /Canary/ topic names
#include "nt4/nt4_topics.h"               // nt4_topic_ref_t
#include "nt4/nt4_transport_lifecycle.h"  // nt4_state_t

// The publish surface (the publish limits and the dynamic publishers) lives in
// nt4/nt4_publish.h; the board's own topics (nt4_status_topic_t) in nt4/nt4_status_topics.h.

#ifdef __cplusplus
extern "C" {
#endif

void nt4_start(const char *server_ip, uint16_t port, const char *client_name);
void nt4_poll(void);

// Publishes `key` as the new value of NT4_ACTIVE_PAGE_TOPIC -- the same
// publisher this client declares for itself on connect (see
// networktables_ws.c), just written to on demand instead of only once at
// connect-time. A no-op while not connected. Used by src/input/gesture_router.cpp to let
// a local swipe gesture drive page_manager's existing NT4-driven
// switching path (see pages/page_manager.h), and by the Alert Count card's tap in
// pages/page_manager.cpp, rather than either introducing a second, competing one.
void nt4_set_active_page(const char *key);

const char *nt4_status(void);
// The transport phase itself, for code that branches on it (the "Connecting" splash's
// producer). The nt4_status() spelling ("Waiting HTTP", "Retrying", ...) is for display
// and diagnostics only: compare these enumerators, never the string.
nt4_state_t nt4_state(void);
// nt4_status() is "Connected": the WebSocket session is open. For per-poll
// checks, instead of comparing the status string every time.
bool nt4_is_connected(void);

// The NT4 server address nt4_start() was last armed with (dotted quad, "" before
// that). Also where a robot program's own CameraServer stream is served from.
const char *nt4_server_ip(void);
// How many TCP connection attempts nt4_poll() has begun since a session was last open
// (or since boot): the "Connecting" splash's attempt counter. Reset to 0 when a session
// opens, so a re-connect after a drop counts from 1 again.
uint32_t nt4_connect_attempts(void);
// Which session is open: 0 while none is, otherwise a number that is different for every session
// opened since boot (every time the link comes back, to the same server or another). What the
// Board learned from the Systemcore is stamped with it (network/systemcore_session.h).
uint32_t nt4_session_id(void);
const char *nt4_diagnostics(void);
// Takes / releases one reference to topic in the subscription set (see
// nt4/nt4_subscriptions.h -- refcounted, so independent holders of the
// same topic don't unsubscribe each other). Every successful
// nt4_subscribe() must be balanced by exactly one nt4_unsubscribe(). The
// subscription list only goes back on the wire when the set of distinct
// names actually changes. nt4_subscribe() returns false (taking no
// reference) if topic is invalid or the set is full -- callers that don't
// size their use against NT4_MAX_SUBSCRIPTIONS's budget should check it.
bool nt4_subscribe(const char *topic);
// For a holder that never unsubscribes (the /Canary/ prefix, camera discovery,
// the ControlWord): the name goes in the permanent subscription, sent once per
// connection, so page changes never re-send it (nt4/nt4_subscriptions.h).
bool nt4_subscribe_permanent(const char *topic);
void nt4_unsubscribe(const char *topic);

// Defers the network flush that nt4_subscribe()/nt4_unsubscribe() would
// otherwise send on every single call -- each one rebuilds and re-sends
// the ENTIRE current subscription list, so N calls in a row (e.g.
// page_manager.cpp switching pages, unsubscribing every widget on the
// outgoing page then subscribing every widget on the incoming one) costs
// N full-list sends where one, after all N calls, would do. Calls nest
// (an inner begin/end pair while already deferred just no-ops until the
// outermost end()); the one flush happens on the end() call that brings
// the nesting depth back to zero, only if something was actually added
// or removed while deferred. See page_manager.cpp's switch_to() for the
// motivating case -- this was measured (via debug_log_trace_linef()'s
// main-loop timing) to cost tens of milliseconds per page switch.
void nt4_subscribe_defer_begin(void);
void nt4_subscribe_defer_end(void);
// The read API below (nt4_get_*, nt4_has_value, nt4_value_generation_ref, ...) is the deliberate
// boundary widgets and pages read NT4 values through: each function forwards to the matching
// nt4_topics_* call, and keeping one stable surface here means the topic table (nt4/nt4_topics.h)
// can change without touching the ~80 call sites. Host tests swap this whole header's
// implementation for a fake (tests/fakes/fake_networktables_ws.c), which is why the surface is
// one place. New readers use these names; nt4_topics_* is the table's own API, for the transport.
bool nt4_get_bool(const char *name, bool *value);
bool nt4_get_double(const char *name, double *value);
bool nt4_get_int(const char *name, int64_t *value);
bool nt4_get_string(const char *name, char *out, size_t out_size);
// For a topic read on every poll: same as the by-name getters, but through
// a caller-owned cached reference -- see nt4_topic_ref_t (nt4/nt4_topics.h).
bool nt4_get_bool_ref(nt4_topic_ref_t *ref, const char *name, bool *value);
bool nt4_get_double_ref(nt4_topic_ref_t *ref, const char *name, double *value);
bool nt4_get_int_ref(nt4_topic_ref_t *ref, const char *name, int64_t *value);
bool nt4_get_string_ref(nt4_topic_ref_t *ref, const char *name, char *out, size_t out_size);
bool nt4_get_raw(const char *name, uint8_t *out, size_t out_size, size_t *out_len);
// Fetches a topic's raw stored bytes -- the encoded record of a struct-typed value (a swerve
// Pose2d, the ControlWord) that the typed getters above deliberately don't decode. ref: one
// caller-owned, zero-initialized nt4_topic_ref_t per topic, so repeat reads of an unchanged
// topic skip the hash lookup; name: must be the same topic on every call -- the ref re-resolves
// by it when the table changes; out: receives the bytes, NOT NUL-terminated (it is msgpack, not
// text); out_size: out's capacity -- a stored value that doesn't fit fails with nothing written,
// never truncated; out_len: on success, the number of bytes copied. Fails for an unknown topic,
// no value yet, or a non-raw stored type (see nt4_topics_get_raw_ref, nt4/nt4_topics.h).
bool nt4_get_raw_ref(nt4_topic_ref_t *ref, const char *name, uint8_t *out, size_t out_size,
                     size_t *out_len);
// Forwards to nt4_topics_generation_ref(): changes whenever name's value is
// stored, 0 while there's none. See nt4/nt4_topics.h.
uint32_t nt4_value_generation_ref(nt4_topic_ref_t *ref, const char *name);
bool nt4_get_string_array_count_ref(nt4_topic_ref_t *ref, const char *name, size_t *out_count);
bool nt4_get_string_array_element_ref(nt4_topic_ref_t *ref, const char *name, size_t index,
                                      char *out, size_t out_size);
// A string[] on a topic named "<something>/options" (a Selectable's option
// list) is stored whole -- up to NT4_OPTION_LIST_MAX_ELEMENTS elements of at
// most NT4_OPTION_LIST_MAX_ELEMENT_LEN bytes, read through the string_array
// getters above; any other element is dropped (trace-logged) -- see
// NT4_OPTION_LIST_* in nt4/nt4_topics.h. Every other string[] keeps only its
// "mjpg:" elements.

// Thin forwarder to nt4_topics_has_value(): one name-index probe plus the slot's valid bit --
// already O(1) by name, so no _ref twin. Its only caller is NT4BooleanBox::has_data()'s readiness
// query (nt4_widgets/nt4_boolean_box.cpp) -- never from poll(); if something starts asking every
// poll it should gate on nt4_value_generation_ref() first, and would want the _ref twin then.
bool nt4_has_value(const char *name);

// Forwards to nt4_topics_get_updated_ms() -- see that function's doc
// comment (nt4/nt4_topics.h) for what this reports and how to disable
// it (NT4_TOPIC_AGE_TRACKING).
bool nt4_get_updated_ms(const char *name, uint32_t *out_updated_ms);

// Forwards to nt4_topics_get_source_timestamp_us() -- see that
// function's doc comment (nt4/nt4_topics.h) for the clock domain this
// is in (the original publisher's, not this board's) and how it's
// meant to be used.
bool nt4_get_source_timestamp_us(const char *name, uint64_t *out_us);

// Enumeration, for a caller (e.g. camera/camera_pages.cpp) that needs to discover topics under a
// name prefix rather than fetch one known name: pair nt4_revision() with nt4_name_at() over index
// 0..nt4_topic_count(), and skip the whole scan while nt4_revision() is unchanged (it moves only
// when a new topic or type appears -- see nt4_topics_revision(), nt4/nt4_topics.h).
size_t nt4_topic_count(void);
uint32_t nt4_revision(void);

// Hands back a pointer into the topic table's OWN storage for the name at index (NULL if out of
// range) -- valid only until a topic is unannounced (which moves the last topic into the freed
// slot) or the table is reset (nt4_topics_name_at, nt4/nt4_topics.h), so read it within the
// current scan and COPY it if you keep it past the call. Both firmware callers do exactly that.
const char *nt4_name_at(size_t index);

// Copies the topic's announced NT4 type string (e.g. "double", "struct:Pose2d") into out, as soon
// as it's announced -- before any value -- see nt4_topics_get_announced_type (nt4/nt4_topics.h).
// No _ref twin on purpose: this is announce-time metadata a caller reads when it first wires up a
// topic, not in a ~30k/s poll() path, so the by-name hash probe is the right cost. Add a _ref
// variant only when a hot reader actually appears -- none does today.
bool nt4_get_announced_type(const char *name, char *out, size_t out_size);

// A "string[]"-valued topic's element count / one element by index --
// forwards to nt4_topics_get_string_array_count()/_element() (see
// nt4/nt4_topics.h). Used by camera/camera_pages.cpp to read WPILib
// CameraServer's "/CameraPublisher/<name>/streams".
bool nt4_get_string_array_count(const char *name, size_t *out_count);
bool nt4_get_string_array_element(const char *name, size_t index, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
