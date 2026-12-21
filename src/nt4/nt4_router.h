#pragma once

// Lets another module take some topics away from the topic table (nt4_topics.h):
// their announces and values go to it instead. Used by the page loader for
// /Canary/Pages/<key> (a page definition is a string of up to 8 KB, far over
// the table's 128-byte values, and the table must never be able to crowd one
// out).
//
// Pure (no lwIP/Pico SDK): nt4_announce.c and nt4_binary_frame.c consult the
// one registered router; with none registered every topic goes to the table as
// before.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  NT4_ROUTE_TABLE = 0,  // an ordinary topic: stored in the topic table
  NT4_ROUTE_CLAIM,      // the router's: announce/unannounce/values go to its callbacks
} nt4_route_t;

typedef struct {
  // Which way an announced name goes. `announcing` is true for an announce,
  // false for an unannounce (so a router can count announces only once).
  nt4_route_t (*classify)(const char *name, bool announcing);
  // A claimed topic was announced (id, name and type as the server sent them)
  // or unannounced.
  void (*announce)(uint32_t id, const char *name, const char *type);
  void (*unannounce)(uint32_t id, const char *name);
  // Whether a value record's topic id belongs to the router (checked before
  // the topic table, for every record, so keep it cheap).
  bool (*owns)(uint32_t id);
  // A string value for an owned id, read in place: `text` points into the
  // receive buffer and is valid only during the call (copy what you keep).
  // Not NUL-terminated; any length the receive path can hold.
  void (*string_value)(uint32_t id, const char *text, size_t len);
  // A value of any other type for an owned id (a publisher of the wrong type).
  void (*other_value)(uint32_t id, uint64_t nt4_type);
  // A value for an owned id was dropped unread: one record too large for the
  // receive buffer (networktables_ws.c's NT4_RX_BUF).
  void (*value_too_large)(uint32_t id);
} nt4_router_t;

// Registers the router (NULL removes it). The struct must outlive the
// registration. One router at a time.
void nt4_router_set(const nt4_router_t *router);

// The registered router, or NULL.
const nt4_router_t *nt4_router_get(void);

#ifdef __cplusplus
}
#endif
