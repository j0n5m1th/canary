#pragma once

#include <cstdint>
#include <cstring>

// The Systemcore control requests the Driver Station's Settings page sends on TCP port 1740, and the
// pure session logic around one such request. No lwIP and no clock of its own (every time is passed
// in), so it is host-tested (tests/systemcore_control/test_systemcore_control_session.cpp). The socket
// glue is systemcore_control_client.cpp.
//
// A request is one short-lived connection with ONE write: the 11-byte greeting (alerts_client_hello)
// followed at once by the 4-byte command frame. It cannot wait for the Systemcore's reply first: a real
// Systemcore sends its snapshot within about 0.2 s and then CLOSES every port-1740 connection about
// 0.5 s after it opened, whatever the client does (measured from a PC against the Systemcore this
// board is built against). A command that came after a wait of a second never arrived
// ("Couldn't reach the Systemcore"). Sent together with the greeting, the server processes the frames in
// order and honors the command: two replays each restarted the robot program (its NT4 server on port
// 5810 dropped and came back 0.8 s later).

namespace systemcore_control {

enum class Command : uint8_t {
  kRestartRobotCode = 0,
  kReboot = 1,
};

// The command frame: length u16BE (2), type 0x1b (a DS-to-robot control request), request byte.
constexpr uint8_t kFrameBytes = 4;
// The greeting the Alerts client also sends (alerts/alerts_protocol.h, ALERTS_CLIENT_HELLO_LEN).
constexpr uint8_t kHelloBytes = 11;
// Greeting then command: what one request writes.
constexpr uint8_t kRequestBytes = kHelloBytes + kFrameBytes;

inline bool build_command_frame(Command command, uint8_t out[kFrameBytes]) {
  uint8_t request = 0;
  switch (command) {
    case Command::kRestartRobotCode:
      request = 0x00;
      break;
    case Command::kReboot:
      request = 0x01;
      break;
    default:
      return false;
  }
  out[0] = 0x00;
  out[1] = 0x02;
  out[2] = 0x1b;
  out[3] = request;
  return true;
}

// The whole request: `hello` (kHelloBytes bytes) followed by the command frame. False for an unknown
// command or a missing hello.
inline bool build_request(const uint8_t *hello, Command command, uint8_t out[kRequestBytes]) {
  if (hello == nullptr) {
    return false;
  }
  uint8_t frame[kFrameBytes];
  if (!build_command_frame(command, frame)) {
    return false;
  }
  std::memcpy(out, hello, kHelloBytes);
  std::memcpy(out + kHelloBytes, frame, kFrameBytes);
  return true;
}

// After the request is written, how long to leave the connection open so it is on the wire before the
// close. (The server closes at about 0.5 s itself.)
constexpr uint32_t kLingerMs = 500;
// The whole request, connect included, gives up after this.
constexpr uint32_t kTimeoutMs = 5000;

enum class State : uint8_t {
  kIdle,        // nothing requested (or the last result has been taken)
  kConnecting,  // waiting for the connection to open
  kSending,     // request written, lingering before the close
  kDone,        // the request went out
  kFailed,      // could not connect, the write failed, or it timed out
};

// What a failure was, for the line the menu shows. kOk is the absence of one: systemcore_control_request()
// returns it when the request starts, and returns the reason right there when it refuses on the spot
// (kAlreadyRunning, kUnknownCommand, kNoAddress, kConnectFailed); systemcore_control_failure() keeps
// reporting the failure of a finished exchange.
enum class Failure : uint8_t {
  kOk,
  kNoAddress,      // no Systemcore address is known yet
  kConnectFailed,  // refused, reset or could not start
  kWriteFailed,    // the request could not be written
  kTimedOut,
  kAlreadyRunning,  // a request is still running (only ever returned by a start, never recorded)
  kUnknownCommand,  // not a Command this client can frame (only ever returned by a start)
};

class Session {
public:
  // Starts a request. False if one is already running.
  bool begin(uint32_t now_ms) {
    if (running()) {
      return false;
    }
    state_ = State::kConnecting;
    failure_ = Failure::kOk;
    started_ms_ = now_ms;
    sent_ms_ = 0;
    return true;
  }

  // The connection opened and the whole request was written.
  void on_request_written(uint32_t now_ms) {
    if (state_ != State::kConnecting) {
      return;
    }
    state_ = State::kSending;
    sent_ms_ = now_ms;
  }

  void on_request_write_failed() {
    if (state_ == State::kConnecting) {
      fail(Failure::kWriteFailed);
    }
  }

  // The connection failed or the stack reported an error before the request was written. After it is
  // written an error is the close the Systemcore does anyway: still a success.
  void on_error(Failure why) {
    if (state_ == State::kConnecting) {
      fail(why);
    }
  }

  // The peer closed the connection. Before the request was written that is a failure; after, it is the
  // Systemcore's own close and the request is done.
  void on_closed() {
    if (state_ == State::kConnecting) {
      fail(Failure::kConnectFailed);
    } else if (state_ == State::kSending) {
      state_ = State::kDone;
    }
  }

  // Advances the timeouts. Returns true once when the connection should be closed (the request has
  // finished either way).
  bool tick(uint32_t now_ms) {
    if (state_ == State::kSending && now_ms - sent_ms_ >= kLingerMs) {
      state_ = State::kDone;
      return true;
    }
    if (state_ == State::kConnecting && now_ms - started_ms_ >= kTimeoutMs) {
      fail(Failure::kTimedOut);
      return true;
    }
    return false;
  }

  State state() const {
    return state_;
  }
  Failure failure() const {
    return failure_;
  }
  bool running() const {
    return state_ == State::kConnecting || state_ == State::kSending;
  }
  // Forget a finished result so the next request starts clean.
  void clear() {
    if (!running()) {
      state_ = State::kIdle;
      failure_ = Failure::kOk;
    }
  }

private:
  void fail(Failure why) {
    state_ = State::kFailed;
    failure_ = why;
  }

  State state_ = State::kIdle;
  Failure failure_ = Failure::kOk;
  uint32_t started_ms_ = 0;
  uint32_t sent_ms_ = 0;
};

}  // namespace systemcore_control
