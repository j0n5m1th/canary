// The board's own /Canary/Devices/<id>/Status/* topics: the enum of what it publishes about itself,
// and the two hooks its transport uses -- canary_nt4/nt4_canary_publishers.c declares and publishes
// them, pages/nt4_status_topics.cpp produces their values. Readers stay in nt4/networktables_ws.h.
#pragma once

#include <stddef.h>
#include <stdint.h>

// What the board publishes about itself, under /Canary/Devices/<id>/Status/. Each is
// declared on every connection and published once the clock is synced
// (nt4/nt4_clock_sync.h), then again whenever nt4_status_topic_changed() says
// its value moved. The values are produced on demand by nt4_status_topic_value()
// (pages/nt4_status_topics.cpp), so nothing here keeps a copy of them.
typedef enum {
  NT4_STATUS_INFO = 0,      // "Info" (json): firmware, API and schema versions, board, limits
  NT4_STATUS_CURRENT_PAGE,  // "CurrentPage" (string): the key of the page actually on screen
  NT4_STATUS_PAGE_KEYS,     // "PageKeys" (string[]): every swipe-target page, in swipe order
  NT4_STATUS_PAGES,         // "Pages" (json): each page definition topic's load result
  NT4_STATUS_TOPIC_COUNT
} nt4_status_topic_t;

#ifdef __cplusplus
extern "C" {
#endif

// Marks a status topic's value as changed: it is (re)published on the next poll
// while connected (and on every new connection regardless).
void nt4_status_topic_changed(nt4_status_topic_t topic);

// Implemented by pages/nt4_status_topics.cpp (flash-resident), called by the publish path:
// writes `topic`'s current value, msgpack-encoded, into out[0, cap) and its NT4
// type code into *nt4_type (4 string, 20 string[]). Returns the length, or 0
// if there is nothing to publish (it is then not sent).
size_t nt4_status_topic_value(nt4_status_topic_t topic, uint8_t *out, size_t cap,
                              uint8_t *nt4_type);

#ifdef __cplusplus
}
#endif
