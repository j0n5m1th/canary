
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "canary_nt4/nt4_peers.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"

bool nt4_peer_topic_present(nt4_peer_match_t match) {
  const size_t root = sizeof(DEVICE_TOPIC_ROOT) - 1;
  // Downward: forgetting a topic moves the last one into its place.
  for (size_t i = nt4_topic_count(); i-- > 0;) {
    const char *name = nt4_name_at(i);
    if (name == NULL || strncmp(name, DEVICE_TOPIC_ROOT, root) != 0 ||
        strlen(name) <= root + DEVICE_ID_LEN) {
      continue;
    }
    const int order = strncmp(name + root, device_id(), DEVICE_ID_LEN);
    if (order == 0 || !match(name + root + DEVICE_ID_LEN, order)) {
      continue;
    }
    char copy[NT4_TOPIC_NAME_MAX];
    (void)snprintf(copy, sizeof(copy), "%s", name);
    // A name kept from before a reconnect is no signal: its Board may be long gone.
    nt4_forget_unannounced(copy);
    char type[16];
    if (nt4_get_announced_type(copy, type, sizeof(type))) {
      return true;
    }
  }
  return false;
}
