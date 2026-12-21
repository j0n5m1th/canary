// The pure half of fetching the Systemcore's support bundle: request text, response parsing, and the
// timing and outcome of one fetch (captured replies are from a real Systemcore).

#include "log_store/log_fetch_session.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

extern "C" {
#include "unity.h"
}

using namespace log_fetch;

void setUp() {}
void tearDown() {}

// A status reply as the service sends it once the bundle is built.
static const char kDone[] =
    "{\"createdAt\":\"2026-10-26T22:43:01Z\",\"error\":null,\"filename\":\"support-bundle-robot-"
    "20261026-224309.zip\","
    "\"id\":\"20261026-224301-3aae\",\"lastOccurred\":\"now\",\"sizeBytes\":435818,\"state\":"
    "\"done\","
    "\"step\":\"Done\",\"stepKey\":\"done\",\"symptoms\":\"x\"}";

static void test_requests_are_well_formed(void) {
  char req[320];
  size_t n = build_generate_request(req, sizeof(req), "172.30.0.1");
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_NOT_NULL(std::strstr(req, "POST /api/support/generate HTTP/1.1\r\n"));
  TEST_ASSERT_NOT_NULL(std::strstr(req, "Host: 172.30.0.1:4808\r\n"));
  TEST_ASSERT_NOT_NULL(std::strstr(req, "\"includeDsLog\":false"));
  // The declared body length matches the body.
  const char *body = std::strstr(req, "\r\n\r\n") + 4;
  char want[32];
  std::snprintf(want, sizeof(want), "Content-Length: %u\r\n",
                static_cast<unsigned>(std::strlen(body)));
  TEST_ASSERT_NOT_NULL(std::strstr(req, want));

  n = build_get_request(req, sizeof(req), "172.30.0.1", "download", "20261026-224301-3aae");
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_STRING_LEN("GET /api/support/download/20261026-224301-3aae HTTP/1.1\r\n", req,
                               55);
  char tiny[16];
  TEST_ASSERT_EQUAL_UINT32(0, build_get_request(tiny, sizeof(tiny), "172.30.0.1", "status", "x"));
}

using Step = HeadCollector::Step;
#define ASSERT_STEP(want, got) TEST_ASSERT_EQUAL_INT(static_cast<int>(want), static_cast<int>(got))

// Feeds a whole string in one call; returns the step and sets *used.
static Step feed_all(HeadCollector *c, const char *text, size_t *used) {
  return c->feed(reinterpret_cast<const uint8_t *>(text), std::strlen(text), used);
}

static const char kZipHead[] =
    "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Disposition: attachment; "
    "filename=\"a.zip\"\r\n"
    "Access-Control-Allow-Origin: *\r\nuWebSockets: 20\r\nContent-Length: 435818\r\n\r\n";

static void test_head_collects_status_and_length_and_leaves_the_body(void) {
  const std::string reply = std::string(kZipHead) + "PK";
  HeadCollector c;
  size_t used = 0;
  ASSERT_STEP(Step::kDone, feed_all(&c, reply.c_str(), &used));
  TEST_ASSERT_EQUAL_UINT32(std::strlen(kZipHead), used);  // the two body bytes are not taken
  TEST_ASSERT_TRUE(c.done());
  TEST_ASSERT_EQUAL_INT(200, c.head().status);
  TEST_ASSERT_TRUE(c.head().have_length);
  TEST_ASSERT_EQUAL_UINT32(435818, c.head().content_length);
  // Done stays done and takes nothing more.
  ASSERT_STEP(Step::kDone, feed_all(&c, "PK", &used));
  TEST_ASSERT_EQUAL_UINT32(0, used);
}

static void test_head_split_at_every_byte_gives_the_same_answer(void) {
  const size_t total = std::strlen(kZipHead);
  for (size_t cut = 1; cut < total; ++cut) {  // includes cuts inside the CR LF CR LF
    HeadCollector c;
    size_t used = 0;
    const uint8_t *bytes = reinterpret_cast<const uint8_t *>(kZipHead);
    ASSERT_STEP(Step::kNeedMore, c.feed(bytes, cut, &used));
    TEST_ASSERT_EQUAL_UINT32(cut, used);
    ASSERT_STEP(Step::kDone, c.feed(bytes + cut, total - cut, &used));
    TEST_ASSERT_EQUAL_UINT32(total - cut, used);
    TEST_ASSERT_EQUAL_UINT32(435818, c.head().content_length);
  }
}

static void test_head_waits_for_the_blank_line_and_rejects_garbage(void) {
  size_t used = 0;
  HeadCollector partial;
  ASSERT_STEP(Step::kNeedMore,
              feed_all(&partial, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n", &used));
  TEST_ASSERT_FALSE(partial.done());
  HeadCollector junk;
  ASSERT_STEP(Step::kBad, feed_all(&junk, "SSH-2.0-OpenSSH\r\n\r\n", &used));
  TEST_ASSERT_FALSE(junk.done());
  size_t more = 0;
  ASSERT_STEP(Step::kBad, feed_all(&junk, "HTTP/1.1 200 OK\r\n\r\n", &more));  // stays bad
  TEST_ASSERT_EQUAL_UINT32(0, more);
  HeadCollector rejected;
  ASSERT_STEP(Step::kDone, feed_all(&rejected, "HTTP/1.1 507 Insufficient Storage\r\n\r\n", &used));
  TEST_ASSERT_EQUAL_INT(507, rejected.head().status);  // the caller decides what a status means
  TEST_ASSERT_FALSE(rejected.head().have_length);
  HeadCollector lower;
  ASSERT_STEP(Step::kDone,
              feed_all(&lower, "HTTP/1.1 200 OK\r\ncontent-length:  12\r\n\r\n", &used));
  TEST_ASSERT_EQUAL_UINT32(12, lower.head().content_length);
}

static void test_head_longer_than_the_cap_is_bad_but_one_that_fits_is_not(void) {
  // A head of exactly kHeadMax bytes is accepted; a header block that has not ended by then is bad.
  const char first[] = "HTTP/1.1 200 OK\r\nX-Pad: ";
  const char tail[] = "\r\n\r\n";
  std::string fits = first;
  fits.append(HeadCollector::kHeadMax - fits.size() - (sizeof(tail) - 1), 'a');
  fits += tail;
  TEST_ASSERT_EQUAL_UINT32(HeadCollector::kHeadMax, fits.size());
  HeadCollector ok;
  size_t used = 0;
  ASSERT_STEP(Step::kDone, feed_all(&ok, fits.c_str(), &used));
  TEST_ASSERT_EQUAL_UINT32(HeadCollector::kHeadMax, used);

  const std::string over = fits + "extra";  // same head, body after it: still fine
  HeadCollector body;
  ASSERT_STEP(Step::kDone, feed_all(&body, over.c_str(), &used));
  TEST_ASSERT_EQUAL_UINT32(HeadCollector::kHeadMax, used);

  std::string endless = first;
  endless.append(HeadCollector::kHeadMax, 'a');
  HeadCollector bad;
  ASSERT_STEP(Step::kBad, feed_all(&bad, endless.c_str(), &used));
  TEST_ASSERT_EQUAL_UINT32(HeadCollector::kHeadMax, used);
  // Across calls too: the pieces add up to the cap.
  HeadCollector pieces;
  ASSERT_STEP(Step::kNeedMore, feed_all(&pieces, first, &used));
  const std::string rest(HeadCollector::kHeadMax - (sizeof(first) - 1), 'a');
  ASSERT_STEP(Step::kBad, feed_all(&pieces, rest.c_str(), &used));
}

static void test_json_fields_are_read_from_a_real_status_reply(void) {
  char job[kJobIdMax], name[kNameMax], state[16];
  uint32_t size = 0;
  TEST_ASSERT_TRUE(json_string(kDone, sizeof(kDone) - 1, "state", state, sizeof(state)));
  TEST_ASSERT_EQUAL_STRING("done", state);
  TEST_ASSERT_TRUE(json_uint(kDone, sizeof(kDone) - 1, "sizeBytes", &size));
  TEST_ASSERT_EQUAL_UINT32(435818, size);
  TEST_ASSERT_TRUE(json_string(kDone, sizeof(kDone) - 1, "filename", name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("support-bundle-robot-20261026-224309.zip", name);
  TEST_ASSERT_TRUE(json_string(kDone, sizeof(kDone) - 1, "id", job, sizeof(job)));
  TEST_ASSERT_EQUAL_STRING("20261026-224301-3aae", job);
  // "error":null is not a string; a missing key is absent; a value that does not fit is refused.
  char e[8];
  TEST_ASSERT_FALSE(json_string(kDone, sizeof(kDone) - 1, "error", e, sizeof(e)));
  TEST_ASSERT_FALSE(json_string(kDone, sizeof(kDone) - 1, "nope", e, sizeof(e)));
  TEST_ASSERT_FALSE(json_string(kDone, sizeof(kDone) - 1, "filename", e, sizeof(e)));
  const char gen[] = "{\"jobId\":\"20261026-224301-3aae\"}";
  TEST_ASSERT_TRUE(json_string(gen, sizeof(gen) - 1, "jobId", job, sizeof(job)));
  TEST_ASSERT_EQUAL_STRING("20261026-224301-3aae", job);
}

static void test_a_fetch_runs_through_its_phases(void) {
  Session s;
  s.begin(1000);
  TEST_ASSERT_EQUAL(Phase::kGenerating, s.phase());
  s.on_generated("job1", 1100);
  TEST_ASSERT_EQUAL(Phase::kWaiting, s.phase());
  TEST_ASSERT_FALSE(s.status_due(1100));
  TEST_ASSERT_TRUE(s.status_due(1100 + kStatusPollMs));

  s.on_status(Session::Status::kRunning, 0, "", 1800);
  TEST_ASSERT_EQUAL(Phase::kWaiting, s.phase());
  s.on_status(Session::Status::kDone, 1000, "b.zip", 2500);
  TEST_ASSERT_EQUAL(Phase::kPreparing, s.phase());
  TEST_ASSERT_EQUAL_UINT32(1000, s.size());
  TEST_ASSERT_EQUAL_STRING("b.zip", s.name());

  s.on_prepared(3000);
  TEST_ASSERT_EQUAL(Phase::kDownloading, s.phase());
  s.on_bytes(500, 3100);
  TEST_ASSERT_EQUAL_UINT32(25 + 37, s.percent());
  s.on_bytes(500, 3200);
  s.on_complete(3300);
  TEST_ASSERT_EQUAL(Phase::kDone, s.phase());
  TEST_ASSERT_EQUAL_UINT32(100, s.percent());
  TEST_ASSERT_FALSE(s.running());
}

static void test_a_short_download_fails(void) {
  Session s;
  s.begin(0);
  s.on_generated("j", 10);
  s.on_status(Session::Status::kDone, 1000, "b.zip", 20);
  s.on_prepared(30);
  s.on_bytes(900, 40);
  s.on_complete(50);
  TEST_ASSERT_EQUAL(Phase::kFailed, s.phase());
  TEST_ASSERT_EQUAL(Failure::kShortBody, s.failure());
}

static void test_a_reported_bundle_error_and_a_zero_size_fail(void) {
  Session a;
  a.begin(0);
  a.on_generated("j", 10);
  a.on_status(Session::Status::kError, 0, "", 20);
  TEST_ASSERT_EQUAL(Failure::kBundleFailed, a.failure());

  Session b;
  b.begin(0);
  b.on_generated("j", 10);
  b.on_status(Session::Status::kDone, 0, "x.zip", 20);
  TEST_ASSERT_EQUAL(Failure::kBadResponse, b.failure());
}

static void test_timeouts(void) {
  Session s;
  s.begin(0);
  s.on_generated("j", 10);
  s.tick(kGenerateTimeoutMs - 1);
  TEST_ASSERT_TRUE(s.running());
  s.tick(kGenerateTimeoutMs);
  TEST_ASSERT_EQUAL(Failure::kTimedOut, s.failure());

  Session d;
  d.begin(0);
  d.on_generated("j", 10);
  d.on_status(Session::Status::kDone, 1000, "b.zip", 20);
  d.on_prepared(1000);
  d.on_bytes(10, 2000);
  d.tick(2000 + kDownloadStallMs - 1);
  TEST_ASSERT_TRUE(d.running());
  d.tick(2000 + kDownloadStallMs);
  TEST_ASSERT_EQUAL(Failure::kTimedOut, d.failure());
}

static void test_a_failure_is_final_and_events_after_it_are_ignored(void) {
  Session s;
  s.begin(0);
  s.fail(Failure::kConnectFailed, 5);
  s.on_generated("j", 6);
  s.on_complete(7);
  TEST_ASSERT_EQUAL(Phase::kFailed, s.phase());
  TEST_ASSERT_EQUAL(Failure::kConnectFailed, s.failure());
  s.fail(Failure::kTimedOut, 8);
  TEST_ASSERT_EQUAL(Failure::kConnectFailed, s.failure());
}

// ---- opting a robot log into the bundle (a Systemcore OS with the feature) ------------------------------------

// GET /api/support/robotlogs as the Systemcore sent it: boot 0 first, three logs sharing one "modified" time and
// one from 2025 whose name carries "TBD" (no clock yet when it was written), then an older boot.
static const char kRobotLogs[] =
    "{\"boots\":[{\"bootId\":\"c71fcff371dd42e38bbdb597d4ec009f\",\"index\":0,\"logs\":["
    "{\"match\":false,\"modified\":\"2026-10-30T15:50:29Z\",\"name\":\"WPILIB_20261027_205333."
    "wpilog\","
    "\"path\":\"/home/systemcore/logs/"
    "WPILIB_20261027_205333.wpilog\",\"sizeBytes\":1614036,\"usb\":false},"
    "{\"match\":false,\"modified\":\"2026-10-30T15:50:29Z\",\"name\":\"WPILIB_20261026_225622."
    "wpilog\","
    "\"path\":\"/home/systemcore/logs/"
    "WPILIB_20261026_225622.wpilog\",\"sizeBytes\":767528,\"usb\":false},"
    "{\"match\":false,\"modified\":\"2026-10-30T15:50:29Z\",\"name\":\"WPILIB_20261029_192747."
    "wpilog\","
    "\"path\":\"/home/systemcore/logs/"
    "WPILIB_20261029_192747.wpilog\",\"sizeBytes\":31127,\"usb\":false},"
    "{\"match\":false,\"modified\":\"2025-10-13T17:47:52Z\",\"name\":\"WPILIB_TBD_949366294784dadf."
    "wpilog\","
    "\"path\":\"/home/systemcore/logs/"
    "WPILIB_TBD_949366294784dadf.wpilog\",\"sizeBytes\":272122,\"usb\":false}],"
    "\"start\":\"2025-10-13T16:25:47Z\"},"
    "{\"bootId\":\"aaaa\",\"index\":1,\"logs\":["
    "{\"match\":true,\"modified\":\"2026-12-01T00:00:00Z\",\"name\":\"WPILIB_20261201_000000."
    "wpilog\","
    "\"path\":\"/home/systemcore/logs/"
    "WPILIB_20261201_000000.wpilog\",\"sizeBytes\":1,\"usb\":false}],"
    "\"start\":\"2025-10-12T16:25:47Z\"}],\"supported\":true}";

// Feeds `text` the way the receive path does: in pieces of `piece` bytes, appended to a buffer from which the
// picker's finished prefix is dropped.
static void feed(RobotLogPicker &picker, const char *text, size_t piece) {
  char buf[768];
  size_t fill = 0;
  const size_t total = std::strlen(text);
  for (size_t at = 0; at < total && !picker.done();) {
    const size_t n = std::min(piece, std::min(total - at, sizeof(buf) - fill));
    std::memcpy(buf + fill, text + at, n);
    fill += n;
    at += n;
    const size_t used = picker.scan(buf, fill);
    std::memmove(buf, buf + used, fill - used);
    fill -= used;
  }
}

static void test_the_newest_log_of_this_boot_is_picked_however_the_reply_is_split(void) {
  for (size_t piece : {1u, 7u, 100u, 215u, 600u}) {
    RobotLogPicker picker;
    feed(picker, kRobotLogs, piece);
    TEST_ASSERT_TRUE(picker.done());
    TEST_ASSERT_TRUE(picker.have());
    // Same modified time on three: the greater name wins. The older boot's newer log is never considered.
    TEST_ASSERT_EQUAL_STRING("/home/systemcore/logs/WPILIB_20261029_192747.wpilog", picker.path());
  }
}

static void test_a_later_modified_time_beats_a_greater_name(void) {
  static const char kList[] =
      "{\"boots\":[{\"index\":0,\"logs\":["
      "{\"match\":false,\"modified\":\"2026-11-02T10:00:00Z\",\"name\":\"a.wpilog\",\"path\":\"/h/"
      "a.wpilog\","
      "\"sizeBytes\":1,\"usb\":false},"
      "{\"match\":false,\"modified\":\"2026-11-01T10:00:00Z\",\"name\":\"z.wpilog\",\"path\":\"/h/"
      "z.wpilog\","
      "\"sizeBytes\":1,\"usb\":false}],\"start\":\"x\"}],\"supported\":true}";
  RobotLogPicker picker;
  feed(picker, kList, 50);
  TEST_ASSERT_TRUE(picker.have());
  TEST_ASSERT_EQUAL_STRING("/h/a.wpilog", picker.path());
}

static void test_no_logs_unsupported_and_unsafe_paths_pick_nothing(void) {
  RobotLogPicker none;
  feed(none, "{\"boots\":[{\"index\":0,\"logs\":[],\"start\":\"x\"}],\"supported\":true}", 10);
  TEST_ASSERT_TRUE(none.done());
  TEST_ASSERT_FALSE(none.have());

  RobotLogPicker unsupported;
  feed(unsupported, "{\"boots\":[],\"supported\":false}", 10);
  TEST_ASSERT_FALSE(unsupported.have());

  // A path that would need JSON escaping (or could break out of the request body) is never sent back.
  RobotLogPicker unsafe;
  feed(unsafe,
       "{\"boots\":[{\"index\":0,\"logs\":[{\"match\":false,\"modified\":\"2026-11-02T10:00:00Z\","
       "\"name\":\"x\",\"path\":\"/h/a\\\"b.wpilog\",\"sizeBytes\":1,\"usb\":false},"
       "{\"match\":false,\"modified\":\"2026-11-01T10:00:00Z\",\"name\":\"y\",\"path\":\"/h/a "
       "b.wpilog\","
       "\"sizeBytes\":1,\"usb\":false}],\"start\":\"x\"}]}",
       30);
  TEST_ASSERT_FALSE(unsafe.have());

  RobotLogPicker given_up;
  given_up.give_up();
  TEST_ASSERT_TRUE(given_up.done());
  TEST_ASSERT_FALSE(given_up.have());
}

static void test_the_generate_request_opts_a_robot_log_in_only_when_given_one(void) {
  char req[512];
  size_t n = build_generate_request(req, sizeof(req), "172.30.0.1",
                                    "/home/systemcore/logs/WPILIB_20261029_192747.wpilog");
  TEST_ASSERT_TRUE(n > 0);
  const char *body = std::strstr(req, "\r\n\r\n") + 4;
  TEST_ASSERT_NOT_NULL(
      std::strstr(body, "\"robotLogs\":[\"/home/systemcore/logs/WPILIB_20261029_192747.wpilog\"]"));
  TEST_ASSERT_NOT_NULL(std::strstr(body, "\"includeRobotProgram\":false"));
  char want[32];
  std::snprintf(want, sizeof(want), "Content-Length: %u\r\n",
                static_cast<unsigned>(std::strlen(body)));
  TEST_ASSERT_NOT_NULL(std::strstr(req, want));

  // No card, no robot log: the request is the one the board has always sent.
  n = build_generate_request(req, sizeof(req), "172.30.0.1");
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_NULL(std::strstr(req, "robotLogs"));

  n = build_robotlogs_request(req, sizeof(req), "172.30.0.1");
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_STRING(
      "GET /api/support/robotlogs HTTP/1.1\r\nHost: 172.30.0.1:4808\r\nConnection: close\r\n\r\n",
      req);
}

static void test_the_write_budget_allows_2_kb_or_10_ms_per_iteration(void) {
  WriteBudget b;
  b.begin(1000);
  TEST_ASSERT_EQUAL_UINT(0, b.allow(0, 1000));          // nothing pending
  TEST_ASSERT_EQUAL_UINT(100, b.allow(100, 1000));      // less than a slice
  TEST_ASSERT_EQUAL_UINT(2048, b.allow(100000, 1000));  // never more than the byte budget
  b.wrote(1460);
  TEST_ASSERT_EQUAL_UINT(588, b.allow(100000, 1001));  // the rest of it
  TEST_ASSERT_EQUAL_UINT(100, b.allow(100, 1001));
  b.wrote(588);
  TEST_ASSERT_EQUAL_UINT(0, b.allow(100000, 1001));  // spent
  b.begin(2000);                                     // the next iteration starts fresh
  TEST_ASSERT_EQUAL_UINT(2048, b.allow(5000, 2000));
}

static void test_the_write_budget_stops_after_10_ms_but_always_lets_the_first_slice_through(void) {
  WriteBudget b;
  b.begin(5000);
  TEST_ASSERT_EQUAL_UINT(500, b.allow(500, 5100));  // a late start still writes one slice
  b.wrote(500);
  TEST_ASSERT_EQUAL_UINT(1548, b.allow(5000, 5009));  // 9 ms in: more allowed
  TEST_ASSERT_EQUAL_UINT(0, b.allow(5000, 5010));     // 10 ms in: stop
  b.begin(5000);
  b.wrote(1);
  TEST_ASSERT_EQUAL_UINT(0, b.allow(5000, 5000 + 250));  // one slow SD write ate the iteration
}

static void test_the_write_budget_survives_the_clock_wrap(void) {
  WriteBudget b;
  b.begin(0xFFFFFFF0u);
  b.wrote(100);
  TEST_ASSERT_EQUAL_UINT(100, b.allow(100, 0xFFFFFFF5u));
  TEST_ASSERT_EQUAL_UINT(0, b.allow(100, 0x0000000Au));  // 26 ms later, across the wrap
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_requests_are_well_formed);
  RUN_TEST(test_head_collects_status_and_length_and_leaves_the_body);
  RUN_TEST(test_head_split_at_every_byte_gives_the_same_answer);
  RUN_TEST(test_head_waits_for_the_blank_line_and_rejects_garbage);
  RUN_TEST(test_head_longer_than_the_cap_is_bad_but_one_that_fits_is_not);
  RUN_TEST(test_json_fields_are_read_from_a_real_status_reply);
  RUN_TEST(test_a_fetch_runs_through_its_phases);
  RUN_TEST(test_a_short_download_fails);
  RUN_TEST(test_a_reported_bundle_error_and_a_zero_size_fail);
  RUN_TEST(test_timeouts);
  RUN_TEST(test_the_newest_log_of_this_boot_is_picked_however_the_reply_is_split);
  RUN_TEST(test_a_later_modified_time_beats_a_greater_name);
  RUN_TEST(test_no_logs_unsupported_and_unsafe_paths_pick_nothing);
  RUN_TEST(test_the_generate_request_opts_a_robot_log_in_only_when_given_one);
  RUN_TEST(test_a_failure_is_final_and_events_after_it_are_ignored);
  RUN_TEST(test_the_write_budget_allows_2_kb_or_10_ms_per_iteration);
  RUN_TEST(test_the_write_budget_stops_after_10_ms_but_always_lets_the_first_slice_through);
  RUN_TEST(test_the_write_budget_survives_the_clock_wrap);
  return UNITY_END();
}
