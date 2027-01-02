#pragma once

// What this Board publishes on its own account, as the NT4 publishers' client
// (nt4/nt4_publisher_client.h): the debug log, the NT4_STATUS_* topics
// (canary_nt4/nt4_status_topics.h), a lone Board's common names, and the watch for other Boards'
// topics. Everything is under the Board's own /Canary/Devices/<id>/ (identity/device_identity.h),
// so several Boards on one robot never write the same topic.

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Registers the client. Call once at boot, before the first session opens.
void nt4_canary_publishers_init(void);

// Asks the server, once a session, to announce every Board's topics under /Canary/Devices/ without
// their values (canary_nt4/nt4_peers.h reads the names). False while it could not be asked: not
// connected, or the send did not fit; ask again.
bool nt4_watch_devices(void);

// A lone Board's plain topics (canary_nt4/nt4_solo.h): /Canary/Status/* beside its own, and
// /Canary/ActivePage for its swipes. Off again withdraws them. A new session starts with them off.
void nt4_set_plain_topics(bool on);

// Writes `key` to the common /Canary/ActivePage, and mirrors it locally, while this is the lone
// Board; otherwise does nothing. Called only by pages/page_request.cpp.
void nt4_set_active_page(const char *key);

#ifdef __cplusplus
}
#endif
