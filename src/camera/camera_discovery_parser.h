#pragma once

// Pure, host-testable parsing for camera discovery from WPILib
// CameraServer's own NetworkTables publishing convention -- no NT4
// client, no LVGL/PageDescriptor dependency (those are C++-only, see
// page.h), matching this project's usual pure-logic/glue split (see
// page_def_json.h). camera/camera_pages.cpp is the stateful glue that
// scans the live NT4 topic table and calls into this.
//
// WPILib's CameraServer (cscore) publishes each camera it serves under
// NetworkTables as:
//
//   /CameraPublisher/<name>/streams   string[]   e.g.
//       ["mjpg:http://10.te.am.2:1181/?action=stream"]
//
// -- the same topic Shuffleboard/Elastic/Glass's own camera widgets read
// to find a stream, confirmed here against a real pyntcore server (see
// the cameras-tier implementation plan). Other sibling topics under the
// same camera (".../source", ".../connected", ...) aren't stream
// locations and are ignored.

#include <stdbool.h>
#include <stddef.h>

#include "page_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CAMERA_PUBLISHER_TOPIC_PREFIX "/CameraPublisher"
#define CAMERA_PAGE_KEY_PREFIX PAGE_KEY_CAMERA_PREFIX
#define CAMERA_PAGE_KEY_MAX 32
// <name> alone, one path segment -- bounded well under
// CAMERA_PAGE_KEY_MAX so "Cam:" + name always fits camera_discovery_page_key()'s
// output without truncating.
#define CAMERA_NAME_MAX 28

// Parses topic_name into out_camera_name if it is exactly
// "/CameraPublisher/<name>/streams" (<name> a single path segment, no
// further '/'). Returns false for anything else under the same prefix
// (a sibling field, a deeper path) or not under the prefix at all -- the
// caller should silently skip a topic like that, the same convention
// the page loader's router uses. Fails (also returning false) if <name>
// is empty or wouldn't fit out_size. PhotonVision's long
// "<host>_Port_<n>_Input|Output_MJPEG_Server" names are the one exception:
// the Output one is shortened to "<host>_<n>_Out" and the Input one is
// skipped (returns false), see photonvision_short_name().
bool camera_discovery_parse_streams_topic(const char *topic_name, char *out_camera_name,
                                          size_t out_size);

// Picks an "mjpg:"-prefixed element out of a decoded streams[] value
// (count NUL-terminated C strings in elements[]) and copies it into
// out_url with the "mjpg:" scheme prefix stripped -- the plain HTTP URL
// NT4CameraStream already knows how to use. Returns false if no element
// starts with "mjpg:" (e.g. a camera whose only published entry is a raw
// source string like "usb:0", or an array with no elements yet) or the
// matched URL wouldn't fit out_size -- either way the caller should treat
// this camera as still pending, not reject it.
//
// A multi-homed publisher (confirmed on a real Systemcore: a Limelight's
// "streams" array offers the same MJPEG port on every network interface
// it has -- usb0/usb1/usb2/wlan0 there) lists several "mjpg:" entries, and
// most of them are NOT reachable from this board -- e.g. the Systemcore's
// own usb0/usb1 gadget interfaces face an entirely different subnet than
// the one this board's own USB link actually landed on (usb2), so picking
// blindly by array order would usually choose an address the board can't
// route to. preferred_host (typically nt4_server_ip() -- the
// address this board is actually NT4-connected through, so provably
// reachable) is matched host-for-host (not a prefix match: "10.0.0.2"
// must not match "10.0.0.20") against each candidate first; only if none
// match does this fall back to the first "mjpg:" entry regardless of
// host (e.g. a WPILib sim on a dev host, whose one entry usually already
// matches anyway). preferred_host may be NULL or empty, meaning "always
// use the fallback".
bool camera_discovery_pick_stream_url(const char *const *elements, size_t count,
                                      const char *preferred_host, char *out_url, size_t out_size);

// Builds this camera's page key: CAMERA_PAGE_KEY_PREFIX + camera_name,
// truncated to fit out_size. A distinct "Cam:" namespace keeps discovered
// keys from ever colliding with a built-in page's key by accident, and
// documents in docs/nt4-api.md how to target one directly via
// /Canary/ActivePage.
void camera_discovery_page_key(const char *camera_name, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
