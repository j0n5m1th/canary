#pragma once

// The page builder package (an IPK, ipk/) can be installed on the Systemcore this board is attached to. Its
// version is the firmware's release version, so a board and a package of different versions are out of step:
// the package's page builder may offer widgets or fields the firmware lacks, or the reverse. This is the
// pure part of noticing that (host-tested, tests/pkg_version/): the semantic version comparison, reading the
// package's /version.json, deciding the alert, and the NT4 messages that publish it on the Systemcore's hub.
// The lwIP glue is pkg_version_client.cpp and systemcore_diag/systemcore_diag_pkg_alert.cpp.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "alerts/alerts_table.h"

#ifdef __cplusplus
extern "C" {
#endif

// The alert's place among the Systemcore's alerts (/Netcomm/Alerts/<group>/<level>/<id>/..., alerts_hub.h):
// the same topics the robot's and vendors' alerts use, so the Alerts page, the Driver Station and the page
// builder all read it like any other alert.
#define PKG_ALERT_GROUP "Canary"
#define PKG_ALERT_ID "page-builder-version"
#define PKG_ALERT_LEVEL_MEDIUM ALERTS_LEVEL_MEDIUM
#define PKG_ALERT_LEVEL_LOW ALERTS_LEVEL_LOW

// The package serves its own version here (ipk/ control X-Port, scripts/build-ipk.py writes the file; a test
// keeps the port and the path in step with the package).
#define PKG_VERSION_PORT 5804
#define PKG_VERSION_PATH "/version.json"

#define PKG_VERSION_TEXT_MAX 32
#define PKG_ALERT_TEXT_MAX \
  80  // ALERTS_STR_MAX (a static_assert in systemcore_diag_pkg_alert.cpp keeps them equal)
#define PKG_ALERT_ID_MAX 64  // "page-builder-version." and a board id

typedef struct {
  unsigned major;
  unsigned minor;
  unsigned patch;
} pkg_semver_t;

typedef enum {
  PKG_MISMATCH_NONE = 0,   // the same major.minor.patch
  PKG_MISMATCH_MINOR = 1,  // the major version is the same, the minor or patch is not
  PKG_MISMATCH_MAJOR = 2,
} pkg_mismatch_t;

// "X.Y.Z", with an optional leading "v" and anything after a '-' or '+' (a pre-release or build suffix such as
// "-rc.1" or "-dev") ignored. False for anything else.
bool pkg_semver_parse(const char *text, pkg_semver_t *out);

// How far apart two versions are (semantic versioning's own three numbers; no special rule for 0.x).
pkg_mismatch_t pkg_semver_mismatch(const pkg_semver_t *a, const pkg_semver_t *b);

typedef enum {
  PKG_RESPONSE_VERSION = 0,  // a plain string "version" that fits: `out` holds it
  PKG_RESPONSE_NOT_PACKAGE =
      1,                     // a body that is not the package's (no "version", not a string, ...)
  PKG_RESPONSE_UNKNOWN = 2,  // not enough to tell: the "version" is cut off (say nothing new)
} pkg_response_t;

// Reads the body of the package's 2xx answer (a small JSON object; HttpGet has already dealt with the
// status and headers). The caller passes a body it knows to be whole, so a body with no usable "version"
// is NOT_PACKAGE; one cut off inside the "version" value is UNKNOWN, so a transfer that ends early never
// reads as "the package is gone".
pkg_response_t pkg_version_classify_body(const char *body, size_t len, char *out, size_t out_size);

typedef struct {
  bool active;
  int level;  // PKG_ALERT_LEVEL_*; meaningful when active
  char text[PKG_ALERT_TEXT_MAX];
} pkg_alert_t;

// The alert for a package (version `package`, or NULL when none is installed) against the firmware version:
// inactive for no package, matching versions, or a version that does not parse (nothing to compare); low for a
// minor or patch difference; medium for a major one.
void pkg_version_alert(const char *package, const char *firmware, pkg_alert_t *out);

// ---- publishing it on the hub (NT4 over WebSocket) -------------------------------------------------------

typedef enum {
  PKG_LEAF_ACTIVE = 0,
  PKG_LEAF_TEXT = 1,
} pkg_leaf_t;

// The alert's id: "page-builder-version", or "page-builder-version.<board_id>" when this board has an id, so two
// boards on one Systemcore publish their own alerts instead of fighting over one topic. 0 when it does not fit.
size_t pkg_alert_id(char *out, size_t out_size, const char *board_id);

// "/Netcomm/Alerts/Canary/<level>/<id>/<active|text>" (id from pkg_alert_id); 0 when it does not fit.
size_t pkg_alert_topic(char *out, size_t out_size, int level, const char *board_id,
                       pkg_leaf_t leaf);

// ---- the hub's clock ------------------------------------------------------------------------------------
// A value published on the hub carries a timestamp in the hub server's time base. The main NT4 client's clock
// sync is against the robot program's server, a different process, so the hub has its own: the NT4 time
// exchange ([-1, 0, int, local time] answered with [-1, server time, int, local time]), the same maths as
// nt4/nt4_clock_sync.h for one ping at a time.

typedef struct {
  bool have;
  int64_t offset_us;  // server time minus local time
} pkg_hub_clock_t;

// A pong arrived: the server's time, the local time the ping carried, and the local time now. Assumes the reply
// took as long as the ping, so the server's time was read halfway.
void pkg_hub_clock_pong(pkg_hub_clock_t *clock, uint64_t server_time_us, uint64_t echoed_local_us,
                        uint64_t now_local_us);

// A local time in the hub's time base (never 0). Before the first pong this is the local time itself.
uint64_t pkg_hub_clock_to_server(const pkg_hub_clock_t *clock, uint64_t local_us);

// The NT4 time-sync ping as a binary value message.
size_t pkg_wire_clock_ping(uint8_t *out, size_t out_size, uint64_t local_us);

// Reads a pong from the start of a binary frame: [-1, server time, type, echoed local time]. On success
// *consumed is the pong's length in bytes (more records may follow it).
bool pkg_wire_clock_pong(const uint8_t *data, size_t len, uint64_t *server_time_us,
                         uint64_t *echoed_local_us, size_t *consumed);

// ---- keeping the hub in step with the wanted alert ------------------------------------------------------
// What has been published on this hub connection, and what to do next. Pure, so the order of the steps (a
// level change replaces the topics; a new connection publishes again; only the text changing sends only the
// text) is tested rather than left to hardware.

typedef struct {
  bool declared;  // the alert's two topics are published on this hub connection
  int declared_level;
  char sent_text[PKG_ALERT_TEXT_MAX];
} pkg_hub_state_t;

typedef struct {
  bool unpublish_old;  // unpublish the pair at old_level
  int old_level;
  bool publish;    // publish the pair at the wanted level, then send its text and active values
  bool send_text;  // send only the new text
} pkg_hub_plan_t;

void pkg_hub_plan(const pkg_alert_t *want, const pkg_hub_state_t *state, pkg_hub_plan_t *out);

// The state once every step of `plan` has been sent.
void pkg_hub_state_after(const pkg_hub_plan_t *plan, const pkg_alert_t *want,
                         pkg_hub_state_t *state);

// The NT4 text messages [{"method":"publish",...}] and [{"method":"unpublish",...}] (a text frame is always a JSON
// array of messages); 0 when it does not fit.
size_t pkg_wire_publish(char *out, size_t out_size, const char *topic, const char *type,
                        uint32_t pubuid);
size_t pkg_wire_unpublish(char *out, size_t out_size, uint32_t pubuid);

// The NT4 binary value message [pubuid, timestamp_us, type, value] (type 2 = int, 4 = string); 0 when it does
// not fit. The timestamp is never 0 (a value stamped 0 does not replace an existing one).
size_t pkg_wire_int_value(uint8_t *out, size_t out_size, uint32_t pubuid, uint64_t timestamp_us,
                          uint64_t value);
size_t pkg_wire_string_value(uint8_t *out, size_t out_size, uint32_t pubuid, uint64_t timestamp_us,
                             const char *value);

#ifdef __cplusplus
}
#endif
