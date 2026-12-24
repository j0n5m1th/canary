#include "lwip_tcp_close.h"
#include "uptime_ms.h"
#include "log_store/log_fetch.h"

#include <cstdio>
#include <cstring>

#include "pico/stdlib.h"
#include "tusb.h"

#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"

#include "robot_contact/robot_contact.h"
#include "network/tcp_queue.h"
#include "debug_log.h"
#include "log_store/log_sink.h"
#include "log_store/log_turn.h"
#include "log_store/log_store.h"
#include "nt4/networktables_ws.h"

namespace {

using log_fetch::Failure;
using log_fetch::Phase;

enum class Request : uint8_t { kNone, kRobotLogs, kGenerate, kStatus, kDownload };

log_fetch::Session s_session;
// With a card in the slot a fetch first asks the Systemcore for its robot logs and opts the newest one of this
// boot into the bundle (the Systemcore's opt-in robot-log feature). Any trouble with that step just means a
// bundle without a robot log: it never fails the fetch.
log_fetch::RobotLogPicker s_picker;
tcp_pcb *s_pcb = nullptr;
bool s_pcb_aborted = false;
Request s_request = Request::kNone;
ip4_addr_t s_address;
char s_host[16];
uint32_t s_request_ms = 0;

// The head of the current reply goes through s_head (it keeps no copy); s_rx holds what follows it: the whole
// body of a generate or status reply (about 350 bytes of JSON), or the robot-log list's unscanned tail.
// kRxCap bounds those body bytes only (a longer body is a bad response; a robot-log tail that fills it
// gives the list up); it is unrelated to HeadCollector::kHeadMax, which bounds the head.
constexpr size_t kRxCap = 768;
char s_rx[kRxCap];
size_t s_rx_len = 0;
log_fetch::HeadCollector s_head;
bool s_committed = false;

// The download's received data waits here, unconsumed and unacknowledged, until log_fetch_poll() writes it
// to storage in budgeted slices (a card write can block ~250 ms: never inside the lwIP callback). At most
// one chain: a second one is refused with ERR_MEM and lwIP keeps and redelivers it. Each chain is one
// segment (a PBUF_POOL node of 1516 bytes), so at most 2 of the 8 pool nodes are tied up (this one and
// lwIP's refused one); the window (TCP_WND, 4 x MSS) stays closed on them until tcp_recved().
pbuf *s_held = nullptr;
size_t s_held_off = 0;    // bytes of the chain already consumed
bool s_fin_seen = false;  // the service closed; the poll finishes once the chain is drained

void drop_held() {
  if (s_held != nullptr) {
    pbuf_free(s_held);
    s_held = nullptr;
  }
  s_held_off = 0;
}

err_t callback_result() {
  return lwip_tcp_callback_result(s_pcb_aborted);
}

void close_pcb() {
  if (s_pcb != nullptr) {
    s_pcb_aborted = lwip_tcp_release(&s_pcb);
  }
}

void fail(Failure why) {
  close_pcb();
  drop_held();
  s_request = Request::kNone;
  if (s_session.phase() == Phase::kFailed || s_session.phase() == Phase::kDone) {
    return;
  }
  s_session.fail(why, uptime_ms());
  if (log_sink_busy()) {
    log_sink_abort();
  }
  debug_log_linef("[LogFetch] failed: %s", log_fetch::failure_text(why));
}

// The body of a generate or status reply, once the connection has closed.
void parse_reply_and_advance_request() {
  s_request = Request::kNone;
  if (!s_head.done()) {
    debug_log_linef("[LogFetch] unparsable reply");
    fail(Failure::kBadResponse);
    return;
  }
  const int status = s_head.head().status;
  if (status != 200) {
    debug_log_linef("[LogFetch] HTTP %d", status);
    fail(Failure::kRejected);
    return;
  }
  const char *body = s_rx;
  const size_t body_len = s_rx_len;
  const uint32_t t = uptime_ms();
  if (s_session.phase() == Phase::kGenerating) {
    char job[log_fetch::kJobIdMax];
    if (!log_fetch::json_string(body, body_len, "jobId", job, sizeof(job))) {
      fail(Failure::kBadResponse);
      return;
    }
    s_session.on_generated(job, t);
    debug_log_linef("[LogFetch] job %s", job);
    return;
  }
  char state[16];
  if (!log_fetch::json_string(body, body_len, "state", state, sizeof(state))) {
    fail(Failure::kBadResponse);
    return;
  }
  debug_log_linef("[LogFetch] status %s", state);
  if (std::strcmp(state, "error") == 0) {
    s_session.on_status(log_fetch::Session::Status::kError, 0, "", t);
  } else if (std::strcmp(state, "done") == 0) {
    uint32_t size = 0;
    char name[log_fetch::kNameMax];
    if (!log_fetch::json_uint(body, body_len, "sizeBytes", &size) ||
        !log_fetch::json_string(body, body_len, "filename", name, sizeof(name))) {
      fail(Failure::kBadResponse);
      return;
    }
    s_session.on_status(log_fetch::Session::Status::kDone, size, name, t);
    if (s_session.phase() == Phase::kPreparing) {
      switch (log_sink_begin(s_session.name(), s_session.size())) {
        case LogStoreBegin::kOk:
          break;
        case LogStoreBegin::kTooLarge:
          fail(Failure::kTooLarge);
          break;
        case LogStoreBegin::kDisabled:
          fail(Failure::kStoreDisabled);
          break;
        default:
          fail(Failure::kWriteFailed);
          break;
      }
    }
  } else {
    s_session.on_status(state[0] == 'r' ? log_fetch::Session::Status::kRunning
                                        : log_fetch::Session::Status::kQueued,
                        0, "", t);
  }
}

// Commits the record once every byte is in.
void finish_download() {
  close_pcb();
  s_request = Request::kNone;
  if (!log_sink_commit()) {
    fail(Failure::kWriteFailed);
    return;
  }
  s_committed = true;
  s_session.on_complete(uptime_ms());
  debug_log_linef("[LogFetch] done: %u bytes", (unsigned)s_session.size());
}

// The robot-log list is read in pieces (it can run to several KB and s_rx is 768 bytes): the head through
// s_head (a head that is bad or not a 200 gives up quietly), then the body goes through the picker, which
// says how much of what is collected it is finished with.
void take_robot_log_bytes(const uint8_t *data, size_t left) {
  if (s_picker.done()) {
    return;  // nothing more is needed: the rest of the reply is dropped
  }
  while (left > 0) {
    if (!s_head.done()) {
      size_t used = 0;
      const auto step = s_head.feed(data, left, &used);
      data += used;
      left -= used;
      if (step == log_fetch::HeadCollector::Step::kBad ||
          (step == log_fetch::HeadCollector::Step::kDone && s_head.head().status != 200)) {
        debug_log_linef("[LogFetch] robot logs: HTTP %d (no opt-in on this OS?)",
                        s_head.head().status);
        s_picker.give_up();
        return;
      }
      continue;
    }
    const size_t room = kRxCap - s_rx_len;
    const size_t n = left < room ? left : room;
    std::memcpy(s_rx + s_rx_len, data, n);
    s_rx_len += n;
    data += n;
    left -= n;
    const size_t used = s_picker.scan(s_rx, s_rx_len);
    if (used > 0) {
      std::memmove(s_rx, s_rx + used, s_rx_len - used);
      s_rx_len -= used;
    }
    if (s_picker.done()) {
      return;
    }
    if (s_rx_len >= kRxCap) {
      s_picker.give_up();
      return;
    }
  }
}

// A generate or status reply: the head through s_head (judged once the connection closes, in
// parse_reply_and_advance_request()), then the body collected whole.
void take_json_bytes(const uint8_t *data, size_t left) {
  if (!s_head.done()) {
    size_t used = 0;
    s_head.feed(data, left, &used);
    data += used;
    left -= used;
  }
  if (s_head.done()) {
    const size_t room = kRxCap - s_rx_len;
    const size_t n = left < room ? left : room;
    std::memcpy(s_rx + s_rx_len, data, n);
    s_rx_len += n;
  }
}

// The list has ended (or failed): the generate request follows from log_fetch_poll().
void finish_robot_logs() {
  close_pcb();
  s_request = Request::kNone;
  if (s_picker.have()) {
    debug_log_linef("[LogFetch] robot log for the bundle: %s", s_picker.path());
  } else {
    debug_log_linef("[LogFetch] no robot log to add");
  }
}

// A request that failed: the robot-log list is optional (the bundle goes ahead without a robot log), every
// other request ends the fetch.
void request_failed(Failure why) {
  if (s_request == Request::kRobotLogs) {
    finish_robot_logs();
  } else {
    fail(why);
  }
}

err_t on_recv(void *, tcp_pcb *pcb, pbuf *p, err_t err) {
  s_pcb_aborted = false;
  if (err != ERR_OK) {
    if (p != nullptr) {
      pbuf_free(p);
    }
    fail(Failure::kConnectFailed);
    return callback_result();
  }
  if (p == nullptr) {
    // The service closed the connection: the reply (or the download) is whole.
    if (s_request == Request::kDownload) {
      s_fin_seen = true;  // log_fetch_poll() decides once the held chain is consumed
    } else if (s_request == Request::kRobotLogs) {
      finish_robot_logs();  // the list is whole (or there was none): on to the generate request
    } else if (s_request != Request::kNone) {
      close_pcb();
      parse_reply_and_advance_request();
    }
    return callback_result();
  }
  const Request request = s_request;
  if (request == Request::kDownload) {
    if (s_held != nullptr) {
      return ERR_MEM;  // lwIP keeps the chain and redelivers it
    }
    s_held = p;
    s_held_off = 0;
    return ERR_OK;
  }
  for (pbuf *q = p; q != nullptr && request != Request::kNone; q = q->next) {
    const uint8_t *data = static_cast<const uint8_t *>(q->payload);
    if (request == Request::kRobotLogs) {
      take_robot_log_bytes(data, q->len);
    } else {
      take_json_bytes(data, q->len);
    }
  }
  const u16_t total = p->tot_len;
  pbuf_free(p);
  tcp_recved(pcb, total);
  return callback_result();
}

void on_error(void *, err_t err) {
  debug_log_linef("[LogFetch] tcp_err %d", (int)err);
  s_pcb = nullptr;  // lwIP has already freed it
  drop_held();
  if (s_request == Request::kRobotLogs) {
    s_request =
        Request::kNone;  // no robot log: the generate request follows (and reports its own trouble)
  } else if (s_request != Request::kNone) {
    fail(s_request == Request::kDownload ? Failure::kShortBody : Failure::kConnectFailed);
  }
}

err_t on_connected(void *, tcp_pcb *pcb, err_t err) {
  s_pcb_aborted = false;
  if (err != ERR_OK) {
    request_failed(Failure::kConnectFailed);
    return callback_result();
  }
  char request[448];
  size_t n = 0;
  switch (s_request) {
    case Request::kRobotLogs:
      n = log_fetch::build_robotlogs_request(request, sizeof(request), s_host);
      break;
    case Request::kGenerate:
      n = log_fetch::build_generate_request(request, sizeof(request), s_host,
                                            s_picker.have() ? s_picker.path() : nullptr);
      break;
    case Request::kStatus:
      n = log_fetch::build_get_request(request, sizeof(request), s_host, "status", s_session.job());
      break;
    case Request::kDownload:
      n = log_fetch::build_get_request(request, sizeof(request), s_host, "download",
                                       s_session.job());
      break;
    case Request::kNone:
      break;
  }
  if (n == 0 || tcp_queue_request(pcb, request, n) != ERR_OK) {
    request_failed(Failure::kConnectFailed);
    return callback_result();
  }
  return ERR_OK;
}

bool open_request(Request request) {
  drop_held();
  s_fin_seen = false;
  s_rx_len = 0;
  s_head = log_fetch::HeadCollector();
  s_request = request;
  s_request_ms = uptime_ms();
  s_pcb = tcp_new();
  if (s_pcb == nullptr) {
    s_request = Request::kNone;
    return false;
  }
  // Not on http_get: it acks every pbuf at once, but the download holds one unacked pbuf (ERR_MEM
  // back-pressure) until slow card writes consume it, and the robot-log list must not fail the
  // fetch. The full reasons, and camera_stream's, are in network/http_get.h.
  tcp_arg(s_pcb, nullptr);
  tcp_err(s_pcb, on_error);
  tcp_recv(s_pcb, on_recv);
  if (tcp_connect(s_pcb, reinterpret_cast<const ip_addr_t *>(&s_address), log_fetch::kPort,
                  on_connected) != ERR_OK) {
    tcp_abort(s_pcb);
    s_pcb = nullptr;
    s_request = Request::kNone;
    return false;
  }
  return true;
}

// Consumes the held chain: the head through s_head (nothing copied), then the body to storage in slices
// within the iteration's budget, acknowledging each slice as it is taken. When the chain is gone and the
// last byte is in, commits (here, not in the callback); if the service closed short, fails.
void drain_download(uint32_t t) {
  log_fetch::WriteBudget budget;
  budget.begin(t);
  while (s_held != nullptr) {
    pbuf *q = s_held;
    size_t skip = s_held_off;
    while (q != nullptr && skip >= q->len) {
      skip -= q->len;
      q = q->next;
    }
    if (q == nullptr) {
      drop_held();
      break;
    }
    const uint8_t *data = static_cast<const uint8_t *>(q->payload) + skip;
    size_t left = q->len - skip;
    size_t taken = 0;
    if (!s_head.done() && left > 0) {
      const auto step = s_head.feed(data, left, &taken);
      data += taken;
      left -= taken;
      if (step == log_fetch::HeadCollector::Step::kBad) {
        fail(Failure::kBadResponse);
        return;
      }
      if (step == log_fetch::HeadCollector::Step::kDone) {
        const log_fetch::Head head = s_head.head();
        if (head.status != 200) {
          fail(Failure::kRejected);
          return;
        }
        if (!head.have_length || head.content_length != s_session.size()) {
          debug_log_linef("[LogFetch] Content-Length %u, expected %u",
                          (unsigned)head.content_length, (unsigned)s_session.size());
          fail(Failure::kShortBody);
          return;
        }
      }
    }
    if (taken > 0) {
      tcp_recved(s_pcb, static_cast<u16_t>(taken));
      s_held_off += taken;
    }
    if (s_head.done() && left > 0) {
      const size_t remaining = s_session.size() - s_session.received();
      if (remaining == 0) {
        // Past the declared length: not part of the bundle.
        tcp_recved(s_pcb, static_cast<u16_t>(left));
        s_held_off += left;
      } else {
        const size_t want = left < remaining ? left : remaining;
        const size_t n = budget.allow(want, uptime_ms());
        if (n == 0) {
          return;  // the budget is spent: the rest waits for the next iteration
        }
        if (!log_sink_write(data, n)) {
          fail(Failure::kWriteFailed);
          return;
        }
        budget.wrote(n);
        s_session.on_bytes(static_cast<uint32_t>(n), uptime_ms());
        tcp_recved(s_pcb, static_cast<u16_t>(n));
        s_held_off += n;
      }
    }
    if (s_held_off >= s_held->tot_len) {
      drop_held();
    }
  }
  if (s_head.done() && s_session.received() == s_session.size() && !s_committed) {
    finish_download();
  } else if (s_fin_seen && !s_committed) {
    fail(Failure::kShortBody);
  }
}

}  // namespace

// The on-screen gate, registered by boot_sequence.cpp (see log_fetch.h): null until then, so a
// host test that registers nothing never has a camera page up.
static bool (*s_camera_busy_probe)(void) = nullptr;

void log_fetch_set_camera_busy_probe(bool (*probe)(void)) {
  s_camera_busy_probe = probe;
}

log_fetch::Failure log_fetch_start() {
  if (s_session.running()) {
    return Failure::kAlreadyRunning;  // the running fetch is left alone, getter included
  }
  s_committed = false;
  s_session.begin(uptime_ms());
  const char *ip = nt4_server_ip();
  if (ip[0] == '\0' || ip4addr_aton(ip, &s_address) != 1 || !tud_ready()) {
    fail(Failure::kNoAddress);
    return Failure::kNoAddress;
  }
  std::snprintf(s_host, sizeof(s_host), "%s", ip);
  if (!robot_contact::may_contact_robot()) {
    fail(Failure::kRobotEnabled);
    return Failure::kRobotEnabled;
  }
  if (s_camera_busy_probe != nullptr && s_camera_busy_probe()) {
    fail(Failure::kCameraActive);
    return Failure::kCameraActive;
  }
  log_sink_refresh();  // a card put in since boot
  if (!log_sink_enabled()) {
    debug_log_linef("[LogFetch] store off (died in init at stage %u)",
                    (unsigned)log_store_died_stage());
    fail(Failure::kStoreDisabled);
    return Failure::kStoreDisabled;
  }
  // One Canary at a time (log_turn.h): log_fetch_poll() sends the first request when it is ours.
  s_session.wait_turn();
  log_turn::claim(uptime_ms());
  debug_log_linef("[LogFetch] started against %s:%u (%s: %u saved, %u KB free%s)", s_host,
                  (unsigned)log_fetch::kPort, log_sink_on_sd() ? "SD card" : "flash",
                  (unsigned)log_sink_count(), (unsigned)log_sink_free_kb(),
                  log_sink_on_sd() ? "" : " of the region");
  return Failure::kOk;
}

void log_fetch_poll() {
  if (!s_session.running()) {
    log_turn::release();  // however the last one ended
    return;
  }
  // Read here, after log_triggers_poll() (which may have started this fetch and logged, ~8 ms): a time
  // read before it would be earlier than the request's own start stamp.
  const uint32_t t = uptime_ms();
  // Never disturb an enabled robot: the fetch stops the moment it is enabled.
  if (!robot_contact::may_contact_robot()) {
    fail(Failure::kRobotEnabled);
    return;
  }
  s_session.tick(t);
  if (s_session.phase() == Phase::kFailed) {
    close_pcb();
    drop_held();
    s_request = Request::kNone;
    if (log_sink_busy()) {
      log_sink_abort();
    }
    return;
  }
  if (s_session.phase() == Phase::kTurn) {
    if (!log_turn::granted(t)) {
      return;
    }
    s_session.on_turn(t);
    // A card holds the logs, and a bundle saved to it may carry the robot's newest log (asked for
    // first); without a card it is the plain bundle into the flash store, as it always was.
    s_picker = log_fetch::RobotLogPicker();
    if (!open_request(log_sink_on_sd() ? Request::kRobotLogs : Request::kGenerate)) {
      fail(Failure::kConnectFailed);
    }
    return;
  }
  // A generate or status exchange that has gone quiet.
  if (s_pcb != nullptr && s_request != Request::kDownload &&
      static_cast<int32_t>(t - s_request_ms) >=
          static_cast<int32_t>(log_fetch::kRequestTimeoutMs)) {
    if (s_request == Request::kRobotLogs) {
      debug_log_linef("[LogFetch] robot log list timed out");
      close_pcb();  // the bundle goes ahead without a robot log
      s_request = Request::kNone;
    } else {
      fail(Failure::kTimedOut);
      return;
    }
  }
  switch (s_session.phase()) {
    case Phase::kGenerating:
      // The robot-log step is over (or there was none): ask for the bundle.
      if (s_pcb == nullptr && s_request == Request::kNone && !open_request(Request::kGenerate)) {
        fail(Failure::kConnectFailed);
      }
      break;
    case Phase::kWaiting:
      if (s_pcb == nullptr && s_request == Request::kNone && s_session.status_due(t) &&
          !open_request(Request::kStatus)) {
        fail(Failure::kConnectFailed);
      }
      break;
    case Phase::kDownloading:
      drain_download(t);
      break;
    case Phase::kPreparing:
      if (log_sink_prepare_step()) {
        s_session.on_prepared(t);
        if (!open_request(Request::kDownload)) {
          fail(Failure::kConnectFailed);
        }
      } else if (log_sink_failed()) {
        fail(Failure::kWriteFailed);
      }
      if (s_session.phase() == Phase::kDownloading) {
        debug_log_linef("[LogFetch] flash ready, downloading %u bytes", (unsigned)s_session.size());
      }
      break;
    default:
      break;
  }
}

log_fetch::Phase log_fetch_phase() {
  return s_session.phase();
}

log_fetch::Failure log_fetch_failure() {
  return s_session.failure();
}

bool log_fetch_running() {
  return s_session.running();
}

uint32_t log_fetch_percent() {
  return s_session.percent();
}

void log_fetch_clear() {
  if (!s_session.running()) {
    s_session = log_fetch::Session();
  }
}
