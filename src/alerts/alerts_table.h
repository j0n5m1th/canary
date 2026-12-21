#pragma once

// The current set of known alerts, fed by alerts_hub.h from the Systemcore diagnostics hub's
// /Netcomm/Alerts/ topics (and, for the wire-index functions below, by anything that decodes
// alerts_protocol.h's frames). Platform-independent (no lwIP), the same split
// nt4_topics.h keeps between wire parsing and the resulting state table --
// host-testable, and reusable regardless of what transport feeds it.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Bound on each string field, and how many distinct alerts (by wire index)
// this table tracks at once. The entry count is generously past what a
// robot program plus CTRE's library-internal alerts have been observed to
// register (14 on real hardware).
//
// ALERTS_STR_MAX does NOT clear every observed string, and that is a
// deliberate choice rather than an oversight. Group and id fit easily
// (longest seen: a 44-character vendor id). Alert *text* does not -- one
// real Phoenix alert is 101 characters -- so it truncates, which
// copy_bounded()/strncpy() in alerts_table.c do safely and
// tests/alerts/test_alerts_hub.c pins.
//
// Truncation costs nothing visible: the Alerts page renders one alert per
// row on a 456px-wide panel, so far fewer than 79 characters are legible
// anyway. Raising this to fit the longest text would cost roughly 6KB of
// RAM across the table and the widget's own copy of it -- affordable, but
// buying nothing the operator can actually read.
#define ALERTS_STR_MAX 80
#define ALERTS_MAX_ENTRIES 32

// level: 0=HIGH, 1=MEDIUM, 2=LOW (see alerts_protocol_parse_path()), or
// -1 if a TEXT/ACTIVE message arrived before this entry's PATH message
// ever did (so the group/level/id fields are still unset) -- defensive
// against out-of-order delivery, not something expected in practice given
// every capture so far sent PATH first.
// Alert severity, as it appears in the /Netcomm/Alerts/<group>/<level>/<id> path.
// Entries and parsers keep the level in a plain int (the path's number is
// not validated by the parser); these name the values this project ranks.
enum {
  ALERTS_LEVEL_UNKNOWN = -1,  // no PATH message seen yet, or a level this client does not know
  ALERTS_LEVEL_HIGH = 0,
  ALERTS_LEVEL_MEDIUM = 1,
  ALERTS_LEVEL_LOW = 2,
};

typedef struct {
  char group[ALERTS_STR_MAX];
  char id[ALERTS_STR_MAX];
  char text[ALERTS_STR_MAX];
  int level;
  bool active;
  // Raw value from the entry's last ALERTS_MSG_ACTIVE message: 0 when
  // inactive, otherwise an epoch-ish "became active at" value -- kept
  // alongside `active` (which is just this != 0) in case a future caller
  // wants the raw value rather than just the boolean.
  uint64_t active_since;
} alerts_entry_t;

// Clears every known entry. A wire "index" is only guaranteed unique within one
// connection's lifetime, so a feed that numbers
// alerts that way must call this on a fresh connection: carrying entries across it
// risks a stale one silently sitting alongside (or instead of) a freshly re-declared
// alert that happened to land on a different index this time. The hub feed names
// alerts by path and does not need it (see alerts_table_upsert()).
void alerts_table_reset(void);

// Applies one already-decoded, already-index-extracted alert message
// (see alerts_protocol_get_indexed()) to the table: creates a new entry
// the first time `index` is seen, or updates the existing one otherwise.
// type must be one of ALERTS_MSG_{PATH,TEXT,ACTIVE} (alerts_protocol.h);
// anything else is a caller bug, not a runtime condition, and is not
// checked here. Silently does nothing if the entry table is full (see
// ALERTS_MAX_ENTRIES) and `index` hasn't been seen before.
void alerts_table_apply(uint8_t type, uint64_t index, const uint8_t *payload, size_t payload_len);

// Hub-fed entries (alerts_hub.h). The Systemcore diagnostics hub names an alert by its path
// (group, level, id) and sends its active state and text as two separate topics, so these address an
// entry by that path and hand back a slot number instead of a wire index.
//
// Finds the entry for (group, level, id), creating it if it is new, and marks it as mentioned by the
// current snapshot. Returns its slot, or -1 if the table is full (the alert is dropped).
int alerts_table_upsert(const char *group, int level, const char *id);
// Set an entry's active state / text by slot. A slot that is not in use is ignored.
void alerts_table_set_active_at(int slot, uint64_t active_since);
void alerts_table_set_text_at(int slot, const char *text, size_t len);
// Drops an entry the hub un-announced.
void alerts_table_remove_at(int slot);

// Snapshot bracketing.
//
// A snapshot is one subscription's worth of announces and values: when the hub subscription (re)starts,
// the hub re-announces every alert that exists. Entries carried over from before survive begin()
// untouched, so the display does not blank while the new snapshot arrives. end() then drops any entry
// the just-finished snapshot did NOT mention, so an alert removed on the robot while we were not
// listening eventually disappears here too rather than lingering forever as permanently-active.
//
// Only call end() when the snapshot actually completed. If the connection dropped mid-snapshot, skip it
// and keep the previous contents: evicting on a partial snapshot would drop live alerts.
void alerts_table_begin_snapshot(void);
void alerts_table_end_snapshot(void);

// Enumeration, in the same "count + fetch by position" shape as
// nt4_topics_get_name_at() -- iterates only currently in-use entries (no
// gaps to skip yourself), in no particular guaranteed order beyond
// "stable between calls as long as nothing else changes the table
// in-between."
size_t alerts_table_count(void);
bool alerts_table_get_at(size_t slot, alerts_entry_t *out);

// Fills `out` with pointers to the currently-active alerts, most severe
// first, and returns how many were written (at most `max`). The entries live in
// the table itself: the pointers are borrowed and valid until something next
// changes the table (both the hub feed and the readers run on the main loop).
// This is what the Alerts page's provider (alerts_providers.h) walks; see
// alerts_table_select_active() for the copying shape.
//
// Ordering is by level -- 0 (HIGH), then 1 (MEDIUM), then 2 (LOW), then
// anything unrecognized -- matching the priority-first convention WPILib
// documents for its own Alert dashboard widgets. An unrecognized level
// means the PATH message for that entry hasn't arrived yet, so it sorts
// last rather than being hidden: an alert nobody can categorize is still
// an alert.
//
// Lives here rather than in the widget so it can be tested without LVGL.
// Getting it wrong shows the operator the wrong alerts, which is worse
// than showing none.
size_t alerts_table_select_active_borrowed(const alerts_entry_t **out, size_t max);

// The same rows as alerts_table_select_active_borrowed(), copied out -- for
// callers that need to keep the entries across a table change (host tests
// pin the ordering through this; production borrows).
size_t alerts_table_select_active(alerts_entry_t *out, size_t max);

// How many entries are active right now (uncapped, unlike
// alerts_table_select_active()): the Pre-Match page's "Alert Count".
size_t alerts_table_active_count(void);

#ifdef __cplusplus
}
#endif
