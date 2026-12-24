// src/log_store/log_fetch.cpp, the real file, through the fake lwIP: the saved-support-bundle
// download (generate, status, then one streamed GET) with a controllable log sink in place of the
// flash and SD stores.
//
// Nothing here opens a real connection: the "Systemcore" is the fake lwIP peer. The sink is a fake
// that can be slow (it advances the fake clock per write), fail, or refuse to commit.

#include <cstdio>
#include <cstring>
#include <vector>

#include "robot_contact/robot_contact.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "http_client_fixture.h"
#include "lwip/tcp.h"
#include "log_store/log_fetch.h"
#include "log_store/log_sink.h"
#include "log_store/log_store.h"
#include "log_store/log_turn.h"
#include "nt4/networktables_ws.h"
#include "unity.h"

#define SERVER_IP_TEXT "10.0.0.2"
#define BUNDLE_PORT 4808

using log_fetch::Failure;
using log_fetch::Phase;

// ---- the fake sink --------------------------------------------------------------------------------

namespace {
struct Sink {
  bool enabled;
  bool busy;
  bool commit_ok;
  uint32_t write_cost_ms;      // the fake clock advances this much per log_sink_write()
  unsigned fail_write_number;  // 1-based; 0 = never
  unsigned writes;
  unsigned commits;
  unsigned aborts;
  unsigned begins;
  uint32_t declared_len;
  std::vector<uint8_t> data;
  std::vector<size_t> write_sizes;
};
}  // namespace

static Sink s_sink;
static bool s_keeps_awake;
static bool s_on_sd;  // a card in the slot: the fetch asks for the robot log list first
static const char *s_server_ip;

// The turn (log_turn.cpp has its own test): granted unless a test holds it back.
static bool s_turn_free;
static unsigned s_claims;
static bool s_claimed;
namespace log_turn {
void claim(uint32_t) {
  ++s_claims;
  s_claimed = true;
}
bool granted(uint32_t) {
  return s_claimed && s_turn_free;
}
void release() {
  s_claimed = false;
}
}  // namespace log_turn
static void sink_reset(void) {
  s_sink.enabled = true;
  s_on_sd = false;
  s_sink.busy = false;
  s_sink.commit_ok = true;
  s_sink.write_cost_ms = 0;
  s_sink.fail_write_number = 0;
  s_sink.writes = 0;
  s_sink.commits = 0;
  s_sink.aborts = 0;
  s_sink.begins = 0;
  s_sink.declared_len = 0;
  s_sink.data.clear();
  s_sink.write_sizes.clear();
}

extern "C" {
const char *nt4_server_ip(void) {
  return s_server_ip;
}
}

// The page manager's answer (registered in world_reset()): true means a camera page is up.
static bool camera_busy_probe(void) {
  return s_keeps_awake;
}
uint8_t log_store_died_stage() {
  return 0;
}

bool log_sink_on_sd() {
  return s_on_sd;
}
bool log_sink_enabled() {
  return s_sink.enabled;
}
void log_sink_refresh() {}
size_t log_sink_count() {
  return 0;
}
uint32_t log_sink_free_kb() {
  return 1000;
}
LogStoreBegin log_sink_begin(const char *, uint32_t payload_len) {
  ++s_sink.begins;
  s_sink.declared_len = payload_len;
  s_sink.busy = true;
  return LogStoreBegin::kOk;
}
bool log_sink_prepare_step() {
  return true;
}
bool log_sink_write(const uint8_t *data, size_t len) {
  ++s_sink.writes;
  fake_clock_advance_ms(s_sink.write_cost_ms);
  if (s_sink.fail_write_number != 0 && s_sink.writes == s_sink.fail_write_number) {
    return false;
  }
  s_sink.data.insert(s_sink.data.end(), data, data + len);
  s_sink.write_sizes.push_back(len);
  return true;
}
bool log_sink_commit() {
  ++s_sink.commits;
  s_sink.busy = false;
  return s_sink.commit_ok;
}
void log_sink_abort() {
  ++s_sink.aborts;
  s_sink.busy = false;
}
bool log_sink_busy() {
  return s_sink.busy;
}
bool log_sink_failed() {
  return false;
}

// ---- fixtures ---------------------------------------------------------------------------------------

static const char kJobReply[] = "{\"jobId\":\"job1\"}";
static char s_request[512];

static void poll(void) {
  log_fetch_poll();
}

// A fetch that starts, and the main loop's next pass: with the turn free (the default here) that
// pass sends the first request.
static void start_ok(void) {
  TEST_ASSERT_EQUAL_INT((int)Failure::kOk, (int)log_fetch_start());
  poll();
}

static std::vector<uint8_t> make_body(size_t n) {
  std::vector<uint8_t> b(n);
  for (size_t i = 0; i < n; ++i) {
    b[i] = (uint8_t)(i * 7u + 3u);
  }
  return b;
}

static std::vector<uint8_t> download_head(const char *status_line, size_t content_length) {
  char h[160];
  const int n = snprintf(h, sizeof h,
                         "%s\r\nContent-Type: application/zip\r\nContent-Length: %u\r\n"
                         "Connection: close\r\n\r\n",
                         status_line, (unsigned)content_length);
  TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof h);
  return std::vector<uint8_t>(h, h + n);
}

// Ends whatever the last test left running (the robot being enabled stops a fetch) and starts over.
static void world_reset(void) {
  if (log_fetch_running()) {
    robot_contact::detail::g_locked = true;
    poll();
    robot_contact::detail::g_locked = false;
  }
  log_fetch_clear();
  fake_lwip_reset();
  fake_tusb_reset();
  fake_tusb_set_ready(1);
  sink_reset();
  robot_contact::detail::g_locked = false;
  s_keeps_awake = false;
  s_turn_free = true;
  s_claims = 0;
  log_fetch_set_camera_busy_probe(&camera_busy_probe);
  s_server_ip = SERVER_IP_TEXT;
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  world_reset();
}

void tearDown(void) {
  if (log_fetch_running()) {
    robot_contact::detail::g_locked = true;
    poll();
    robot_contact::detail::g_locked = false;
  }
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

static unsigned feed(struct tcp_pcb *pcb, const uint8_t *data, size_t len, size_t segment);

// One exchange of the generate/status protocol: the client connects, the peer answers `body` with 200
// (head and body in `segment`-byte pieces, so a piece can straddle the blank line) and closes.
static void answer_exchange(const char *expected_request_prefix, const char *body,
                            size_t segment = 0xFFFF) {
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      0, strncmp(s_request, expected_request_prefix, strlen(expected_request_prefix)), s_request);
  char response[512];
  const size_t n = http_response(response, sizeof response, "HTTP/1.1 200 OK", body);
  feed(pcb, reinterpret_cast<const uint8_t *>(response), n, segment);
  fake_tcp_peer_close(pcb);
}

// Runs a fetch up to the point where the download request has been sent: returns that pcb.
static struct tcp_pcb *start_download(uint32_t size) {
  start_ok();
  answer_exchange("POST /api/support/generate", kJobReply);
  TEST_ASSERT_EQUAL_INT(Phase::kWaiting, (int)log_fetch_phase());
  fake_clock_advance_ms(log_fetch::kStatusPollMs);
  poll();
  char status[160];
  snprintf(status, sizeof status,
           "{\"state\":\"done\",\"sizeBytes\":%u,\"filename\":\"bundle.zip\"}", (unsigned)size);
  answer_exchange("GET /api/support/status/job1", status);
  TEST_ASSERT_EQUAL_INT(Phase::kPreparing, (int)log_fetch_phase());
  poll();
  TEST_ASSERT_EQUAL_INT(Phase::kDownloading, (int)log_fetch_phase());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  TEST_ASSERT_EQUAL_INT(0, strncmp(s_request, "GET /api/support/download/job1", 30));
  TEST_ASSERT_EQUAL_UINT32(size, s_sink.declared_len);
  return pcb;
}

// Polls until `done` or the poll count runs out (the poll function is what drains a held chain).
static void settle(unsigned max_polls) {
  for (unsigned i = 0; i < max_polls && log_fetch_running(); ++i) {
    fake_clock_advance_ms(1);
    poll();
  }
}

// Delivers `len` bytes in segments of `segment` (a segment the client refuses with ERR_MEM is held by
// the fake, as lwIP would; the poll function runs and the segment is redelivered). Returns the number
// of ERR_MEM refusals. Stops early if the client closed the connection.
static unsigned feed(struct tcp_pcb *pcb, const uint8_t *data, size_t len, size_t segment) {
  unsigned refusals = 0;
  size_t off = 0;
  while (off < len && !fake_tcp_closed(pcb)) {
    const size_t n = (len - off < segment) ? len - off : segment;
    err_t r = fake_tcp_deliver(pcb, data + off, n, 0);
    off += n;
    unsigned guard = 0;
    while (r == ERR_MEM) {
      ++refusals;
      TEST_ASSERT_TRUE_MESSAGE(++guard < 50, "a refused chain was never accepted");
      fake_clock_advance_ms(1);
      poll();
      if (fake_tcp_closed(pcb)) {
        return refusals;
      }
      r = fake_tcp_redeliver_held(pcb);
    }
  }
  return refusals;
}

static void feed_vec(struct tcp_pcb *pcb, const std::vector<uint8_t> &v, size_t segment) {
  feed(pcb, v.data(), v.size(), segment);
}

static void assert_failed(Failure why) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(Phase::kFailed, (int)log_fetch_phase(), "fetch did not fail");
  TEST_ASSERT_EQUAL_INT(why, (int)log_fetch_failure());
}

// A body of `size` bytes, head and body fed in one stream, then the whole fetch finished.
static void assert_bundle_saved(const std::vector<uint8_t> &body) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(Phase::kDone, (int)log_fetch_phase(), "fetch did not finish");
  TEST_ASSERT_EQUAL_UINT(1, s_sink.commits);
  TEST_ASSERT_EQUAL_UINT(0, s_sink.aborts);
  TEST_ASSERT_EQUAL_UINT(body.size(), s_sink.data.size());
  TEST_ASSERT_EQUAL_INT(0, memcmp(body.data(), s_sink.data.data(), body.size()));
}

// The small replies (the robot log list, the generate job, the status) are parsed from s_rx once their body is
// all there, so how the bytes arrive must not matter: the same fetch, every reply delivered in `segment`-byte
// pieces, from one byte at a time to head and body in a single piece.
static const char kRobotLogList[] =
    "{\"boots\":[{\"index\":0,\"logs\":["
    "{\"match\":false,\"modified\":\"2026-11-01T10:00:00Z\",\"name\":\"a\","
    "\"path\":\"/h/a.wpilog\",\"sizeBytes\":1,\"usb\":false},"
    "{\"match\":false,\"modified\":\"2026-11-02T10:00:00Z\",\"name\":\"b\","
    "\"path\":\"/h/b.wpilog\",\"sizeBytes\":2,\"usb\":false}],\"start\":\"x\"},"
    "{\"index\":1,\"logs\":[]}],\"supported\":true}";

static void test_the_small_replies_are_accepted_in_any_segment_size(void) {
  static const size_t kSegments[] = {1, 3, 7, 61, 0xFFFF};
  const std::vector<uint8_t> body = make_body(700);
  for (size_t i = 0; i < sizeof kSegments / sizeof kSegments[0]; ++i) {
    const size_t segment = kSegments[i];
    char msg[64];
    snprintf(msg, sizeof msg, "segment size %u", (unsigned)segment);
    world_reset();
    s_on_sd = true;
    start_ok();
    answer_exchange("GET /api/support/robotlogs", kRobotLogList, segment);
    poll();
    answer_exchange("POST /api/support/generate", kJobReply, segment);
    // The newest log of boot 0 was picked, whatever the segmenting.
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_request, "\"robotLogs\":[\"/h/b.wpilog\"]"), msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(Phase::kWaiting, (int)log_fetch_phase(), msg);
    fake_clock_advance_ms(log_fetch::kStatusPollMs);
    poll();
    answer_exchange("GET /api/support/status/job1",
                    "{\"state\":\"done\",\"sizeBytes\":700,\"filename\":\"bundle.zip\"}", segment);
    TEST_ASSERT_EQUAL_INT_MESSAGE(Phase::kPreparing, (int)log_fetch_phase(), msg);
    poll();
    TEST_ASSERT_EQUAL_INT_MESSAGE(Phase::kDownloading, (int)log_fetch_phase(), msg);
    TEST_ASSERT_EQUAL_UINT32(700, s_sink.declared_len);
    struct tcp_pcb *pcb = fake_tcp_last_pcb();
    TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
    std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
    stream.insert(stream.end(), body.begin(), body.end());
    feed_vec(pcb, stream, segment);
    settle(2000);
    assert_bundle_saved(body);
  }
}

// ---- starts refused on the spot -------------------------------------------------------------------

// A start refused on the spot reports its reason from the call itself, immediately: the caller never
// has to read log_fetch_failure(), which belongs to the poll of a fetch that ran (and which a later
// start or clear() overwrites). The refusal is recorded as a failed fetch too, which is what the
// System menu's poll then shows.

static void test_a_start_refused_on_the_spot_returns_the_reason_from_the_call_itself(void) {
  s_server_ip = "";
  TEST_ASSERT_EQUAL_INT((int)Failure::kNoAddress, (int)log_fetch_start());
  assert_failed(Failure::kNoAddress);
  TEST_ASSERT_NULL(fake_tcp_last_pcb());

  world_reset();
  s_server_ip = "not an address";
  TEST_ASSERT_EQUAL_INT((int)Failure::kNoAddress, (int)log_fetch_start());
  assert_failed(Failure::kNoAddress);

  world_reset();
  fake_tusb_set_ready(0);
  TEST_ASSERT_EQUAL_INT((int)Failure::kNoAddress, (int)log_fetch_start());
  assert_failed(Failure::kNoAddress);

  world_reset();
  robot_contact::detail::g_locked =
      true;  // the robot is enabled: nothing is asked of the Systemcore then
  TEST_ASSERT_EQUAL_INT((int)Failure::kRobotEnabled, (int)log_fetch_start());
  assert_failed(Failure::kRobotEnabled);

  world_reset();
  s_keeps_awake = true;  // a camera view is up
  TEST_ASSERT_EQUAL_INT((int)Failure::kCameraActive, (int)log_fetch_start());
  assert_failed(Failure::kCameraActive);

  world_reset();
  s_sink.enabled = false;  // this flash has no log region
  TEST_ASSERT_EQUAL_INT((int)Failure::kStoreDisabled, (int)log_fetch_start());
  assert_failed(Failure::kStoreDisabled);
}

static void test_a_start_while_one_runs_returns_already_running_and_leaves_the_first_alone(void) {
  start_ok();
  TEST_ASSERT_EQUAL_INT(Phase::kGenerating, (int)log_fetch_phase());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  // The refusal and its reason come back from the call itself, immediately. The getter has nothing
  // to say (the running fetch has failed nothing): a caller that only consults it, or only later,
  // never learns this start was refused.
  TEST_ASSERT_EQUAL_INT((int)Failure::kAlreadyRunning, (int)log_fetch_start());
  TEST_ASSERT_EQUAL_INT((int)Failure::kOk, (int)log_fetch_failure());
  TEST_ASSERT_EQUAL_INT(Phase::kGenerating, (int)log_fetch_phase());
  TEST_ASSERT_TRUE(log_fetch_running());
  // And the running fetch is left alone: its one connection is still the only, open one.
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_EQUAL_PTR(pcb, fake_tcp_last_pcb());
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
}

// ---- today's behavior: the download, end to end -------------------------------------------------------

static void test_a_download_in_odd_segment_sizes_is_written_whole_and_committed_once(void) {
  static const size_t kSegments[] = {1, 7, 500, 1460, 100000};
  const std::vector<uint8_t> body = make_body(5000);
  for (size_t i = 0; i < sizeof kSegments / sizeof kSegments[0]; ++i) {
    world_reset();
    struct tcp_pcb *pcb = start_download((uint32_t)body.size());
    std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
    stream.insert(stream.end(), body.begin(), body.end());
    feed_vec(pcb, stream, kSegments[i]);
    settle(2000);
    char msg[64];
    snprintf(msg, sizeof msg, "segment size %u", (unsigned)kSegments[i]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(Phase::kDone, (int)log_fetch_phase(), msg);
    assert_bundle_saved(body);
    TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
    TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  }
}

static void test_the_download_request_goes_to_the_service_on_port_4808(void) {
  struct tcp_pcb *pcb = start_download(100);
  uint16_t port = 0;
  TEST_ASSERT_NOT_NULL(fake_tcp_connect_addr(pcb, &port));
  TEST_ASSERT_EQUAL_UINT16(BUNDLE_PORT, port);
  TEST_ASSERT_NOT_NULL(strstr(s_request, "Host: " SERVER_IP_TEXT ":4808"));
}

static void test_a_non_200_download_fails_and_discards_the_record(void) {
  struct tcp_pcb *pcb = start_download(4000);
  feed_vec(pcb, download_head("HTTP/1.1 507 Insufficient Storage", 4000), 0xFFFF);
  settle(100);
  assert_failed(Failure::kRejected);
  TEST_ASSERT_EQUAL_UINT(1, s_sink.aborts);
  TEST_ASSERT_EQUAL_UINT(0, s_sink.commits);
  TEST_ASSERT_EQUAL_UINT(0, s_sink.writes);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

static void test_a_content_length_that_disagrees_with_the_status_reply_fails(void) {
  struct tcp_pcb *pcb = start_download(4000);
  feed_vec(pcb, download_head("HTTP/1.1 200 OK", 3999), 0xFFFF);
  settle(100);
  assert_failed(Failure::kShortBody);
  TEST_ASSERT_EQUAL_UINT(1, s_sink.aborts);
  TEST_ASSERT_EQUAL_UINT(0, s_sink.writes);
}

static void test_a_body_cut_off_by_the_close_fails_and_discards_the_record(void) {
  const std::vector<uint8_t> body = make_body(3000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.begin() + 2000);
  feed_vec(pcb, stream, 1460);
  fake_tcp_peer_close(pcb);
  settle(100);
  assert_failed(Failure::kShortBody);
  TEST_ASSERT_EQUAL_UINT(1, s_sink.aborts);
  TEST_ASSERT_EQUAL_UINT(0, s_sink.commits);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

static void test_a_sink_write_failure_fails_the_fetch_and_discards_the_record(void) {
  const std::vector<uint8_t> body = make_body(6000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  s_sink.fail_write_number = 2;
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  feed_vec(pcb, stream, 1460);
  settle(100);
  assert_failed(Failure::kWriteFailed);
  TEST_ASSERT_EQUAL_UINT(1, s_sink.aborts);
  TEST_ASSERT_EQUAL_UINT(0, s_sink.commits);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

// tcp_abort() in the middle of a callback must be followed by ERR_ABRT; wherever the write fails (the
// callback itself, or later in the poll function) the client must leave nothing behind.
static void test_a_sink_write_failure_whose_close_has_to_abort_is_clean(void) {
  const std::vector<uint8_t> body = make_body(3000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  s_sink.fail_write_number = 1;
  fake_tcp_fail_next_close(ERR_MEM, 1);
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  const err_t r = fake_tcp_deliver(pcb, stream.data(), stream.size(), 0);
  TEST_ASSERT_TRUE_MESSAGE(r == ERR_OK || r == ERR_ABRT, "callback result after an abort");
  settle(100);
  assert_failed(Failure::kWriteFailed);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

static void test_bytes_past_the_declared_length_are_consumed_but_not_written(void) {
  const std::vector<uint8_t> body = make_body(1000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  const std::vector<uint8_t> extra = make_body(100);
  stream.insert(stream.end(), extra.begin(), extra.end());
  feed_vec(pcb, stream, 0xFFFF);
  settle(100);
  assert_bundle_saved(body);
}

static void test_a_close_right_behind_the_last_segment_still_commits(void) {
  const std::vector<uint8_t> body = make_body(2000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  feed_vec(pcb, stream, 1460);
  fake_tcp_peer_close(pcb);  // the FIN follows the last segment before the poll function ran
  settle(100);
  assert_bundle_saved(body);
}

static void test_a_reset_mid_download_fails_and_discards_the_record(void) {
  const std::vector<uint8_t> body = make_body(6000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.begin() + 1500);
  feed_vec(pcb, stream, 1460);
  fake_tcp_peer_reset(pcb);
  settle(100);
  assert_failed(Failure::kShortBody);
  TEST_ASSERT_EQUAL_UINT(1, s_sink.aborts);
}

static void test_a_silent_service_times_the_download_out_after_10_seconds(void) {
  struct tcp_pcb *pcb = start_download(4000);
  feed_vec(pcb, download_head("HTTP/1.1 200 OK", 4000), 0xFFFF);
  fake_clock_advance_ms(log_fetch::kDownloadStallMs - 1);
  poll();
  TEST_ASSERT_TRUE(log_fetch_running());
  fake_clock_advance_ms(1);
  poll();
  assert_failed(Failure::kTimedOut);
  TEST_ASSERT_EQUAL_UINT(1, s_sink.aborts);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

static void test_the_robot_being_enabled_stops_the_download(void) {
  const std::vector<uint8_t> body = make_body(6000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.begin() + 1500);
  feed_vec(pcb, stream, 1460);
  robot_contact::detail::g_locked = true;
  poll();
  assert_failed(Failure::kRobotEnabled);
  TEST_ASSERT_EQUAL_UINT(1, s_sink.aborts);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

// A slow card is not a silent server: the stall timer counts bytes taken, and a slow write ends before
// the next poll checks it.
static void test_a_slow_card_does_not_look_like_a_silent_server(void) {
  const std::vector<uint8_t> body = make_body(14000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  s_sink.write_cost_ms = 3000;  // 10 writes: 30 s in all, three times the stall limit
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  feed_vec(pcb, stream, 1460);
  settle(2000);
  assert_bundle_saved(body);
}

static void test_one_write_longer_than_the_stall_limit_does_not_time_the_download_out(void) {
  const std::vector<uint8_t> body = make_body(3000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  s_sink.write_cost_ms = log_fetch::kDownloadStallMs + 2000;
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  feed_vec(pcb, stream, 1460);
  settle(2000);
  assert_bundle_saved(body);
}

// Abort paths with a chain that has been received and not yet consumed: nothing may leak (tearDown
// checks the fake's live pbuf count too).
static void test_every_abort_path_lets_go_of_a_chain_still_being_held(void) {
  const std::vector<uint8_t> body = make_body(6000);
  for (int path = 0; path < 5; ++path) {
    world_reset();
    struct tcp_pcb *pcb = start_download((uint32_t)body.size());
    feed_vec(pcb, download_head("HTTP/1.1 200 OK", body.size()), 0xFFFF);
    settle(5);
    // A two-node chain: with a slow sink the poll function cannot finish it in one pass.
    s_sink.write_cost_ms = 250;
    if (path == 0) {
      s_sink.fail_write_number = s_sink.writes + 2;  // the chain's second node
    }
    fake_tcp_deliver_chain(pcb, body.data(), 2920, 2920, 1460);
    char msg[32];
    snprintf(msg, sizeof msg, "path %d", path);
    switch (path) {
      case 0:  // the sink fails on the second write
        settle(5);
        assert_failed(Failure::kWriteFailed);
        break;
      case 1:  // the connection is reset under it
        fake_tcp_peer_reset(pcb);
        settle(5);
        assert_failed(Failure::kShortBody);
        break;
      case 2:  // nothing consumes it for longer than the stall limit
        fake_clock_advance_ms(log_fetch::kDownloadStallMs);
        poll();
        assert_failed(Failure::kTimedOut);
        break;
      case 3:  // the robot is enabled
        robot_contact::detail::g_locked = true;
        poll();
        assert_failed(Failure::kRobotEnabled);
        break;
      default:  // the service closes early
        fake_tcp_peer_close(pcb);
        settle(20);
        assert_failed(Failure::kShortBody);
        break;
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_lwip_leaks(), msg);
  }
}

// ---- H4: back-pressure ----------------------------------------------------------------------------------

// Head delivered and consumed, so the next segments are body.
static struct tcp_pcb *download_with_head_done(const std::vector<uint8_t> &body) {
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  feed_vec(pcb, download_head("HTTP/1.1 200 OK", body.size()), 0xFFFF);
  settle(5);
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  return pcb;
}

static void test_the_receive_callback_writes_nothing_to_the_sink(void) {
  const std::vector<uint8_t> body = make_body(3000);
  struct tcp_pcb *pcb = download_with_head_done(body);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, body.data(), 1460, 0));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_sink.writes, "a storage write inside the receive callback");
  poll();
  TEST_ASSERT_EQUAL_UINT(1, s_sink.writes);
}

static void test_a_second_chain_is_refused_with_err_mem_until_the_first_is_consumed(void) {
  const std::vector<uint8_t> body = make_body(4000);
  struct tcp_pcb *pcb = download_with_head_done(body);
  const unsigned acked0 = fake_tcp_acked_window(pcb);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, body.data(), 1460, 0));
  TEST_ASSERT_EQUAL_INT8_MESSAGE(ERR_MEM, fake_tcp_deliver(pcb, body.data() + 1460, 1460, 0),
                                 "a second chain while one is pending must be refused");
  TEST_ASSERT_EQUAL_UINT(1460, fake_tcp_held_bytes(pcb));
  // Nothing consumed yet, so nothing acknowledged: the window stays closed on both chains.
  TEST_ASSERT_EQUAL_UINT(acked0, fake_tcp_acked_window(pcb));
  TEST_ASSERT_EQUAL_UINT(2920, fake_tcp_unacked_delivered(pcb));
  // Still full: a redelivery before the poll function ran is refused again, keeping the same chain.
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, fake_tcp_redeliver_held(pcb));
  TEST_ASSERT_EQUAL_UINT(1460, fake_tcp_held_bytes(pcb));

  poll();  // the first chain is consumed and acknowledged
  TEST_ASSERT_EQUAL_UINT(acked0 + 1460, fake_tcp_acked_window(pcb));
  TEST_ASSERT_EQUAL_UINT(1460, fake_tcp_unacked_delivered(pcb));  // == the chain lwIP still holds
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_redeliver_held(pcb));
  poll();
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  TEST_ASSERT_EQUAL_UINT(2920, s_sink.data.size());
  TEST_ASSERT_EQUAL_INT(0, memcmp(body.data(), s_sink.data.data(), 2920));
}

static void test_each_slice_is_acknowledged_when_it_is_written_not_before(void) {
  const std::vector<uint8_t> body = make_body(6000);
  struct tcp_pcb *pcb = download_with_head_done(body);
  const unsigned acked0 = fake_tcp_acked_window(pcb);
  // One chain of two 1460-byte nodes: more than one iteration's 2 KB budget.
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver_chain(pcb, body.data(), 2920, 2920, 1460));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(acked0, fake_tcp_acked_window(pcb),
                                 "tcp_recved() ahead of consumption");
  poll();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(2048, s_sink.data.size(), "one poll writes at most 2 KB");
  TEST_ASSERT_EQUAL_UINT(acked0 + 2048, fake_tcp_acked_window(pcb));
  TEST_ASSERT_EQUAL_UINT(2920 - 2048, fake_tcp_unacked_delivered(pcb));
  poll();
  TEST_ASSERT_EQUAL_UINT(2920, s_sink.data.size());
  TEST_ASSERT_EQUAL_UINT(acked0 + 2920, fake_tcp_acked_window(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  TEST_ASSERT_EQUAL_INT(0, memcmp(body.data(), s_sink.data.data(), 2920));
}

static void test_a_slow_sink_is_written_once_per_poll(void) {
  const std::vector<uint8_t> body = make_body(6000);
  struct tcp_pcb *pcb = download_with_head_done(body);
  s_sink.write_cost_ms = 250;  // an SD card busy-wait
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver_chain(pcb, body.data(), 2920, 2920, 1460));
  const unsigned before = s_sink.writes;
  poll();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(before + 1, s_sink.writes,
                                 "a second 250 ms write inside one poll budget");
  poll();
  TEST_ASSERT_EQUAL_UINT(before + 2, s_sink.writes);
  TEST_ASSERT_EQUAL_UINT(2920, s_sink.data.size());
}

static void test_the_commit_happens_from_the_poll_function_after_the_last_slice(void) {
  const std::vector<uint8_t> body = make_body(1000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, stream.data(), stream.size(), 0));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_sink.commits, "a commit inside the receive callback");
  TEST_ASSERT_TRUE(log_fetch_running());
  poll();
  assert_bundle_saved(body);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

static void test_a_whole_bundle_arrives_intact_through_the_refusals(void) {
  const std::vector<uint8_t> body = make_body(30000);
  struct tcp_pcb *pcb = start_download((uint32_t)body.size());
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  const unsigned refusals = feed(pcb, stream.data(), stream.size(), 1460);
  TEST_ASSERT_TRUE_MESSAGE(refusals > 0, "no back-pressure was exercised");
  settle(200);
  assert_bundle_saved(body);
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

// tcp_output() failing transiently after a queued request is not a failed send: the bytes are in
// the pcb's queue and lwIP's timers deliver them, so the fetch continues (the request goes
// through the shared tcp_queue_request(), network/tcp_queue.h).
static void test_a_transient_output_error_on_a_request_does_not_fail_the_fetch(void) {
  start_ok();
  answer_exchange("POST /api/support/generate", kJobReply);
  TEST_ASSERT_EQUAL_INT(Phase::kWaiting, (int)log_fetch_phase());
  fake_clock_advance_ms(log_fetch::kStatusPollMs);
  poll();  // opens the status request
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  fake_tcp_fail_next_output(ERR_MEM, 1);  // the status GET's flush
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE_MESSAGE(log_fetch_running(), "a queued request was reported as a failed send");
  TEST_ASSERT_FALSE_MESSAGE(fake_tcp_closed(pcb), "the connection closed over a queued request");
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  static const char kStatusGet[] = "GET /api/support/status/job1";
  TEST_ASSERT_EQUAL_INT(0, strncmp(s_request, kStatusGet, sizeof kStatusGet - 1));
  // And the exchange completes normally: the reply arrives, the download follows, the bundle lands.
  char response[256];
  const size_t n = http_response(response, sizeof response, "HTTP/1.1 200 OK",
                                 "{\"state\":\"done\",\"sizeBytes\":1024,\"filename\":\"b.zip\"}");
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, n, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(Phase::kPreparing, (int)log_fetch_phase());
  poll();
  TEST_ASSERT_EQUAL_INT(Phase::kDownloading, (int)log_fetch_phase());
  struct tcp_pcb *dl = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(dl);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(dl));
  const std::vector<uint8_t> body = make_body(1024);
  std::vector<uint8_t> stream = download_head("HTTP/1.1 200 OK", body.size());
  stream.insert(stream.end(), body.begin(), body.end());
  feed_vec(dl, stream, 1460);
  settle(200);
  assert_bundle_saved(body);
}

// Two Canaries asking at once lose one bundle (the service holds one job), so a fetch waits its turn.
static void test_nothing_is_asked_of_the_systemcore_until_it_is_this_boards_turn(void) {
  s_turn_free = false;
  start_ok();
  TEST_ASSERT_EQUAL_UINT(1, s_claims);
  for (int i = 0; i < 100; ++i) {
    fake_clock_advance_ms(1000);  // far past the generate time limit, which has not started
    poll();
  }
  TEST_ASSERT_EQUAL_INT(Phase::kTurn, (int)log_fetch_phase());
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  s_turn_free = true;
  poll();
  TEST_ASSERT_EQUAL_INT(Phase::kGenerating, (int)log_fetch_phase());
  answer_exchange("POST /api/support/generate", kJobReply);
  TEST_ASSERT_EQUAL_INT(Phase::kWaiting, (int)log_fetch_phase());
  TEST_ASSERT_TRUE(s_claimed);
}

static void test_the_turn_is_given_up_however_the_fetch_ends(void) {
  start_ok();
  poll();
  robot_contact::detail::g_locked = true;
  poll();  // fails
  poll();
  TEST_ASSERT_FALSE(s_claimed);
}

static void test_a_turn_that_never_comes_fails_the_fetch(void) {
  s_turn_free = false;
  start_ok();
  fake_clock_advance_ms(log_fetch::kTurnTimeoutMs);
  poll();
  assert_failed(Failure::kOtherSaving);
  poll();
  TEST_ASSERT_FALSE(s_claimed);
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_asked_of_the_systemcore_until_it_is_this_boards_turn);
  RUN_TEST(test_the_turn_is_given_up_however_the_fetch_ends);
  RUN_TEST(test_a_turn_that_never_comes_fails_the_fetch);
  RUN_TEST(test_the_small_replies_are_accepted_in_any_segment_size);
  RUN_TEST(test_a_start_refused_on_the_spot_returns_the_reason_from_the_call_itself);
  RUN_TEST(test_a_start_while_one_runs_returns_already_running_and_leaves_the_first_alone);
  RUN_TEST(test_a_download_in_odd_segment_sizes_is_written_whole_and_committed_once);
  RUN_TEST(test_the_download_request_goes_to_the_service_on_port_4808);
  RUN_TEST(test_a_non_200_download_fails_and_discards_the_record);
  RUN_TEST(test_a_content_length_that_disagrees_with_the_status_reply_fails);
  RUN_TEST(test_a_body_cut_off_by_the_close_fails_and_discards_the_record);
  RUN_TEST(test_a_sink_write_failure_fails_the_fetch_and_discards_the_record);
  RUN_TEST(test_a_sink_write_failure_whose_close_has_to_abort_is_clean);
  RUN_TEST(test_bytes_past_the_declared_length_are_consumed_but_not_written);
  RUN_TEST(test_a_close_right_behind_the_last_segment_still_commits);
  RUN_TEST(test_a_reset_mid_download_fails_and_discards_the_record);
  RUN_TEST(test_a_silent_service_times_the_download_out_after_10_seconds);
  RUN_TEST(test_the_robot_being_enabled_stops_the_download);
  RUN_TEST(test_a_slow_card_does_not_look_like_a_silent_server);
  RUN_TEST(test_one_write_longer_than_the_stall_limit_does_not_time_the_download_out);
  RUN_TEST(test_every_abort_path_lets_go_of_a_chain_still_being_held);
  RUN_TEST(test_the_receive_callback_writes_nothing_to_the_sink);
  RUN_TEST(test_a_second_chain_is_refused_with_err_mem_until_the_first_is_consumed);
  RUN_TEST(test_each_slice_is_acknowledged_when_it_is_written_not_before);
  RUN_TEST(test_a_slow_sink_is_written_once_per_poll);
  RUN_TEST(test_the_commit_happens_from_the_poll_function_after_the_last_slice);
  RUN_TEST(test_a_whole_bundle_arrives_intact_through_the_refusals);
  RUN_TEST(test_a_transient_output_error_on_a_request_does_not_fail_the_fetch);
  return UNITY_END();
}
