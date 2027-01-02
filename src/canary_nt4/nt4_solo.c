
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "canary_nt4/nt4_canary_publishers.h"
#include "canary_nt4/nt4_peers.h"
#include "canary_nt4/nt4_solo.h"
#include "nt4/networktables_ws.h"

static uint32_t s_session;  // the one s_since_ms and s_alone belong to, 0 while disconnected
static uint32_t s_since_ms;
static uint32_t s_scanned_ms;
static bool s_alone;

// Only a Board publishes Status/Info, so a robot program writing to a Device ID that is not there
// does not count.
static bool is_status_info(const char *leaf, int order) {
  (void)order;
  return strcmp(leaf, "/Status/Info") == 0;
}

void nt4_solo_poll(uint32_t now_ms) {
  if (now_ms - s_scanned_ms < NT4_SOLO_SCAN_MS) {
    return;
  }
  s_scanned_ms = now_ms;
  const uint32_t session = nt4_session_id();
  if (session != s_session) {
    s_session = session;
    s_since_ms = now_ms;
    s_alone = false;  // the publishers start every session without the plain topics
  }
  if (session == 0 || !nt4_watch_devices()) {
    s_since_ms = now_ms;  // nothing is heard: the settle time starts over
    return;
  }
  if (now_ms - s_since_ms < NT4_SOLO_SETTLE_MS) {
    return;
  }
  const bool alone = !nt4_peer_topic_present(is_status_info);
  if (alone != s_alone) {
    s_alone = alone;
    nt4_set_plain_topics(alone);
  }
}
