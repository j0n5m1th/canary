#pragma once

// Parses NT4 WebSocket text-frame control messages -- a JSON array of
// `{"method":"...","params":{...}}` objects -- and applies any "announce"
// messages found to the topic table.
//
// Field lookups are bounded to each array element's own {...} span (found
// by brace-depth tracking that also skips over string literals), rather
// than scanning forward from a "method" match to the end of the whole
// payload. That guarantees a field can never be read from the wrong
// message even when several announcements arrive batched in one frame.

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Assumes payload (NUL-terminated) is a top-level JSON array, which is
// what every NT4 text control message is. Returns the number of announce
// messages successfully applied. "unannounce" messages are applied too
// (nt4_topics_unannounce(): the topic is evicted) but not counted.
size_t nt4_announce_apply_text(const char *payload);

// Same, but for a payload of known length that need not be NUL-terminated
// -- lets the transport parse a WebSocket text frame in place, straight out
// of its receive buffer, instead of copying it out and re-measuring it with
// strlen() first.
size_t nt4_announce_apply_text_len(const char *payload, size_t len);

#ifdef __cplusplus
}
#endif
