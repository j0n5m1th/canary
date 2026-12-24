#pragma once

// The NT4 topic table: server-assigned topic id <-> name mapping, plus the
// last known typed value for each topic. This is the client's local
// "database" -- populated by announce messages and binary value frames,
// read by the public nt4_get_*() getters. A fixed-capacity array, sized
// for a handful of subscribed topics on a memory-constrained target.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Tracks per-topic receipt and NT4 source timestamps for diagnosing display
// lag (see nt4_topics_get_updated_ms() and
// nt4_topics_get_source_timestamp_us() below). It is diagnostic-only and
// costs about 3.3 KB of firmware RAM plus work on each received value, so
// normal firmware builds disable it; enable it with
// -DCANARY_NT4_TOPIC_AGE_TRACKING=ON in the top-level CMake configure.
// When disabled, its per-topic storage and update work are compiled out,
// the getters return false, and the source-timestamp setter is a no-op.
#ifndef NT4_TOPIC_AGE_TRACKING
#define NT4_TOPIC_AGE_TRACKING 0
#endif

// Every topic the board is subscribed to takes a slot: the /Canary/ inputs
// (ActivePage, AccentColor, RenderOrientation, BootselMode and the board's own
// /Canary/Devices/<id>/ topics -- page definitions never do, the page loader claims
// them through nt4_router.h), the ControlWord, every /CameraPublisher/<name>/*
// topic (about 5 per camera), and the topics of the page on screen
// (prefix-matched, so a page topic's children count too). Measured on a
// Systemcore with one Limelight and on a WPILib sim with 156 topics: 17 to 23
// in use. 128 leaves room for a busy page, several cameras and a robot's
// /Canary/ neighbors; each slot costs ~256 bytes (NT4_TOPIC_NAME_MAX +
// NT4_TOPIC_TYPE_MAX + NT4_STRING_VALUE_MAX + bookkeeping). A full table
// drops the announce (X in the diagnostics line) until a reconnect.
#define NT4_MAX_TOPICS 128
// 68, not 64: PhotonVision's default camera topic,
// "/CameraPublisher/photonvision_Port_1181_Input_MJPEG_Server/streams", is 66
// characters, and a name that does not fit fails its whole announce.
#define NT4_TOPIC_NAME_MAX 68
// Must comfortably fit "struct:<TypeName>" for any WPILib struct type,
// not just short built-in types like "boolean"/"int"/"string" -- 16 was
// too small (silently dropped "struct:ControlWord", 18 chars, causing
// its announce's type field to fail to parse, which failed the whole
// announce object: the topic was never registered at all, so every
// value update for it landed in nt4_binary_frame_stats_t::
// unknown_topic_ids forever, indistinguishable from a genuine unknown
// topic).
#define NT4_TOPIC_TYPE_MAX 32
#define NT4_STRING_VALUE_MAX 128

// Matches the NT4 MessagePack type tags used on the wire.
typedef enum {
  NT4_VALUE_BOOLEAN = 0,
  NT4_VALUE_DOUBLE = 1,
  NT4_VALUE_INT = 2,
  NT4_VALUE_STRING = 4,
  NT4_VALUE_RAW = 5,            // Arbitrary binary, e.g. a WPILib struct-encoded
                                // value (announced "type" string like
                                // "struct:Pose2d") -- callers that know a specific
                                // struct's byte layout decode it themselves via
                                // nt4_topics_get_raw().
  NT4_VALUE_STRING_ARRAY = 20,  // NT4.1's "string[]" tag -- confirmed
                                // against a real pyntcore server
                                // publishing WPILib CameraServer's
                                // "/CameraPublisher/<name>/streams".
} nt4_value_type_t;

// Bounds on nt4_topics_set_string_array() -- sized against a REAL captured
// "/CameraPublisher/<name>/streams" value from a live Systemcore (2
// Limelight cameras, not a synthetic guess): 8 elements (one per transport
// x network-interface combination -- "whep:"/"mjpg:" x usb0/usb1/usb2/
// wlan0), ~254 packed bytes: a multi-homed device like a Systemcore
// genuinely offers this many. NT4_STRING_ARRAY_VALUE_MAX/_MAX_ELEMENTS leave roughly 2x headroom
// over that real sample.
//
// This is NOT the same storage as raw/string values (NT4_STRING_VALUE_MAX,
// 128 bytes): a value this size wouldn't fit there, and unlike raw/string
// topics (which every one of NT4_MAX_TOPICS -- 256 -- could plausibly need
// at once), string[] is a rare wire type only camera discovery uses today,
// so blanket-sizing every topic slot for it (256 x even 384 bytes = 96 KB)
// would be a wildly disproportionate memory cost. Instead, a small side
// pool (NT4_STRING_ARRAY_POOL_SIZE topics at once) holds string[] values
// separately; a topic's slot only references one by index.
//
// NT4_STRING_ARRAY_VALUE_MAX (384) keeps ~50% headroom over that real
// 254-byte sample rather than the 512 first tried here, which -- found
// flashing an actual board -- pushed the AMOLED164 target's static RAM
// past its limit (`.heap`/`.stack1_dummy` overlap at link time). A camera's
// "modes" array (also string[], under the same subscribed /CameraPublisher
// prefix) is emptied by the retention policy below and, being empty, takes no
// pool entry, so each camera costs one entry (its "streams"); see
// NT4_STRING_ARRAY_SMALL_SLOTS / _LARGE_SLOTS below for the pool's two entry sizes.
//
// RETENTION POLICY (the decoder, nt4_binary_frame.c, applies it before the
// limits above): a newer Systemcore publishes 18 elements (9 "whep:" + 9
// "mjpg:", ~600 packed bytes) -- far over the limits, and the camera widget
// can only play MJPEG anyway. So while decoding, only elements starting with
// NT4_STRING_ARRAY_KEEP_PREFIX ("mjpg:", case-sensitive) are stored; "whep:"
// entries, "modes" strings etc. are consumed and discarded (a "modes" array
// is therefore stored empty; nothing reads it). The real 9 mjpg entries pack
// to ~260 bytes and fit. If even the kept entries exceed the limits, the
// FIRST ones that fit are stored and the rest dropped (the value is never
// rejected and the frame never aborted). Truncation can in principle lose
// the entry matching the board's own address, but then the page falls back to
// the first mjpg entry, which beats having no camera at all.
#define NT4_STRING_ARRAY_KEEP_PREFIX "mjpg:"
#define NT4_STRING_ARRAY_MAX_ELEMENTS 16
#define NT4_STRING_ARRAY_VALUE_MAX 384
// The pool has two entry classes (each sized for what its users need, not all for
// the worst case of either): NT4_STRING_ARRAY_LARGE_SLOTS entries of
// NT4_STRING_ARRAY_ENTRY_MAX (512) bytes -- one per Selectable on a page,
// four by layout -- and NT4_STRING_ARRAY_SMALL_SLOTS entries of
// NT4_STRING_ARRAY_VALUE_MAX (384) bytes for the camera "streams" arrays (the real
// 2-camera sample needed one each) and for NT4_EXCLUDED_PAGES_TOPIC. An array takes the
// first free entry big enough for it, smallest class first, so a camera array only lands in
// a large entry once the small ones are gone. An EMPTY array (a camera "modes" array, which the
// retention policy empties, or a selectable's "options": []) takes no entry at all.
// 4 x 512 + 3 x 384 = 3,200 bytes.
#define NT4_STRING_ARRAY_SMALL_SLOTS 3
#define NT4_STRING_ARRAY_LARGE_SLOTS 4
#define NT4_STRING_ARRAY_POOL_SIZE (NT4_STRING_ARRAY_SMALL_SLOTS + NT4_STRING_ARRAY_LARGE_SLOTS)

// OPTION LISTS (the Selectable's "<base>/options" string[]): a
// string[] whose topic name ends in NT4_OPTION_LIST_NAME_SUFFIX is NOT
// filtered to "mjpg:" elements; every element is kept, subject to these
// limits, which are part of the product contract (docs/nt4-api.md, docs/internals/behavior.md):
//  - at most NT4_OPTION_LIST_MAX_ELEMENTS (16) options; later ones are dropped,
//  - each option at most NT4_OPTION_LIST_MAX_ELEMENT_LEN (31) bytes. A longer
//    one is DROPPED, not truncated: the board must write back the robot's
//    exact string, and a truncated string would select something else.
// Dropped elements are logged on the trace channel by the decoder, never an
// error: an oversize value does not abort the frame. Option lists share the
// string[] pool above; a full-size one (16 x (31 + NUL) = 512 bytes) needs one
// of its large entries. NT4_EXCLUDED_PAGES_TOPIC (nt4_topic_names.h) is kept the
// same way, under the same limits (every built-in page key fits them).
#define NT4_OPTION_LIST_NAME_SUFFIX "/options"
#define NT4_OPTION_LIST_MAX_ELEMENTS 16
#define NT4_OPTION_LIST_MAX_ELEMENT_LEN 31
#define NT4_STRING_ARRAY_ENTRY_MAX \
  (NT4_OPTION_LIST_MAX_ELEMENTS * (NT4_OPTION_LIST_MAX_ELEMENT_LEN + 1))

// Drops all topics and their values. Values survive a WebSocket
// reconnect by design (callers keep reading the last-known value until a
// fresh one arrives) -- this is only for tests and one-time init.
void nt4_topics_reset(void);

// The connection ended: every topic keeps its name, type and value, but no longer has a server id,
// until the next session announces it again. The table survives a reconnect, and the program that
// reconnects can hand an id the old one used to another topic; without this, the old topic would
// absorb that topic's values.
void nt4_topics_forget_ids(void);

// Forgets a topic kept from an earlier session that this one has not announced (the server no
// longer has it). Values are otherwise kept across a reconnect; this is for one that must not
// outlive its publisher. No-op for a topic this session announced, or a local mirror.
void nt4_topics_drop_unannounced(const char *name);

size_t nt4_topics_count(void);

// Announces for new topics dropped because the table was full (NT4_MAX_TOPICS)
// since the last nt4_topics_reset(). Server unannounces free their slot
// (nt4_topics_unannounce()), so a non-zero count means more than
// NT4_MAX_TOPICS topics were live at once and some topic this board was sent
// can never update; surfaced as X<n> in nt4_diagnostics().
uint32_t nt4_topics_dropped_announces(void);

// Bumped every time a NEW (previously-unseen or previously-unannounced) topic
// enters the table, or
// an existing topic is re-announced with a DIFFERENT type (republished as
// another type). A same-type re-announce (e.g. every reconnect) does NOT
// bump it, and neither does any value update or an eviction (an unannounce:
// nothing new can have appeared). A caller that would
// otherwise re-scan the whole table every poll (camera/camera_pages.cpp)
// can remember the last revision it acted on and skip the scan while it's
// unchanged: no topic, and no topic's type, can have appeared since.
uint32_t nt4_topics_revision(void);

// Copies the name of the topic at index (0 <= index < nt4_topics_count())
// into out. Iteration order is insertion order and is only stable between
// announces -- a caller enumerating to find topics under a prefix (e.g.
// camera discovery under "/CameraPublisher/") should re-scan from
// 0 each poll rather than caching indices across calls.
bool nt4_topics_get_name_at(size_t index, char *out, size_t out_size);

// Zero-copy sibling of nt4_topics_get_name_at(): returns a pointer directly
// into the table's own static storage for the topic at index, or NULL if
// index is out of range. The pointer stays valid until the next
// nt4_topics_reset() or nt4_topics_unannounce() (which moves the last topic
// into the freed slot) -- otherwise a slot's name is never reassigned or
// reordered (announces only append, and re-announces match in place), so a
// caller enumerating the whole table in a single pass can read every
// name through this without the per-name strlen+memcpy the copying getter
// pays. Prefer this when the name is only read, never retained past the
// current pass.
const char *nt4_topics_name_at(size_t index);

// Copies the topic's announced "type" string (e.g. "boolean", "double",
// "struct:Pose2d") into out, as received in the server's announce message
// -- available as soon as the topic is announced, before any value is
// ever published. Unlike nt4_topics_readiness(), this doesn't require the
// caller to already know what type to expect; it's how a caller can pick a
// rendering strategy for a topic it's never seen before (e.g. custom-page
// widgets whose value type isn't declared up front).
bool nt4_topics_get_announced_type(const char *name, char *out, size_t out_size);

// Registers a topic announced by the server, matching an existing entry
// by name (server-assigned ids are per-connection and can change across a
// reconnect) or creating a new one if the table isn't full. No-op if the
// table is full and the topic is unseen. Either way, any other entry still
// holding `id` loses it: the server has given it to this topic.
void nt4_topics_announce(uint32_t id, const char *name, const char *type);

// Applies a server "unannounce" ({name, id}): removes the topic whose id AND
// name both match, freeing its slot (and its string[] pool entry) for reuse,
// so a server that creates and deletes topics over time can't fill the table.
// Returns true if a topic was removed. A no-op (false) for an unknown id, a
// name that doesn't match that id's topic (a stale id from before a
// reconnect), and for any topic created by nt4_topics_set_*_local() -- those
// are this board's own, not the server's to delete. By-name lookups then
// report the topic absent (readiness NT4_TOPIC_ABSENT, no value) until it is
// announced again, possibly under a new id and type; values that arrive for
// the dead id count as unknown-topic ids. Every nt4_topic_ref_t is
// invalidated (the table compacts, so slots move) and re-resolves by name on
// next use. A WebSocket reconnect does NOT unannounce: only an explicit
// server message evicts.
bool nt4_topics_unannounce(uint32_t id, const char *name);

// Value setters used when decoding a binary value frame, keyed by the
// server topic id from that frame. Each returns false (and stores
// nothing) if id doesn't match any announced topic.
bool nt4_topics_set_bool(uint32_t id, bool value);
bool nt4_topics_set_double(uint32_t id, double value);
bool nt4_topics_set_int(uint32_t id, int64_t value);
bool nt4_topics_set_string(uint32_t id, const char *value, size_t value_len);

// Immediately caches value as name's current value, looked up/created by
// name rather than a server-assigned id -- for a client that both
// publishes AND subscribes to the same topic (e.g. networktables_ws.c's
// NT4_ACTIVE_PAGE_TOPIC). Confirmed against a real ntcore server: nothing
// guarantees a client's own published value gets echoed back to that same
// client's subscription (an external client sees it fine; this client's
// own nt4_topics_get_string() never did, since it never received an
// announce -- let alone a value -- for a topic whose only "subscriber
// activity" the server saw was its own publisher). Without this, a
// self-published-and-subscribed topic can update on the server forever
// while this client keeps reading its own stale (or entirely absent)
// local copy. type is only used if this creates a new entry (so
// nt4_topics_get_announced_type() also works before any real announce
// ever arrives, if one ever does); an existing entry's id/type are left
// alone -- only the value changes. No-op if the table is full and name is
// unseen, or if value is too long for this table's per-topic storage.
void nt4_topics_set_string_local(const char *name, const char *type, const char *value);

// Same "self-published, key by name" pattern as nt4_topics_set_string_local()
// above, for a double value, so a widget that reads through the normal by-name
// getters (e.g. NT4VoltageView) could display a value that did not come from
// this board's own NT4 connection. Test-only today: no src/ code calls it.
// No-op if the table is full and name is unseen.
void nt4_topics_set_double_local(const char *name, double value);

// Same pattern again for a boolean, so the existing NT4BooleanBox can draw a
// synthetic local flag. Test-only today: no src/ code calls it.
void nt4_topics_set_bool_local(const char *name, bool value);

// Fails (storing nothing) if value_len exceeds this table's per-topic
// storage capacity (NT4_STRING_VALUE_MAX, shared with the string slot).
// Also hex-dumps the value on the trace debug log channel (UDP only): the
// topic's first value, then at most once per NT4_RAW_DUMP_INTERVAL_MS, with a
// count of the updates in between. The interval is measured with the
// nt4_topics_set_clock() clock; with none set, only the first value is
// dumped. Only the first NT4_RAW_DUMP_TRACKED (8) raw topics are dumped; the
// values of any further ones are stored but never logged.
#ifndef NT4_RAW_DUMP_INTERVAL_MS
#define NT4_RAW_DUMP_INTERVAL_MS 1000u
#endif
// How many raw topics have their dump rate-limit state tracked (see nt4_topics.c).
#ifndef NT4_RAW_DUMP_TRACKED
#define NT4_RAW_DUMP_TRACKED 8
#endif
bool nt4_topics_set_raw(uint32_t id, const uint8_t *value, size_t value_len);

// Stores a decoded "string[]" value: element_count NUL-terminated strings
// packed back-to-back in packed[0..packed_len) -- the layout
// nt4_msgpack_read_string_array_strict() produces. Fails (storing nothing) if
// packed_len exceeds this table's per-topic storage (shared with
// string/raw) or element_count exceeds NT4_STRING_ARRAY_MAX_ELEMENTS.
bool nt4_topics_set_string_array(uint32_t id, const uint8_t *packed, size_t packed_len,
                                 size_t element_count);

// The name of topic id (a pointer into the table, valid until the next
// nt4_topics_reset()/unannounce), or NULL for an unknown id. The binary-frame
// decoder uses it to tell an option list (name ends in
// NT4_OPTION_LIST_NAME_SUFFIX) from any other string[] before decoding.
const char *nt4_topics_name_of_id(uint32_t id);

// Records the NT4 wire timestamp (microseconds, the ORIGINAL publisher's
// own clock -- see nt4_topics_get_source_timestamp_us() below) that
// accompanied the value this same binary-frame record just applied via
// one of the nt4_topics_set_*() calls above. A deliberately separate
// call, not a parameter added to those setters: every value-type record
// in a binary frame carries this same timestamp ahead of its type-
// specific payload (see nt4_binary_frame.c), so recording it once here
// keeps that one shared field out of five otherwise-unrelated (and
// already widely used/tested) setter signatures. Same false-if-unknown-
// id convention as the setters; no-op if NT4_TOPIC_AGE_TRACKING is 0.
bool nt4_topics_set_source_timestamp_us(uint32_t id, uint64_t source_timestamp_us);

// Public getters, keyed by topic name. Each fails if the name is unknown,
// no value has been received yet, or the stored value is a different
// type.
bool nt4_topics_get_bool(const char *name, bool *value);
bool nt4_topics_get_double(const char *name, double *value);
bool nt4_topics_get_int(const char *name, int64_t *value);
bool nt4_topics_get_string(const char *name, char *out, size_t out_size);

// Cached lookup for a caller that reads the same topic on every poll
// (page_manager_poll()'s ActivePage read, bootsel_trigger_poll()). Keep one
// zero-initialized nt4_topic_ref_t per topic and pass the same name every
// time. Once the topic exists, reads through the ref go straight to its
// slot -- no hashing, no string compare; until it exists, the ref only
// looks again after nt4_topics_revision() moves (i.e. after some new topic
// is announced). Reads are otherwise identical to the by-name getters.
// Safe across nt4_topics_reset() and nt4_topics_unannounce() (a ref taken
// before either simply looks again, and never reads another topic's slot).
typedef struct {
  uint32_t epoch;       // table epoch the cached result belongs to
  uint32_t revision;    // nt4_topics_revision() at the last (missed) lookup
  uint16_t slot_plus1;  // cached slot + 1, or 0 if not found
} nt4_topic_ref_t;

bool nt4_topics_get_bool_ref(nt4_topic_ref_t *ref, const char *name, bool *value);
bool nt4_topics_get_double_ref(nt4_topic_ref_t *ref, const char *name, double *value);
bool nt4_topics_get_int_ref(nt4_topic_ref_t *ref, const char *name, int64_t *value);
bool nt4_topics_get_string_ref(nt4_topic_ref_t *ref, const char *name, char *out, size_t out_size);
bool nt4_topics_get_raw_ref(nt4_topic_ref_t *ref, const char *name, uint8_t *out, size_t out_size,
                            size_t *out_len);

// "Has anything new arrived?" for a caller polling a topic far faster than
// it updates (a widget polled every main-loop iteration): a number that
// changes every time the topic's value is stored -- even with an identical
// value -- and 0 while the topic is unknown or has no value. Remember the
// last one seen, and only read the value when it differs. Through a ref,
// so an unchanged topic costs no lookup at all.
uint32_t nt4_topics_generation_ref(nt4_topic_ref_t *ref, const char *name);

// Copies the topic's raw bytes into out (not NUL-terminated) and sets
// *out_len to how many. Fails if out_size is smaller than the stored
// value's length.
bool nt4_topics_get_raw(const char *name, uint8_t *out, size_t out_size, size_t *out_len);

// How many elements name's string[] value holds. Fails if name is
// unknown, has no value, or isn't a NT4_VALUE_STRING_ARRAY.
bool nt4_topics_get_string_array_count(const char *name, size_t *out_count);
bool nt4_topics_get_string_array_count_ref(nt4_topic_ref_t *ref, const char *name,
                                           size_t *out_count);

// Copies element index (0-based, < the count nt4_topics_get_string_array_count()
// reports) of name's string[] value into out, NUL-terminated. Fails the
// same way nt4_topics_get_string() does (name unknown, wrong stored type,
// or the element doesn't fit out_size), plus if index is out of range.
bool nt4_topics_get_string_array_element(const char *name, size_t index, char *out,
                                         size_t out_size);
bool nt4_topics_get_string_array_element_ref(nt4_topic_ref_t *ref, const char *name, size_t index,
                                             char *out, size_t out_size);

bool nt4_topics_has_value(const char *name);

// Registers the one live monotonic-clock source used to stamp each
// topic's "last updated" time (see nt4_topics_get_updated_ms() below) --
// same clock-injection pattern as debug_log_set_clock(), for the same
// reason: this file is also built for host tests, which have no
// to_ms_since_boot() to call directly. NULL (the default, and always
// true in host tests) means every stamp reads 0. Also paces
// nt4_topics_set_raw()'s hex dumps, which is why it's set even when
// NT4_TOPIC_AGE_TRACKING is 0.
typedef uint32_t (*nt4_topics_clock_t)(void);
void nt4_topics_set_clock(nt4_topics_clock_t clock_fn);

// Reports the clock-time (per nt4_topics_set_clock() above) at which
// name's value was last stored, i.e. how "fresh" it currently is.
// Returns false if the topic is unknown, has no value yet, or
// NT4_TOPIC_AGE_TRACKING is 0.
bool nt4_topics_get_updated_ms(const char *name, uint32_t *out_updated_ms);

// Reports the most recent NT4 wire timestamp recorded for name via
// nt4_topics_set_source_timestamp_us() above -- microseconds, in the
// ORIGINAL PUBLISHER's own clock domain (e.g. a robot's FPGA time for
// CTRE swerve telemetry), NOT this board's clock and NOT necessarily
// synchronized with it. Meaningful for comparing *gaps between*
// consecutive values (do the source's own timestamps advance at the
// same pace this board actually receives them?), not for a direct
// absolute comparison against nt4_topics_get_updated_ms() without first
// establishing a clock offset (see NT4SwerveChassis::poll()'s use of
// this for exactly that). Returns false if the topic is unknown, has no
// recorded source timestamp yet, or NT4_TOPIC_AGE_TRACKING is 0.
bool nt4_topics_get_source_timestamp_us(const char *name, uint64_t *out_us);

typedef enum {
  NT4_TOPIC_ABSENT = 0,  // never announced by the server
  NT4_TOPIC_PENDING,     // announced, but no value yet (or a different type)
  NT4_TOPIC_READY,       // announced and holds a value of the expected type
} nt4_topic_readiness_t;

// Used for the compact per-topic readiness summary in nt4_diagnostics().
nt4_topic_readiness_t nt4_topics_readiness(const char *name, nt4_value_type_t expected_type);

#ifdef __cplusplus
}
#endif
