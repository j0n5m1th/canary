// Runtime benchmark for the NT4 announce-processing hot path --
// nt4_announce_apply_text() feeding the real nt4_topics.c table (the
// flood-repro investigation that motivated it: a 0.1-shape custom-page
// announce burst was processed slowly enough on the board to blow through
// the server's own WebSocket keepalive).
//
// Links the REAL src/nt4/nt4_announce.c + src/nt4/nt4_topics.c (via
// nt4_core) -- nothing is faked. Payloads are shaped like ntcore's own
// announce batches (escaped forward slashes, "pubuid"/"properties" fields,
// several announce objects per text frame up to the firmware's
// NT4_TEXT_BUF-sized frame limit). Topic names carry the live 0.2 shape
// (docs/nt4-api.md): custom pages as whole-JSON string topics
// /Canary/Pages/<key> plus their live widget-target doubles -- what
// scripts/dev/nt4-load-server.py publishes -- and, to fill the table the
// way a busy robot's does, a swerve drivetrain's ordinary robot topics and
// a DriverStation block. The table holds NT4_MAX_TOPICS topics; the
// workload stays under that so nothing is dropped before the checks below.
// On the board the page loader's nt4_router routes /Canary/Pages/*
// announces to the loader instead of the table; with no router registered
// here every announce pays the shared parse and table insert -- the hot
// path under measurement.
//
// Two scenarios:
//   burst    -- empty table, every topic brand new: the first connection's
//               announce burst, where nt4_topics_announce()'s duplicate
//               check has to confirm "not already present" through the name
//               hash index against a table that grows with every announce.
//   reannounce -- the same announces again against the already-populated
//               table: what every reconnect looks like (values survive a
//               reconnect; the server re-announces everything, usually
//               under new ids).
//
// Build & run (same host toolchain as the unit tests):
//   cmake -S tests -B tests/build && cmake --build tests/build --config Release --target bench_nt4_announce
//   tests/build/Release/bench_nt4_announce[.exe]
//
// The RP2350 runs this same C at 150MHz vs the host's ~3-4GHz, so absolute
// numbers scale by roughly the clock ratio -- compare before/after on the
// same host, not host vs board.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "nt4_announce.h"
#include "nt4_topics.h"

#define PAGES 4
#define WIDGETS 8
#define MODULES 8
#define MAX_TOPICS_GENERATED 300
// Matches networktables_ws.c's NT4_TEXT_BUF: a text frame this size or
// larger is dropped by the transport before it ever reaches the parser.
#define FRAME_MAX 2048
#define MAX_FRAMES 64
#define REPS 400

static char s_names[MAX_TOPICS_GENERATED][NT4_TOPIC_NAME_MAX];
static const char *s_types[MAX_TOPICS_GENERATED];
static size_t s_name_count;

static char s_frames[MAX_FRAMES][FRAME_MAX];
static size_t s_frame_lens[MAX_FRAMES];
static size_t s_frame_count;

static void add_name(const char *name, const char *type) {
  snprintf(s_names[s_name_count], sizeof(s_names[0]), "%s", name);
  s_types[s_name_count] = type;
  ++s_name_count;
}

static void build_names(void) {
  // A swerve drivetrain's per-module telemetry: the kind of bulk a real
  // robot's table carries. An int field goes first so the by-id set_int
  // below targets a numeric topic.
  static const char *const kModuleFields[] = {"DriveFaults",
                                              "AngleFaults",
                                              "DriveCurrentAmps",
                                              "DriveTemperatureCelsius",
                                              "DrivePositionMeters",
                                              "DriveVelocityMetersPerSecond",
                                              "DriveSetpointMetersPerSecond",
                                              "AnglePositionRads",
                                              "AngleSetpointRads",
                                              "Enabled"};
  static const char *const kModuleTypes[] = {"int",    "int",    "double", "double", "double",
                                             "double", "double", "double", "double", "boolean"};
  char name[NT4_TOPIC_NAME_MAX];
  for (int m = 0; m < MODULES; ++m) {
    for (size_t f = 0; f < sizeof(kModuleFields) / sizeof(kModuleFields[0]); ++f) {
      snprintf(name, sizeof(name), "/Drivetrain/ModuleStates/Module%d/%s", m, kModuleFields[f]);
      add_name(name, kModuleTypes[f]);
    }
  }
  // The bench pages and their widget targets, matching what
  // scripts/dev/nt4-load-server.py publishes: each page is ONE string
  // topic holding the whole page as JSON, its numeric widgets each binding
  // to their own target double.
  for (int p = 0; p < PAGES; ++p) {
    for (int w = 0; w < WIDGETS; ++w) {
      snprintf(name, sizeof(name), "/Bench/p%d/w%d/Value", p, w);
      add_name(name, "double");
    }
    snprintf(name, sizeof(name), "/Canary/Pages/bench%d", p);
    add_name(name, "string");
  }
  add_name("/DriverStation/IsRedAlliance", "boolean");
  add_name("/DriverStation/MatchTime", "double");
  add_name("/DriverStation/FMSAttached", "boolean");
  add_name("/DriverStation/Enabled", "boolean");
  add_name("/DriverStation/AllianceStation", "int");
  add_name("/DriverStation/MatchNumber", "int");
  add_name("/DriverStation/MatchType", "int");
  add_name("/DriverStation/ReplayType", "int");
  add_name("/DriverStation/EventName", "string");
  add_name("/SmartDashboard/ControlWord", "struct:ControlWord");
  add_name("/Canary/ActivePage", "string");
  // Over the table cap and the burst silently drops the overflow.
  if (s_name_count > NT4_MAX_TOPICS) {
    printf("FAIL: generated %zu topics; the table holds only %d\n", s_name_count, NT4_MAX_TOPICS);
    exit(1);
  }
}

// Appends src to dst, escaping every '/' as "\/" the way ntcore's own JSON
// writer does (see nt4_announce.c's bounded_field_string()).
static size_t append_escaped(char *dst, const char *src) {
  size_t n = 0;
  for (; *src != '\0'; ++src) {
    if (*src == '/')
      dst[n++] = '\\';
    dst[n++] = *src;
  }
  return n;
}

// Packs announce objects for every name into as few <FRAME_MAX text frames
// as possible, starting ids at first_id.
static void build_frames(unsigned first_id) {
  s_frame_count = 0;
  size_t len = 0;
  char *frame = NULL;
  for (size_t i = 0; i < s_name_count; ++i) {
    char obj[512];
    size_t n =
        (size_t)snprintf(obj, sizeof(obj), "{\"method\":\"announce\",\"params\":{\"name\":\"");
    n += append_escaped(obj + n, s_names[i]);
    n += (size_t)snprintf(obj + n, sizeof(obj) - n,
                          "\",\"id\":%u,\"type\":\"%s\",\"pubuid\":%u,\"properties\":{}}}",
                          first_id + (unsigned)i, s_types[i], 100u + (unsigned)i);
    // +2 for the separating ',' (or leading '[') and the closing ']', +1 NUL.
    if (frame == NULL || len + n + 3 > FRAME_MAX - 1) {
      if (frame != NULL) {
        frame[len++] = ']';
        frame[len] = '\0';
        s_frame_lens[s_frame_count++] = len;
      }
      frame = s_frames[s_frame_count];
      len = 0;
      frame[len++] = '[';
    } else {
      frame[len++] = ',';
    }
    memcpy(frame + len, obj, n);
    len += n;
  }
  frame[len++] = ']';
  frame[len] = '\0';
  s_frame_lens[s_frame_count++] = len;
}

static size_t process_all_frames(void) {
  size_t applied = 0;
  for (size_t f = 0; f < s_frame_count; ++f) {
    applied += nt4_announce_apply_text(s_frames[f]);
  }
  return applied;
}

static double now_ns(void) {
  struct timespec ts;
  timespec_get(&ts, TIME_UTC);
  return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

int main(void) {
  build_names();
  build_frames(1);

  printf("nt4_announce_apply_text benchmark: %zu topics in %zu text frames\n", s_name_count,
         s_frame_count);

  // burst: fresh table each rep.
  double burst_total = 0;
  for (int r = 0; r < REPS; ++r) {
    nt4_topics_reset();
    const double start = now_ns();
    const size_t applied = process_all_frames();
    burst_total += now_ns() - start;
    if (applied != s_name_count || nt4_topics_count() != s_name_count) {
      printf("FAIL: burst applied %zu / table %zu, expected %zu\n", applied, nt4_topics_count(),
             s_name_count);
      return 1;
    }
  }

  // reannounce: table already populated; server re-announces under new ids.
  build_frames(1000);
  double reannounce_total = 0;
  for (int r = 0; r < REPS; ++r) {
    const double start = now_ns();
    const size_t applied = process_all_frames();
    reannounce_total += now_ns() - start;
    if (applied != s_name_count || nt4_topics_count() != s_name_count) {
      printf("FAIL: reannounce applied %zu / table %zu, expected %zu\n", applied,
             nt4_topics_count(), s_name_count);
      return 1;
    }
  }
  // The re-announce must have moved every topic to its new id.
  if (!nt4_topics_set_int(1000, 7)) {
    printf("FAIL: re-announced id 1000 not registered\n");
    return 1;
  }

  // lookup: by-name reads against the populated table -- what a poller
  // reading a topic every main-loop iteration pays (page_manager_poll()'s
  // ActivePage read, bootsel_trigger_poll()). Cycles through every name so
  // no single lucky probe position dominates.
  const int kLookups = 200000;
  int64_t sink = 0;
  const double lookup_start = now_ns();
  for (int r = 0; r < kLookups; ++r) {
    int64_t v = 0;
    const size_t i = (size_t)r % s_name_count;
    if (s_types[i][0] == 'i' && s_types[i][1] == 'n') {  // "int"
      nt4_topics_get_int(s_names[i], &v);
    } else {
      nt4_topics_has_value(s_names[i]);
    }
    sink += v;
  }
  const double lookup_per = (now_ns() - lookup_start) / kLookups;
  (void)sink;

  const double burst_per = burst_total / REPS / (double)s_name_count;
  const double reannounce_per = reannounce_total / REPS / (double)s_name_count;
  printf(
      "RESULT burst=%.1f ns/announce (%.1f us/burst)  reannounce=%.1f ns/announce  "
      "lookup=%.1f ns/by-name read\n",
      burst_per, burst_total / REPS / 1000.0, reannounce_per, lookup_per);
  return 0;
}
