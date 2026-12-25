// The publish surface of the NT4 client: the dynamic publishers for the widgets that write
// back. Included only by writers -- networktables_ws.c implements them, the host fakes stub them.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// The longest string value the board publishes (a debug log line, the page
// status). Longer values are refused, never cut.
#define NT4_STRING_PUBLISH_MAX 600
// The longest encoded value of any record the board publishes (a string, or the
// page key list). The record's frame is built on the stack, so this bounds the
// publish path's stack use.
#define NT4_PUBLISH_VALUE_MAX 640

// Returned by nt4_publish_bool_start() when its pool is full or topic
// doesn't fit -- not a valid pubuid for nt4_publish_bool_set()/
// nt4_publish_bool_stop(), both of which silently no-op if passed it.
#define NT4_INVALID_PUBUID 0xFFFFFFFFu

// The dynamic publisher pool (bool, double and string): one per publishing widget of the page on
// screen (PAGE_MAX_WIDGETS), and two for a log save's turn signals (log_store/log_turn.h);
// page_loader.cpp static_asserts it.
#define NT4_DYNAMIC_PUBLISHER_MAX 11

#ifdef __cplusplus
extern "C" {
#endif

// Declares topic as a boolean-typed publisher this client owns, for a
// widget whose target topic is only known at runtime (e.g. a custom-page
// Command Tunable Button's "<basePath>/running" topic -- see
// nt4_widgets/nt4_command_button.h) rather than a fixed, compile-time one
// like NT4_ACTIVE_PAGE_TOPIC (canary_nt4/nt4_topic_names.h). Up to NT4_DYNAMIC_PUBLISHER_MAX
// of these can be live at once -- sized to
// PAGE_MAX_WIDGETS (page.h) since page_manager always deletes the
// previous page's widgets before constructing the next page's, so at most
// one page's worth of these is ever needed simultaneously. Returns a
// pubuid handle for nt4_publish_bool_set()/nt4_publish_bool_stop(), or
// NT4_INVALID_PUBUID if the pool is full or topic doesn't fit
// NT4_TOPIC_NAME_MAX. Like every publisher in this file, the actual
// "publish" wire declaration is a no-op while not connected and is
// automatically re-sent on every fresh connection for as long as the
// caller hasn't called nt4_publish_bool_stop() -- a publisher declaration
// doesn't survive a reconnect any more than a subscription does.
uint32_t nt4_publish_bool_start(const char *topic);

// Sends value on the publisher pubuid (from nt4_publish_bool_start()). Returns
// true only if the frame was handed to the transport; a no-op returning false
// while not connected, before the publisher's declaration has gone out, or when pubuid doesn't name a
// currently-live publisher -- the same contract as the string and double setters.
bool nt4_publish_bool_set(uint32_t pubuid, bool value);

// Releases pubuid: sends an "unpublish" wire message (if connected) and
// frees its pool slot for reuse by a future nt4_publish_bool_start() call
// (e.g. the same widget slot re-materializing on another page). Every
// nt4_publish_bool_start() caller must call this on teardown -- otherwise
// a freed pubuid integer could get silently reassigned to an unrelated
// topic while the server still associates the old topic name with it.
void nt4_publish_bool_stop(uint32_t pubuid);

// Asks the server, once a session, to announce every Board's topics under /Canary/Devices/ without
// their values (canary_nt4/nt4_peers.h reads the names). False while it could not be asked: not
// connected, or the send did not fit; ask again.
bool nt4_watch_devices(void);

// A lone Board's plain topics (canary_nt4/nt4_solo.h): /Canary/Status/* beside its own, and
// /Canary/ActivePage for its swipes. Off again withdraws them. A new session starts with them off.
void nt4_set_plain_topics(bool on);

// String twin of nt4_publish_bool_start/_set/_stop, sharing the same bounded
// pool (NT4_DYNAMIC_PUBLISHER_MAX slots and pubuid range) with it. Declares
// topic as a "string" publisher with the property {"retained":true} (as
// Elastic and Glass do for a Selectable's "selected/tune"), re-declared on
// every reconnect while live. Returns NT4_INVALID_PUBUID if the pool is full
// or topic is NULL / does not fit NT4_TOPIC_NAME_MAX. The pubuid must go
// back through nt4_publish_string_stop() (not the bool one: a mismatched
// stop/set is ignored, so a bool pubuid can never free or write a string
// slot).
uint32_t nt4_publish_string_start(const char *topic);

// Sends value (clock-synced timestamp, never 0 -- see current_timestamp_us()
// in networktables_ws.c) on the string publisher pubuid. Returns true only
// if the frame was handed to the transport: false (and nothing sent) while
// not connected, before the
// publisher's declaration has gone out, for an invalid / non-string / dead
// pubuid, a NULL value, or a value longer than NT4_STRING_PUBLISH_MAX --
// refused, never cut, and the encoded value must also fit the frame budget
// NT4_PUBLISH_VALUE_MAX (both defined above).
bool nt4_publish_string_set(uint32_t pubuid, const char *value);

// Unpublishes pubuid and frees its pool slot. Ignored for a non-string or
// dead pubuid. Every nt4_publish_string_start() caller must call it.
void nt4_publish_string_stop(uint32_t pubuid);

// Double twin of nt4_publish_bool_start/_set/_stop (the number slider's write-back),
// sharing the same bounded pool. Declares topic as a "double" publisher, re-declared
// on every reconnect while live. Returns NT4_INVALID_PUBUID if the pool is full or
// topic is NULL / does not fit NT4_TOPIC_NAME_MAX. The pubuid must go back through
// nt4_publish_double_stop() (a mismatched set/stop is ignored).
uint32_t nt4_publish_double_start(const char *topic);

// Sends value (clock-synced timestamp, never 0) on the double publisher pubuid.
// Returns true only if the frame was handed to the transport: false (nothing sent)
// while not connected, before the publisher's declaration has gone out, or for an invalid / non-double / dead pubuid.
bool nt4_publish_double_set(uint32_t pubuid, double value);

// Unpublishes pubuid and frees its pool slot. Ignored for a non-double or dead pubuid.
// Every nt4_publish_double_start() caller must call it.
void nt4_publish_double_stop(uint32_t pubuid);

// Deliberately no int twin of the three publishers above: the pool's only holders are widget
// write-backs, and the widget kinds that write speak exactly these types -- command buttons and
// toggle switches write bool, the number slider writes double, a Selectable writes its selected
// string -- while everything the board itself publishes is string or string[]
// (nt4_status_topic_value in canary_nt4/nt4_status_topics.h). No widget kind or status topic writes
// an
// int64 value, so the pool has no int type; add start/set/stop twins on the same pattern the
// day one needs to.

#ifdef __cplusplus
}
#endif
