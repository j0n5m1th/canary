#pragma once

// The set of topic names the client wants to subscribe to, and the NT4
// "subscribe" method payload built from it. Kept separate from
// nt4_topics.h: this is what we've asked for, not what the server has
// announced.

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Budget, counted in distinct topic names (a name shared by several
// holders costs one slot -- see nt4_subscriptions_add()):
//   3 permanent: one shared prefix for /Canary/ (covers Pages, BootselMode,
//     ActivePage and the other /Canary/ inputs; see NT4_CANARY_PREFIX_TOPIC
//     in src/nt4/nt4_topic_names.h, subscribed by bootsel_trigger.cpp,
//     page_manager.cpp, accent_color_feed.cpp and render_orientation_feed.cpp), the camera
//     discovery prefix ("/CameraPublisher", src/camera/camera_pages.h), and
//     the robot's ControlWord ("/DriverStation/ControlWord",
//     src/robot_contact/robot_contact.cpp, which the screen policy and the lock read;
//     the FMS page shares this slot);
//   + up to PAGE_MAX_WIDGETS (9, src/pages/page.h) for the page on screen
//     (a custom page can use all 9; the busiest built-in, FMS, uses 2
//     distinct names; a camera page uses 1, its own local mirror topic);
//   + 2 spare.
// A Selectable takes 1 of the page's slots (a prefix subscription to
// "<base>/"), so four selectables fit by layout.
// = 14 (3 + 9 + 2). Raising PAGE_MAX_WIDGETS or adding another permanent subscription
// (e.g. a future SmartDashboard/ Limelight-discovery prefix) needs this raised to match -- otherwise the page on screen
// can fail to subscribe one of its own widgets.
#define NT4_MAX_SUBSCRIPTIONS 14
// The set is sent to the server as two subscriptions, so that a page change
// (which rewrites the page's names) does not also re-send the permanent ones:
// re-sending a subscription makes ntcore send the current value of every topic
// it matches again, and the permanent /Canary/ prefix matches every page
// definition (up to 8 pages, each up to 8 KB) and the board's own topics.
//   NT4_MAIN_SUBUID: the permanent names (nt4_subscriptions_add_permanent()),
//     sent once per connection and again only if that set changes.
//   NT4_PAGE_SUBUID: everything else (the page on screen's widgets).
#define NT4_MAIN_SUBUID 1
#define NT4_PAGE_SUBUID 2

typedef enum {
  NT4_SUBSCRIPTION_PERMANENT = 0,  // sent under NT4_MAIN_SUBUID
  NT4_SUBSCRIPTION_PAGE = 1,       // sent under NT4_PAGE_SUBUID
} nt4_subscription_class_t;
#define NT4_SUBSCRIPTION_NAME_MAX 64
// "[{"method":"subscribe","params":{"topics":[...],"subuid":1,"options":{"prefix":true,"periodic":0.033}}}]"
// plus up to NT4_MAX_SUBSCRIPTIONS quoted names. networktables_ws.c sizes its
// transmit buffer from this (plus WS_CLIENT_FRAME_OVERHEAD_MAX), so a
// payload that builds here always fits in a frame.
#define NT4_SUBSCRIBE_PAYLOAD_MAX 1024

void nt4_subscriptions_reset(void);
// Distinct topic names in the set (not references).
size_t nt4_subscriptions_count(void);

// Adds one reference to topic (deduplicated by exact string match): a
// topic already present just gains a reference and takes no new slot.
// Refcounted rather than a plain set because independent holders
// routinely want the same topic -- the page on screen and a permanent
// subscription, two NT4ControlWordBoolBoxes on one ControlWord topic,
// NT4Pose2d and NT4SwerveChassis both on /DriveState/Pose -- and with a
// plain set the first holder to let go silently unsubscribed everyone
// else. Every successful add() must be balanced by exactly one remove().
// Returns false (adding no reference) if topic is NULL, empty, too long,
// or new while the set is already full.
bool nt4_subscriptions_add(const char *topic);

// Same as nt4_subscriptions_add(), for a holder that never lets go (the
// /Canary/ prefix, camera discovery, the ControlWord): the name moves to the
// permanent class (NT4_MAIN_SUBUID) for as long as it stays in the set, even
// if page holders share it.
bool nt4_subscriptions_add_permanent(const char *topic);

// Whether `cls`'s list of names changed since it was last marked clean: a new
// name, a name's last reference released, or a name promoted to permanent
// (which changes both classes). The caller re-sends that class's subscription
// and then marks it clean; nt4_subscriptions_mark_all_dirty() is for a new
// connection, where everything must be sent once.
bool nt4_subscriptions_dirty(nt4_subscription_class_t cls);
void nt4_subscriptions_mark_clean(nt4_subscription_class_t cls);
void nt4_subscriptions_mark_all_dirty(void);

// Distinct names in one class.
size_t nt4_subscriptions_count_class(nt4_subscription_class_t cls);

// Whether topic (exact name) is in the set, in either class.
bool nt4_subscriptions_contains(const char *topic);

// True if name can be copied into an outgoing NT4 JSON text frame inside
// "..." with no escaping: non-empty, no double quote, backslash or control
// byte (UTF-8 bytes >= 0x80 are fine). Names that fail are rejected, never
// escaped, so a custom page's Topic string cannot inject extra topics or
// control messages. nt4_subscriptions_add() applies it.
bool nt4_topic_name_is_safe(const char *name);

// Drops one reference to topic (exact string match, same as add). Returns
// true only if that was the last reference and the topic has now left the
// set -- i.e. only when what goes on the wire actually changed; false if
// other references remain, or if topic was NULL or not present. The last
// remove() frees the slot for a subsequent add().
bool nt4_subscriptions_remove(const char *topic);

// Builds the NT4 "subscribe" method payload for one class's names, under that
// class's subuid, into out. Returns the payload length, or 0 if the class has
// no names or the payload doesn't fit in out_size.
size_t nt4_subscriptions_build_payload(nt4_subscription_class_t cls, char *out, size_t out_size);

// The subuid a class is sent under (NT4_MAIN_SUBUID / NT4_PAGE_SUBUID).
uint32_t nt4_subscriptions_subuid(nt4_subscription_class_t cls);

// Builds one NT4 "subscribe" message for an arbitrary topic list:
// [{"method":"subscribe","params":{"topics":[...],"subuid":<subuid>,
// "options":<options_json>}}]. options_json is inserted verbatim (e.g.
// "{\"topicsonly\":true}"). Re-sending a subscribe with the same subuid
// replaces that subscription's topic list on the server. Returns the
// payload length, or 0 if count is 0, an argument is NULL, or it doesn't
// fit in out_size.
size_t nt4_subscribe_payload_build(const char *const *topics, size_t count, uint32_t subuid,
                                   const char *options_json, char *out, size_t out_size);

// Builds [{"method":"unsubscribe","params":{"subuid":<subuid>}}] -- the
// NT4 spec's form (a single integer "subuid"; ntcore rejects anything
// else). Returns the payload length, or 0 if it doesn't fit.
size_t nt4_unsubscribe_payload_build(uint32_t subuid, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
