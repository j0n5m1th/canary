#pragma once

// Systemcore alerts as the diagnostics hub publishes them: ordinary NT4 topics on the hub (port 6810),
//
//     /Netcomm/Alerts/<group>/<level>/<id>/active   int     0 = inactive, nonzero = active since then
//     /Netcomm/Alerts/<group>/<level>/<id>/text     string  the alert's text (empty for some vendor alerts)
//
// with <level> 0 HIGH, 1 MEDIUM, 2 LOW (the same numbers as alerts_protocol.h's path message).
//
// Alerts are not read from TCP 1740: that port is the Driver Station's own channel and the Systemcore
// keeps ONE slot for it, so every connection there replaces the real Driver Station's.
// The hub is a normal multi-client NT4 server, so reading it
// cannot disturb a Driver Station.
//
// Pure logic, no lwIP and no clock: the hub client (systemcore_diag_client.cpp) feeds it announces,
// un-announces and decoded values, and it keeps alerts_table.h's table up to date. Host-tested
// (tests/alerts/test_alerts_hub.c).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The prefix the hub client subscribes to, and the subscription's id (distinct from the core and
// on-demand topics' ids, which are their slot + 1).
#define ALERTS_HUB_PREFIX "/Netcomm/Alerts/"
#define ALERTS_HUB_SUBUID 1000

// Forgets which hub topic ids are alert topics (they are only meaningful within one hub connection and
// subscription). Leaves the alerts table alone: what was last known stays on screen until the next
// snapshot has been taken (alerts_table_begin/end_snapshot).
void alerts_hub_reset(void);

// A topic announce from the hub. True if `name` is one of the alert topics above (the topic is then
// remembered by `id`, and its alert is created in the table), false for any other topic.
bool alerts_hub_announce(uint32_t id, const char *name);

// The hub withdrew a topic: if it is an alert topic, the alert is removed from the table.
void alerts_hub_unannounce(uint32_t id);

// Forgets every remembered topic that points at `slot`, for an entry the caller removed from the table itself
// (this board's own package alert): a later un-announce or value for such a topic must not touch whatever alert
// the slot holds next.
void alerts_hub_forget_slot(uint8_t slot);

// Whether `id` is a remembered alert topic (the binary-frame decoder asks before decoding a value).
bool alerts_hub_has_id(uint32_t id);

// The decoded value of an alert topic: the `active` int, or the `text` string (not NUL-terminated).
// A value of the wrong kind for the topic is ignored.
void alerts_hub_set_active(uint32_t id, int64_t value);
void alerts_hub_set_text(uint32_t id, const char *text, size_t len);

// Pure name parsing, exposed for tests: splits a topic name into its group, level and id and says which
// leaf it is. False for anything that is not an alert topic. Group and id are copied bounded and
// NUL-terminated.
typedef enum { ALERTS_HUB_LEAF_ACTIVE = 0, ALERTS_HUB_LEAF_TEXT = 1 } alerts_hub_leaf_t;
bool alerts_hub_parse_name(const char *name, char *group, size_t group_size, int *level, char *id,
                           size_t id_size, alerts_hub_leaf_t *leaf);

#ifdef __cplusplus
}
#endif
