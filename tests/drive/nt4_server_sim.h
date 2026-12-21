#pragma once

// A scripted NT4 SERVER for test_scripted_drive: reads a timeline (the text
// file tests/data/drive_scenario.txt, format below) and, as the test advances a
// hand-driven clock, hands the board's REAL receive path exactly what a WPILib /
// CTRE swerve robot program's server would send -- text-frame announce/unannounce
// JSON and msgpack binary frames [id, timestamp_us, type, value] -- through
// nt4_announce_apply_text_len() and nt4_binary_frame_apply(), the two functions
// networktables_ws.c calls for a WebSocket text/binary frame, plus the
// clock-sync pong handling the transport does after the binary frame.
//
// Header-only and free of LVGL/widget code: it knows topics and bytes, nothing
// about pages. The test (test_scripted_drive.cpp) owns the page/widget side.
//
// ---- Script format ---------------------------------------------------------
//
// One event per line: `<time_ms> <verb> <args...>`, time in ms since the start of
// the scenario, nondecreasing; `#` starts a comment. Verbs:
//
//   connect                          the board's NT4 session comes up (test-handled)
//   page <key>                       the displayed page changes, as a swipe or the
//                                    robot's /Canary/ActivePage write would (test-handled)
//   checkpoint <name>                the test's run_to("<name>") stops here (test-handled)
//   announce <id> <name> <type>      text frame: {"method":"announce",...}
//   unannounce <id> <name>           text frame: {"method":"unannounce",...}
//   clock_sync <rtt_ms>              the board's NT4.1 clock ping goes out now and
//                                    the server's pong comes back rtt_ms later
//   control <flag>...                publish /DriverStation/ControlWord (8 raw bytes);
//                                    flags: ds enabled estop fms auto teleop
//   bool <name> true|false           publish a boolean
//   streams <name> <element>...      publish a string[] (CameraServer streams)
//   stream <dur_ms> <hz> drive <x0> <y0> <heading_deg> <speed_mps> [omega_rad_s]
//                                    a robot driving at a constant body twist for
//                                    dur_ms, published every 1000/hz ms as
//                                    /DriveState/{Pose,Speeds,ModuleStates}. A topic
//                                    that is not announced right now is skipped.
//                                    `-` for x0/y0/heading continues where the
//                                    previous stream ended.
//   frame_order <pose|speeds|modules>x3
//                                    the record order inside each tick's frame
//   batch on|off                     one binary frame per tick (default) or one per record
//   inject garbage                   a frame with a bad record marker
//   inject truncated_pose            a Pose record cut off mid-payload
//   inject unknown_then_pose <x> <y> <deg>
//                                    a value for an id nobody announced, then a valid Pose
//   inject unsupported_then_pose <x> <y> <deg>
//                                    a record of a type the board cannot decode
//                                    (float), stepped over, then a valid Pose that applies
//   inject stale_id_pose <id> <x> <y> <deg>
//                                    a Pose record under an id (e.g. a just-unannounced
//                                    one), then a valid IsRedAlliance record
//
// Truth: every stream tick appends a Sample (the exact numbers sent, from closed
// form constant-twist kinematics) to history(), so a test can compare what the
// widgets show against what the "robot" actually published.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "fake_nt4_real_table.h"
#include "nt4_announce.h"
#include "nt4_binary_frame.h"
#include "nt4_clock_sync.h"

namespace drive {

// The server's clock runs this far ahead of the board's: a robot that has been up
// for ~2 hours when the board boots. The board must never mistake one for the other.
constexpr uint64_t kServerOffsetUs = 7000000000ull;
// A value is stamped this long before the board receives it.
constexpr uint64_t kPublishLatencyUs = 3000;
// The board's own clock starts here (ms) at scenario time 0.
constexpr uint32_t kBootMs = 1000;

constexpr const char *kControlWordTopic = "/DriverStation/ControlWord";
constexpr const char *kPoseTopic = "/DriveState/Pose";
constexpr const char *kSpeedsTopic = "/DriveState/Speeds";
constexpr const char *kModulesTopic = "/DriveState/ModuleStates";

// NT4 binary value type tags.
enum : int {
  kTypeBool = 0,
  kTypeDouble = 1,
  kTypeInt = 2,
  kTypeFloat = 3,
  kTypeString = 4,
  kTypeRaw = 5,
  kTypeStringArray = 20
};

using Bytes = std::vector<uint8_t>;

// ---- msgpack encoding (shortest forms, as a real server writes them) ----------------

inline void put_uint(Bytes &b, uint64_t v) {
  if (v < 0x80) {
    b.push_back(static_cast<uint8_t>(v));
    return;
  }
  int width = v <= 0xFF ? 1 : v <= 0xFFFF ? 2 : v <= 0xFFFFFFFFull ? 4 : 8;
  b.push_back(width == 1 ? 0xCC : width == 2 ? 0xCD : width == 4 ? 0xCE : 0xCF);
  for (int i = width - 1; i >= 0; --i) {
    b.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
}

inline void put_double(Bytes &b, double v) {
  uint64_t bits;
  std::memcpy(&bits, &v, sizeof(bits));
  b.push_back(0xCB);
  for (int i = 7; i >= 0; --i) {
    b.push_back(static_cast<uint8_t>(bits >> (8 * i)));
  }
}

inline void put_bin(Bytes &b, const uint8_t *data, size_t len) {
  b.push_back(0xC4);
  b.push_back(static_cast<uint8_t>(len));
  b.insert(b.end(), data, data + len);
}

inline void put_str(Bytes &b, const std::string &s) {
  if (s.size() < 32) {
    b.push_back(static_cast<uint8_t>(0xA0 | s.size()));
  } else {
    b.push_back(0xD9);
    b.push_back(static_cast<uint8_t>(s.size()));
  }
  b.insert(b.end(), s.begin(), s.end());
}

// The `[id, timestamp, type,` head of a record (the caller appends the value).
inline void put_record_head(Bytes &b, int64_t id, uint64_t timestamp_us, int type) {
  b.push_back(0x94);
  if (id < 0) {
    b.push_back(0xFF);  // -1: the clock-sync record
  } else {
    put_uint(b, static_cast<uint64_t>(id));
  }
  put_uint(b, timestamp_us);
  put_uint(b, static_cast<uint64_t>(type));
}

inline void put_le_doubles(uint8_t *out, std::initializer_list<double> values) {
  size_t i = 0;
  for (double v : values) {
    std::memcpy(out + 8 * i++, &v, sizeof(double));
  }
}

// ---- script ---------------------------------------------------------------------------

struct Event {
  uint32_t t_ms = 0;
  std::string verb;
  std::vector<std::string> args;
  int line = 0;
};

inline bool load_script(const char *path, std::vector<Event> *out, std::string *error) {
  FILE *f = std::fopen(path, "rb");
  if (f == nullptr) {
    *error = std::string("cannot open ") + path;
    return false;
  }
  std::string text;
  char buf[1024];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    text.append(buf, n);
  }
  std::fclose(f);

  std::istringstream lines(text);
  std::string line;
  int line_no = 0;
  uint32_t last_t = 0;
  while (std::getline(lines, line)) {
    ++line_no;
    const size_t hash = line.find('#');
    if (hash != std::string::npos) {
      line.erase(hash);
    }
    std::istringstream words(line);
    std::string first;
    if (!(words >> first)) {
      continue;
    }
    Event e;
    e.line = line_no;
    e.t_ms = static_cast<uint32_t>(std::strtoul(first.c_str(), nullptr, 10));
    if (!(words >> e.verb) || e.t_ms < last_t) {
      *error = "line " + std::to_string(line_no) + ": bad or out-of-order event";
      return false;
    }
    last_t = e.t_ms;
    std::string word;
    while (words >> word) {
      e.args.push_back(word);
    }
    out->push_back(e);
  }
  return true;
}

// ---- truth ----------------------------------------------------------------------------

struct Sample {
  uint32_t t_ms = 0;                 // scenario time the tick was sent
  double x = 0, y = 0, heading = 0;  // Pose2d: meters, meters, radians
  double vx = 0, vy = 0, omega = 0;  // ChassisVelocities (robot frame)
  double speed[4] = {};              // per module: signed m/s ...
  double angle[4] = {};              // ... and steer angle, radians
  uint8_t pose[24] = {};
  uint8_t speeds[24] = {};
  uint8_t modules[64] = {};
};

// The module layout the swerve widget assumes: 0 FL, 1 FR, 2 BL, 3 BR, +x forward, +y left.
constexpr double kModuleX[4] = {0.3, 0.3, -0.3, -0.3};
constexpr double kModuleY[4] = {0.3, -0.3, 0.3, -0.3};

struct Twist {
  double x0 = 0, y0 = 0, heading0 = 0;  // radians
  double speed = 0, omega = 0;
};

// Closed-form constant-twist pose after s seconds.
inline void pose_after(const Twist &tw, double s, double *x, double *y, double *h) {
  if (std::fabs(tw.omega) < 1e-9) {
    *x = tw.x0 + tw.speed * std::cos(tw.heading0) * s;
    *y = tw.y0 + tw.speed * std::sin(tw.heading0) * s;
    *h = tw.heading0;
    return;
  }
  const double theta = tw.heading0 + tw.omega * s;
  *x = tw.x0 + (tw.speed / tw.omega) * (std::sin(theta) - std::sin(tw.heading0));
  *y = tw.y0 - (tw.speed / tw.omega) * (std::cos(theta) - std::cos(tw.heading0));
  *h = theta;
}

inline Sample make_sample(const Twist &tw, double s, uint32_t t_ms) {
  Sample sm;
  sm.t_ms = t_ms;
  pose_after(tw, s, &sm.x, &sm.y, &sm.heading);
  sm.vx = tw.speed;
  sm.vy = 0.0;
  sm.omega = tw.omega;
  for (int i = 0; i < 4; ++i) {
    const double mvx = tw.speed - tw.omega * kModuleY[i];
    const double mvy = tw.omega * kModuleX[i];
    sm.speed[i] = std::hypot(mvx, mvy);
    sm.angle[i] = sm.speed[i] > 1e-9 ? std::atan2(mvy, mvx) : 0.0;
  }
  put_le_doubles(sm.pose, {sm.x, sm.y, sm.heading});
  put_le_doubles(sm.speeds, {sm.vx, sm.vy, sm.omega});
  for (int i = 0; i < 4; ++i) {
    put_le_doubles(sm.modules + 16 * i, {sm.speed[i], sm.angle[i]});
  }
  return sm;
}

// ---- the server -----------------------------------------------------------------------

class Server {
public:
  explicit Server(std::vector<Event> events) : events_(std::move(events)) {}

  // Verbs only the test can act on (connect, page, checkpoint): called when due.
  std::function<void(const Event &)> host_verb;

  // Everything the receive path counted, as networktables_ws.c keeps it.
  nt4_binary_frame_stats_t stats = {};
  uint32_t announcements = 0;
  uint32_t binary_frames = 0;
  uint32_t text_frames = 0;
  // One entry per `inject`: what the receive path counted before and after, and
  // whether nt4_binary_frame_apply() reported the frame as fully parsed.
  struct InjectResult {
    std::string kind;
    nt4_binary_frame_stats_t before;
    nt4_binary_frame_stats_t after;
    bool parsed_fully;
  };
  std::vector<InjectResult> injects;
  std::vector<std::string> errors;  // script problems found while running

  const std::vector<Sample> &history() const {
    return history_;
  }

  // Runs everything due at scenario time t_ms: events, then a stream tick, then
  // any pong. Call once per simulated millisecond with g_drive_clock_us already
  // set to the board's clock for that instant.
  void step(uint32_t t_ms) {
    now_ms_ = t_ms;
    while (next_ < events_.size() && events_[next_].t_ms <= t_ms) {
      run_event(events_[next_++]);
    }
    if (stream_active_ && t_ms >= next_tick_ms_ && t_ms < stream_end_ms_) {
      emit_tick(t_ms);
      next_tick_ms_ += period_ms_;
    }
    for (size_t i = 0; i < pongs_.size();) {
      if (t_ms >= pongs_[i].due_ms) {
        Bytes frame;
        put_record_head(frame, -1, pongs_[i].server_time_us, kTypeInt);
        put_uint(frame, pongs_[i].echoed_local_us);
        receive_binary(frame);
        pongs_.erase(pongs_.begin() + static_cast<long>(i));
      } else {
        ++i;
      }
    }
  }

  // The board's timestamp for a value it publishes right now, as the transport
  // computes it (networktables_ws.c: nt4_clock_sync_to_server_time(local_time_us())).
  static uint64_t board_publish_timestamp_us() {
    return nt4_clock_sync_to_server_time(g_drive_clock_us);
  }

  // The server's own clock reading for "now" (what a value published now is stamped with).
  static uint64_t server_stamp_now_us() {
    return g_drive_clock_us - kPublishLatencyUs + kServerOffsetUs;
  }

  bool is_announced(const std::string &name) const {
    return ids_.count(name) != 0;
  }

  // Feeds one binary frame to the real receive path, like the WebSocket layer.
  bool receive_binary(const Bytes &frame) {
    ++binary_frames;
    const bool ok = nt4_binary_frame_apply(frame.data(), frame.size(), &stats);
    if (stats.clock_sync_pong_seen) {
      nt4_clock_sync_on_pong(stats.clock_sync_server_time_us, stats.clock_sync_echoed_local_time_us,
                             g_drive_clock_us);
    }
    return ok;
  }

private:
  struct Pong {
    uint32_t due_ms;
    uint64_t server_time_us;
    uint64_t echoed_local_us;
  };

  void receive_text(const std::string &json) {
    ++text_frames;
    announcements += static_cast<uint32_t>(nt4_announce_apply_text_len(json.c_str(), json.size()));
  }

  void fail(const Event &e, const std::string &what) {
    errors.push_back("script line " + std::to_string(e.line) + " (" + e.verb + "): " + what);
  }

  int64_t id_of(const std::string &name) const {
    auto it = ids_.find(name);
    return it == ids_.end() ? -2 : static_cast<int64_t>(it->second);
  }

  void publish(const std::string &topic, int type, const std::function<void(Bytes &)> &value) {
    const int64_t id = id_of(topic);
    if (id < 0) {
      return;  // not announced (or evicted): a robot program has nothing to send
    }
    Bytes frame;
    put_record_head(frame, id, server_stamp_now_us(), type);
    value(frame);
    receive_binary(frame);
  }

  static double num(const std::string &s) {
    return std::strtod(s.c_str(), nullptr);
  }

  void run_event(const Event &e) {
    const auto &a = e.args;
    if (e.verb == "connect" || e.verb == "page" || e.verb == "checkpoint") {
      if (host_verb) {
        host_verb(e);
      }
    } else if (e.verb == "announce" && a.size() == 3) {
      receive_text("[{\"method\":\"announce\",\"params\":{\"id\":" + a[0] + ",\"name\":\"" + a[1] +
                   "\",\"type\":\"" + a[2] + "\",\"pubuid\":1,\"properties\":{}}}]");
      ids_[a[1]] = static_cast<uint32_t>(std::strtoul(a[0].c_str(), nullptr, 10));
    } else if (e.verb == "unannounce" && a.size() == 2) {
      receive_text("[{\"method\":\"unannounce\",\"params\":{\"id\":" + a[0] + ",\"name\":\"" +
                   a[1] + "\"}}]");
      ids_.erase(a[1]);
    } else if (e.verb == "clock_sync" && a.size() == 1) {
      const uint32_t rtt_ms = static_cast<uint32_t>(num(a[0]));
      // The ping carries the board's clock; the server stamps its pong with its own
      // clock at the half-way instant (symmetric delay, so the board's estimate is exact).
      nt4_clock_sync_note_ping_sent(g_drive_clock_us);
      pongs_.push_back(Pong{now_ms_ + rtt_ms,
                            g_drive_clock_us + (rtt_ms * 1000ull) / 2 + kServerOffsetUs,
                            g_drive_clock_us});
    } else if (e.verb == "control") {
      uint64_t word = 0;
      for (const std::string &flag : a) {
        if (flag == "enabled")
          word |= 1ull << 58;
        else if (flag == "estop")
          word |= 1ull << 59;
        else if (flag == "fms")
          word |= 1ull << 60;
        else if (flag == "ds")
          word |= 1ull << 61;
        else if (flag == "auto")
          word |= 1ull << 56;
        else if (flag == "teleop")
          word |= 2ull << 56;
        else
          fail(e, "unknown flag " + flag);
      }
      uint8_t raw[8];
      std::memcpy(raw, &word, sizeof(raw));
      publish(kControlWordTopic, kTypeRaw, [&](Bytes &b) { put_bin(b, raw, sizeof(raw)); });
    } else if (e.verb == "bool" && a.size() == 2) {
      publish(a[0], kTypeBool, [&](Bytes &b) { b.push_back(a[1] == "true" ? 0xC3 : 0xC2); });
    } else if (e.verb == "streams" && a.size() >= 2) {
      publish(a[0], kTypeStringArray, [&](Bytes &b) {
        b.push_back(static_cast<uint8_t>(0x90 | (a.size() - 1)));
        for (size_t i = 1; i < a.size(); ++i)
          put_str(b, a[i]);
      });
    } else if (e.verb == "stream" && (a.size() == 7 || a.size() == 8) && a[2] == "drive") {
      start_stream(e);
    } else if (e.verb == "frame_order" && a.size() == 3) {
      order_ = a;
    } else if (e.verb == "batch" && a.size() == 1) {
      batch_ = a[0] == "on";
    } else if (e.verb == "inject" && !a.empty()) {
      inject(e);
    } else {
      fail(e, "unknown verb or wrong argument count");
    }
  }

  void start_stream(const Event &e) {
    const auto &a = e.args;
    Twist tw;
    tw.x0 = a[3] == "-" ? end_x_ : num(a[3]);
    tw.y0 = a[4] == "-" ? end_y_ : num(a[4]);
    tw.heading0 = a[5] == "-" ? end_h_ : num(a[5]) * 3.14159265358979323846 / 180.0;
    tw.speed = num(a[6]);
    tw.omega = a.size() == 8 ? num(a[7]) : 0.0;
    twist_ = tw;
    stream_start_ms_ = e.t_ms;
    stream_end_ms_ = e.t_ms + static_cast<uint32_t>(num(a[0]));
    period_ms_ = static_cast<uint32_t>(1000.0 / num(a[1]) + 0.5);
    next_tick_ms_ = e.t_ms;
    stream_active_ = true;
    pose_after(tw, (stream_end_ms_ - stream_start_ms_) / 1000.0, &end_x_, &end_y_, &end_h_);
  }

  void emit_tick(uint32_t t_ms) {
    const Sample sm = make_sample(twist_, (t_ms - stream_start_ms_) / 1000.0, t_ms);
    history_.push_back(sm);

    Bytes batch;
    for (const std::string &which : order_) {
      const char *topic = which == "pose"     ? kPoseTopic
                          : which == "speeds" ? kSpeedsTopic
                                              : kModulesTopic;
      const uint8_t *data = which == "pose" ? sm.pose : which == "speeds" ? sm.speeds : sm.modules;
      const size_t len = which == "modules" ? sizeof(sm.modules) : sizeof(sm.pose);
      const int64_t id = id_of(topic);
      if (id < 0) {
        continue;
      }
      Bytes &dst = batch_ ? batch : (single_ = Bytes());
      put_record_head(dst, id, server_stamp_now_us(), kTypeRaw);
      put_bin(dst, data, len);
      if (!batch_) {
        receive_binary(dst);
      }
    }
    if (batch_ && !batch.empty()) {
      receive_binary(batch);
    }
  }

  static void put_pose_value(Bytes &b, double x, double y, double deg) {
    uint8_t raw[24];
    put_le_doubles(raw, {x, y, deg * 3.14159265358979323846 / 180.0});
    put_bin(b, raw, sizeof(raw));
  }

  void inject(const Event &e) {
    const auto &a = e.args;
    Bytes f;
    const int64_t pose_id = id_of(kPoseTopic);
    if (a[0] == "garbage") {
      f = {0x00, 0x01, 0x02};
    } else if (a[0] == "truncated_pose") {
      put_record_head(f, pose_id, server_stamp_now_us(), kTypeRaw);
      f.push_back(0xC4);
      f.push_back(24);
      f.insert(f.end(), 10, 0xAB);  // promises 24 bytes, delivers 10
    } else if (a[0] == "unknown_then_pose" && a.size() == 4) {
      put_record_head(f, 77, server_stamp_now_us(), kTypeDouble);
      put_double(f, 1.5);
      put_record_head(f, pose_id, server_stamp_now_us(), kTypeRaw);
      put_pose_value(f, num(a[1]), num(a[2]), num(a[3]));
    } else if (a[0] == "unsupported_then_pose" && a.size() == 4) {
      put_record_head(f, id_of(kSpeedsTopic), server_stamp_now_us(), kTypeFloat);
      f.push_back(0xCA);  // float32 1.0
      f.insert(f.end(), {0x3F, 0x80, 0x00, 0x00});
      put_record_head(f, pose_id, server_stamp_now_us(), kTypeRaw);
      put_pose_value(f, num(a[1]), num(a[2]), num(a[3]));
    } else if (a[0] == "stale_id_pose" && a.size() == 5) {
      put_record_head(f, static_cast<int64_t>(num(a[1])), server_stamp_now_us(), kTypeRaw);
      put_pose_value(f, num(a[2]), num(a[3]), num(a[4]));
      put_record_head(f, id_of("/DriverStation/IsRedAlliance"), server_stamp_now_us(), kTypeBool);
      f.push_back(0xC3);
    } else {
      fail(e, "unknown inject kind");
      return;
    }
    InjectResult r;
    r.kind = a[0];
    r.before = stats;
    r.parsed_fully = receive_binary(f);
    r.after = stats;
    injects.push_back(r);
  }

  std::vector<Event> events_;
  size_t next_ = 0;
  uint32_t now_ms_ = 0;
  std::map<std::string, uint32_t> ids_;
  std::vector<Pong> pongs_;
  std::vector<Sample> history_;
  std::vector<std::string> order_ = {"pose", "speeds", "modules"};
  bool batch_ = true;
  Bytes single_;

  bool stream_active_ = false;
  Twist twist_;
  uint32_t stream_start_ms_ = 0, stream_end_ms_ = 0, period_ms_ = 20, next_tick_ms_ = 0;
  double end_x_ = 0, end_y_ = 0, end_h_ = 0;
};

}  // namespace drive
