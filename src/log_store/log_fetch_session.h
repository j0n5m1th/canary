#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "log_store/log_store_layout.h"
#include "network/http_response_head.h"

// The pure half of fetching the Systemcore's support bundle (the limelight_supportbundle service on TCP
// 4808): the three HTTP requests, the response parsing, and the timing and outcome of one fetch. No
// lwIP and no clock of its own (every time is passed in), so it is host-tested
// (tests/log_store/test_log_fetch_session.cpp); log_fetch.cpp is the socket glue around it.
//
// The exchange: POST /api/support/generate -> {"jobId": ...}; poll GET /api/support/status/<id> until
// "state" is "done" (which also reports "sizeBytes" and "filename") or "error"; then ONE GET
// /api/support/download/<id> (the service deletes the job after it is served and ignores Range, so a
// failed download means starting over).
namespace log_fetch {

constexpr uint16_t kPort = 4808;
constexpr size_t kJobIdMax = 40;
constexpr size_t kNameMax = 64;

// ---- timing ---------------------------------------------------------------------------------------

constexpr uint32_t kConnectTimeoutMs = 5000;
constexpr uint32_t kRequestTimeoutMs = 8000;  // a status or generate exchange
constexpr uint32_t kStatusPollMs = 700;
constexpr uint32_t kGenerateTimeoutMs = 90000;  // from the generate request to "done"
constexpr uint32_t kDownloadStallMs = 10000;    // no bytes for this long
constexpr uint32_t kDownloadTotalMs = 20 * 60 * 1000;
constexpr uint32_t kFailureShowMs = 3000;
// Longer than the longest save ahead of this one should take (a download alone may run
// kDownloadTotalMs).
constexpr uint32_t kTurnTimeoutMs = 25 * 60 * 1000;

// ---- the write budget -----------------------------------------------------------------------------

// How much of the received download one main-loop iteration may write to storage (an SD write can block
// ~250 ms, a flash write tens of ms): up to kWriteBudgetBytes, and no new slice once kWriteBudgetMs has
// passed. The first slice of an iteration is always allowed, so the download makes progress however slow
// the card is.
constexpr uint32_t kWriteBudgetBytes = 2048;
constexpr uint32_t kWriteBudgetMs = 10;

class WriteBudget {
public:
  void begin(uint32_t now_ms) {
    start_ms_ = now_ms;
    used_ = 0;
  }
  // Of `pending` bytes waiting, how many may be written now (0: the budget is spent, wait for the
  // next iteration).
  size_t allow(size_t pending, uint32_t now_ms) const {
    if (used_ >= kWriteBudgetBytes || (used_ > 0 && now_ms - start_ms_ >= kWriteBudgetMs)) {
      return 0;
    }
    const size_t room = kWriteBudgetBytes - used_;
    return pending < room ? pending : room;
  }
  void wrote(size_t n) {
    used_ += static_cast<uint32_t>(n);
  }

private:
  uint32_t start_ms_ = 0;
  uint32_t used_ = 0;
};

// ---- requests -------------------------------------------------------------------------------------

// `robot_log_path` (a path from GET /api/support/robotlogs, or null) opts that one robot log into the bundle
// (the service adds a robotlogs.zip member); without it the request is the plain current-boot bundle. The
// path is only ever one that RobotLogPicker accepted, so it needs no JSON escaping.
inline size_t build_generate_request(char *out, size_t cap, const char *host,
                                     const char *robot_log_path = nullptr) {
  char body[256];
  int body_len;
  if (robot_log_path != nullptr && robot_log_path[0] != '\0') {
    body_len = std::snprintf(body, sizeof(body),
                             "{\"symptoms\":\"Saved from the Canary "
                             "board\",\"lastOccurred\":\"now\",\"includeDsLog\":false,"
                             "\"includeRobotProgram\":false,\"robotLogs\":[\"%s\"]}",
                             robot_log_path);
  } else {
    body_len = std::snprintf(body, sizeof(body),
                             "{\"symptoms\":\"Saved from the Canary "
                             "board\",\"lastOccurred\":\"now\",\"includeDsLog\":false}");
  }
  if (body_len <= 0 || static_cast<size_t>(body_len) >= sizeof(body)) {
    return 0;
  }
  const int n =
      std::snprintf(out, cap,
                    "POST /api/support/generate HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\n"
                    "Content-Type: application/json\r\nContent-Length: %u\r\n\r\n%s",
                    host, static_cast<unsigned>(kPort), static_cast<unsigned>(body_len), body);
  return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

// The list of robot logs the Systemcore can put in a bundle (OS builds with the opt-in feature).
inline size_t build_robotlogs_request(char *out, size_t cap, const char *host) {
  const int n = std::snprintf(
      out, cap, "GET /api/support/robotlogs HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\n\r\n",
      host, static_cast<unsigned>(kPort));
  return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

inline size_t build_get_request(char *out, size_t cap, const char *host, const char *what,
                                const char *job_id) {
  const int n = std::snprintf(
      out, cap, "GET /api/support/%s/%s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\n\r\n", what,
      job_id, host, static_cast<unsigned>(kPort));
  return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

// ---- responses ------------------------------------------------------------------------------------

// The fields of a response head the fetch uses.
struct Head {
  int status = 0;
  bool have_length = false;
  uint32_t content_length = 0;
};

// The one collector of a response head for every request of the fetch (robot-log list, generate, status,
// download): fed the bytes in whatever pieces TCP delivers them, it keeps no copy (the reader of
// network/http_response_head.h, the one HttpGet uses, matches as the bytes go by), and says how many
// bytes the head took so the caller can route the rest as body. What a status means (the robot-log list
// gives up quietly, everything else fails the fetch) stays with each request.
class HeadCollector {
public:
  // The longest head accepted, counted through the blank line; a longer one is Step::kBad. It bounds the
  // head only and is unrelated to the glue's body buffer (kRxCap in log_fetch.cpp), whatever their values.
  static constexpr size_t kHeadMax = 768;

  enum class Step : uint8_t {
    kNeedMore,  // every byte was taken; the blank line has not come yet
    kBad,       // not an HTTP/1.x status line, or no blank line within kHeadMax bytes
    kDone,      // the head is complete: head() is valid, the bytes after `*used` are body
  };

  // Consumes up to the end of the head. `*used` is how many of `data` were taken (all of them for
  // kNeedMore). Once kDone or kBad it consumes nothing and keeps answering the same.
  Step feed(const uint8_t *data, size_t len, size_t *used) {
    const size_t room = kHeadMax - seen_;
    const size_t n = http_head::feed(&reader_, data, len < room ? len : room);
    seen_ += n;
    *used = n;
    switch (reader_.state) {
      case http_head::State::kDone:
        return Step::kDone;
      case http_head::State::kBad:
        return Step::kBad;
      default:
        return seen_ >= kHeadMax ? Step::kBad : Step::kNeedMore;
    }
  }

  bool done() const {
    return reader_.state == http_head::State::kDone;
  }
  Head head() const {
    return Head{reader_.status, reader_.have_length, reader_.content_length};
  }

private:
  http_head::Reader reader_;
  size_t seen_ = 0;
};

// Finds `"key":` in a JSON object and returns the index just past the colon and spaces, or npos.
inline size_t json_value_at(const char *body, size_t len, const char *key) {
  const size_t klen = std::strlen(key);
  for (size_t i = 0; i + klen + 2 < len; ++i) {
    if (body[i] != '"' || std::strncmp(body + i + 1, key, klen) != 0 || body[i + 1 + klen] != '"')
      continue;
    size_t j = i + klen + 2;
    while (j < len && body[j] == ' ')
      ++j;
    if (j >= len || body[j] != ':')
      continue;
    ++j;
    while (j < len && body[j] == ' ')
      ++j;
    return j;
  }
  return static_cast<size_t>(-1);
}

// A string value; false if absent, not a string, or it does not fit. No escape handling: the values
// read here (job ids, states, file names) never carry one.
inline bool json_string(const char *body, size_t len, const char *key, char *out, size_t cap) {
  size_t j = json_value_at(body, len, key);
  if (j == static_cast<size_t>(-1) || j >= len || body[j] != '"')
    return false;
  ++j;
  size_t n = 0;
  while (j < len && body[j] != '"') {
    if (body[j] == '\\' || n + 1 >= cap)
      return false;
    out[n++] = body[j++];
  }
  if (j >= len)
    return false;
  out[n] = '\0';
  return true;
}

inline bool json_uint(const char *body, size_t len, const char *key, uint32_t *out) {
  size_t j = json_value_at(body, len, key);
  if (j == static_cast<size_t>(-1) || j >= len || body[j] < '0' || body[j] > '9')
    return false;
  uint64_t v = 0;
  for (; j < len && body[j] >= '0' && body[j] <= '9'; ++j) {
    v = v * 10 + static_cast<uint64_t>(body[j] - '0');
    if (v > 0xFFFFFFFFull)
      return false;
  }
  *out = static_cast<uint32_t>(v);
  return true;
}

// ---- choosing a robot log -----------------------------------------------------------------------------

constexpr size_t kLogPathMax = 128;
constexpr size_t kLogModifiedMax = 24;

// Picks the newest robot log of the CURRENT boot from the body of GET /api/support/robotlogs, which looks like
//   {"boots":[{"bootId":"..","index":0,"logs":[{"match":false,"modified":"2026-10-30T15:50:29Z",
//   "name":"WPILIB_20261029_192747.wpilog","path":"/home/systemcore/logs/WPILIB_20261029_192747.wpilog",
//   "sizeBytes":31127,"usb":false}, ...],"start":".."}, {older boots...}],"supported":true}
// (captured from a Systemcore). The list can be long (the service lists up to 20 per boot), so
// it is consumed in pieces: scan() takes the text collected so far and returns how much of it is finished
// with, and the caller keeps the rest and appends the next piece. Boot 0's logs end at its "start" key; the
// older boots after it are ignored. "Newest" is the latest "modified", ties going to the greater path
// (the file names carry a timestamp). A path with anything outside [A-Za-z0-9/._-], or too long, is never
// picked, so what is sent back in the generate request needs no escaping.
class RobotLogPicker {
public:
  size_t scan(const char *buf, size_t len) {
    static const char kObject[] = "{\"match\":";
    static const char kStart[] = "\"start\"";
    size_t pos = 0;
    while (!done_) {
      const char *obj = find(buf + pos, len - pos, kObject);
      const char *start = find(buf + pos, len - pos, kStart);
      if (start != nullptr && (obj == nullptr || start < obj)) {
        done_ = true;
        return len;
      }
      if (obj == nullptr) {
        // No object yet: keep a tail that could be the beginning of the next marker.
        const size_t keep = sizeof(kObject) - 1;
        return len > pos + keep ? len - keep : pos;
      }
      const char *end =
          static_cast<const char *>(std::memchr(obj, '}', static_cast<size_t>(buf + len - obj)));
      if (end == nullptr) {
        return static_cast<size_t>(obj - buf);  // the object is not all here yet
      }
      consider(obj, static_cast<size_t>(end - obj) + 1);
      pos = static_cast<size_t>(end - buf) + 1;
    }
    return len;
  }

  // The list cannot be read (an error reply, something that is not the list): nothing more is wanted.
  void give_up() {
    done_ = true;
  }
  bool done() const {
    return done_;
  }
  bool have() const {
    return have_;
  }
  const char *path() const {
    return path_;
  }

private:
  static const char *find(const char *hay, size_t len, const char *needle) {
    const size_t n = std::strlen(needle);
    for (size_t i = 0; i + n <= len; ++i) {
      if (std::memcmp(hay + i, needle, n) == 0) {
        return hay + i;
      }
    }
    return nullptr;
  }

  static bool safe_path(const char *p) {
    for (; *p != 0; ++p) {
      if (*p != '/' && !log_store::is_name_char(*p)) {
        return false;
      }
    }
    return true;
  }

  void consider(const char *obj, size_t len) {
    char modified[kLogModifiedMax];
    char path[kLogPathMax];
    if (!json_string(obj, len, "modified", modified, sizeof(modified)) ||
        !json_string(obj, len, "path", path, sizeof(path)) || !safe_path(path)) {
      return;
    }
    if (have_) {
      const int by_time = std::strcmp(modified, modified_);
      if (by_time < 0 || (by_time == 0 && std::strcmp(path, path_) <= 0)) {
        return;
      }
    }
    std::memcpy(modified_, modified, sizeof(modified_));
    std::memcpy(path_, path, sizeof(path_));
    have_ = true;
  }

  bool done_ = false;
  bool have_ = false;
  char modified_[kLogModifiedMax] = {};
  char path_[kLogPathMax] = {};
};

// ---- one fetch --------------------------------------------------------------------------------------

// What a failure was, for the line the menu shows. kOk is the absence of one: log_fetch_start() returns it
// when the fetch starts, and returns the reason right there when it refuses on the spot (kAlreadyRunning,
// kNoAddress, kRobotEnabled, kCameraActive, kStoreDisabled, kConnectFailed); log_fetch_failure() keeps
// reporting the failure of a fetch that ran and ended.
enum class Failure : uint8_t {
  kOk,
  kNoAddress,      // no Systemcore address yet, or USB not ready
  kConnectFailed,  // the service did not answer
  kRejected,       // an HTTP status other than 200 (507: the Systemcore's disk is full)
  kBadResponse,    // not the JSON or headers expected
  kBundleFailed,   // the Systemcore reported an error building the bundle
  kTooLarge,       // bigger than a record may be
  kStoreDisabled,  // this flash has no log region
  kWriteFailed,    // the flash write or erase failed
  kShortBody,      // the download ended early or its length disagreed
  kTimedOut,
  kRobotEnabled,    // the robot was enabled: nothing is asked of the Systemcore then
  kCameraActive,    // a camera view is up (it owns core 1 and the panel)
  kAlreadyRunning,  // a fetch is already running (only ever returned by a start, never recorded)
  kOtherSaving,     // another Canary's save never ended (log_turn.h)
};

enum class Phase : uint8_t {
  kIdle,
  kTurn,         // waiting for another Canary to finish saving (log_turn.h)
  kGenerating,   // POST /generate
  kWaiting,      // polling /status
  kPreparing,    // erasing the flash the bundle will go into
  kDownloading,  // the one GET /download
  kDone,
  kFailed,
};

inline const char *failure_text(Failure f) {
  switch (f) {
    case Failure::kNoAddress:
      return "No Systemcore address yet";
    case Failure::kConnectFailed:
      return "Couldn't reach the Systemcore";
    case Failure::kRejected:
      return "The Systemcore refused";
    case Failure::kBadResponse:
      return "Unexpected reply";
    case Failure::kBundleFailed:
      return "The Systemcore couldn't build it";
    case Failure::kTooLarge:
      return "Bundle too large to keep";
    case Failure::kStoreDisabled:
      return "No room for logs on this board";
    case Failure::kWriteFailed:
      return "Couldn't write to the board";
    case Failure::kShortBody:
      return "The download was cut short";
    case Failure::kTimedOut:
      return "The Systemcore took too long";
    case Failure::kRobotEnabled:
      return "The robot was enabled";
    case Failure::kOtherSaving:
      return "Another Canary is saving";
    case Failure::kCameraActive:
      return "Close the camera view first";
    case Failure::kAlreadyRunning:
      return "A save is already running";
    case Failure::kOk:
      break;
  }
  return "";
}

class Session {
public:
  void begin(uint32_t now_ms) {
    *this = Session();
    phase_ = Phase::kGenerating;
    started_ms_ = now_ms;
    phase_ms_ = now_ms;
  }

  // Held back until it is this Board's turn: nothing has been asked of the Systemcore yet.
  void wait_turn() {
    if (phase_ == Phase::kGenerating)
      phase_ = Phase::kTurn;
  }

  // The turn came; the generate request goes out, and its time limit starts here.
  void on_turn(uint32_t now_ms) {
    if (phase_ != Phase::kTurn)
      return;
    phase_ = Phase::kGenerating;
    started_ms_ = now_ms;
    phase_ms_ = now_ms;
  }

  void fail(Failure why, uint32_t now_ms) {
    if (phase_ == Phase::kDone || phase_ == Phase::kFailed)
      return;
    phase_ = Phase::kFailed;
    failure_ = why;
    phase_ms_ = now_ms;
  }

  // The generate reply carried this job id.
  void on_generated(const char *job_id, uint32_t now_ms) {
    if (phase_ != Phase::kGenerating)
      return;
    std::snprintf(job_, sizeof(job_), "%s", job_id);
    phase_ = Phase::kWaiting;
    phase_ms_ = now_ms;
    next_poll_ms_ = now_ms + kStatusPollMs;
  }

  enum class Status : uint8_t { kQueued, kRunning, kDone, kError };

  // A status reply. For "done", `size` and `name` say what to expect.
  void on_status(Status s, uint32_t size, const char *name, uint32_t now_ms) {
    if (phase_ != Phase::kWaiting)
      return;
    next_poll_ms_ = now_ms + kStatusPollMs;
    if (s == Status::kError) {
      fail(Failure::kBundleFailed, now_ms);
    } else if (s == Status::kDone) {
      if (size == 0) {
        fail(Failure::kBadResponse, now_ms);
        return;
      }
      size_ = size;
      std::snprintf(name_, sizeof(name_), "%s", name);
      phase_ = Phase::kPreparing;
      phase_ms_ = now_ms;
    }
  }

  // The flash is ready; the download starts.
  void on_prepared(uint32_t now_ms) {
    if (phase_ != Phase::kPreparing)
      return;
    phase_ = Phase::kDownloading;
    phase_ms_ = now_ms;
    last_byte_ms_ = now_ms;
  }

  void on_bytes(uint32_t n, uint32_t now_ms) {
    if (phase_ != Phase::kDownloading)
      return;
    received_ += n;
    last_byte_ms_ = now_ms;
  }

  // The body ended (the connection closed) with all `size_` bytes written and committed.
  void on_complete(uint32_t now_ms) {
    if (phase_ != Phase::kDownloading)
      return;
    if (received_ != size_) {
      fail(Failure::kShortBody, now_ms);
      return;
    }
    phase_ = Phase::kDone;
    phase_ms_ = now_ms;
  }

  // Once per poll: timeouts. A status poll is due when status_due() is true.
  void tick(uint32_t now_ms) {
    switch (phase_) {
      case Phase::kTurn:
        if (now_ms - started_ms_ >= kTurnTimeoutMs)
          fail(Failure::kOtherSaving, now_ms);
        break;
      case Phase::kGenerating:
      case Phase::kWaiting:
        if (now_ms - started_ms_ >= kGenerateTimeoutMs)
          fail(Failure::kTimedOut, now_ms);
        break;
      case Phase::kDownloading:
        if (now_ms - last_byte_ms_ >= kDownloadStallMs || now_ms - phase_ms_ >= kDownloadTotalMs)
          fail(Failure::kTimedOut, now_ms);
        break;
      default:
        break;
    }
  }

  bool status_due(uint32_t now_ms) const {
    return phase_ == Phase::kWaiting && static_cast<int32_t>(now_ms - next_poll_ms_) >= 0;
  }

  Phase phase() const {
    return phase_;
  }
  Failure failure() const {
    return failure_;
  }
  bool running() const {
    return phase_ != Phase::kIdle && phase_ != Phase::kDone && phase_ != Phase::kFailed;
  }
  const char *job() const {
    return job_;
  }
  const char *name() const {
    return name_;
  }
  uint32_t size() const {
    return size_;
  }
  uint32_t received() const {
    return received_;
  }

  // 0..100 across the whole fetch: building takes a few seconds, the download the rest.
  uint32_t percent() const {
    switch (phase_) {
      case Phase::kGenerating:
        return 0;
      case Phase::kWaiting:
        return 5;
      case Phase::kPreparing:
        return 20;
      case Phase::kDownloading:
        return size_ ? 25 + static_cast<uint32_t>(static_cast<uint64_t>(received_) * 75 / size_)
                     : 25;
      case Phase::kDone:
        return 100;
      default:
        return 0;
    }
  }

private:
  Phase phase_ = Phase::kIdle;
  Failure failure_ = Failure::kOk;
  uint32_t started_ms_ = 0;
  uint32_t phase_ms_ = 0;
  uint32_t next_poll_ms_ = 0;
  uint32_t last_byte_ms_ = 0;
  uint32_t size_ = 0;
  uint32_t received_ = 0;
  char job_[kJobIdMax] = {};
  char name_[kNameMax] = {};
};

}  // namespace log_fetch
