#pragma once

#include <cstddef>
#include <cstdint>

#include "network/wanted.h"
#include "systemcore_diag_protocol.h"

// Which of the hub's on-demand topic groups (systemcore_diag_group_t) are subscribed, and the stepping that
// gets the hub there: a module with no lwIP and no clock of its own (the caller passes the time) that the
// lwIP client (systemcore_diag_client.cpp) drives and test_hub_demand checks. The one thing it reaches
// beyond itself is the protocol module: it tells it to forget the values of a group it let go.
//
// Why on demand: the hub is a shared, undocumented server that the Systemcore's own services depend on,
// so the board asks it only for what is on screen (ADR 0016). The core
// topics (the Overview / System / Factory pages') stay subscribed for the whole session; every other group is
// subscribed only while a widget that reads it asks for it with want(), and let go kWantedForMs after the
// last ask, so a page that shows no IMU never costs the hub (or this board) any IMU traffic. Each group's
// ask is a network::Wanted (network/wanted.h), the same claim the HTTP clients keep.
//
// The interface is want() and step(). step() is polled every main-loop pass and owns the sequencing: it
// picks one group at a time (subscribing before letting go), walks that group's topics, paces the subscribes
// kSubscribeGapMs apart, sends every unsubscribe at once, tries again a topic the client reports owed, drops
// the group in flight when the link is not open, and marks and invalidates the group when its last topic is
// out. The client keeps the link and the wire format: step() asks it to send one topic's subscribe or
// unsubscribe and the client answers with a Result.

namespace hub_demand {

constexpr uint32_t kWantedForMs = 5000;  // one want() keeps its group subscribed this long
// The pause between one subscribe request and the next. The hub answers the requests that reach it within
// one of its ~100 ms ticks with a single batched reply, which can be larger than the board can receive;
// one request per tick keeps each reply to a single topic's announce.
constexpr uint32_t kSubscribeGapMs = 110;
// How long a topic the client could not send (Result::kOwed) waits before it is sent again: the WebSocket
// session's one retry delay (WS_SESSION_SEND_RETRY_MS, checked in systemcore_diag_client.cpp).
constexpr uint32_t kOwedRetryMs = 50;

enum class Kind : uint8_t { kNone, kSubscribe, kUnsubscribe };

// What the client answers when asked to send one topic.
enum class Result : uint8_t {
  kSent,    // queued on the link
  kOwed,    // refused for lack of buffer (nothing was queued): ask again later, the link is fine
  kFailed,  // refused for good: the caller closes the link
};

class Demand {
public:
  // A widget that reads `group` calls this every time it polls. The core group is always on and needs no ask.
  void want(systemcore_diag_group_t group, uint32_t now_ms) {
    if (group <= SYSDIAG_GROUP_CORE || group >= SYSDIAG_GROUP_COUNT) {
      return;
    }
    wanted_[group].want(now_ms, kWantedForMs);
  }

  bool subscribed(systemcore_diag_group_t group) const {
    return subscribed_[group];
  }

  // A group is being subscribed or let go: its paced replies must stay small, so nothing else subscribes
  // meanwhile.
  bool busy() const {
    return kind_ != Kind::kNone;
  }

  // Does what is due: `send(Kind, topic_index)` is called at most once, for the next topic of the group in
  // flight (a subscribe is followed by a gap, an unsubscribe by the group's next topic in the same call), and
  // answers a Result. Returns false when a send failed for good, which is the client's cue to close the link.
  // Nothing happens while the hub is not open.
  //
  // Polled every main-loop pass, hub open or not, which is what makes the expiry fold in pick() safe: an
  // elapsed ask left holding its deadline reads as a future one again once the clock is 2^31 ms (~24.8 days)
  // past it, and the group would be subscribed with nobody asking (network/wanted.h).
  template <typename Send>
  bool step(uint32_t now_ms, bool hub_open, Send &&send) {
    if (kind_ == Kind::kNone) {
      if (!pick(now_ms, hub_open)) {
        return true;
      }
    } else if (!hub_open) {
      kind_ = Kind::kNone;
      return true;
    }
    if (static_cast<int32_t>(now_ms - next_at_ms_) < 0) {
      return true;
    }
    const bool subscribing = kind_ == Kind::kSubscribe;
    // Letting a group go sends no replies worth pacing: every unsubscribe goes out at once.
    while (cursor_ < SYSDIAG_TOPIC_COUNT) {
      const size_t topic = cursor_++;
      if (systemcore_diag_topic_group(static_cast<systemcore_diag_topic_t>(topic)) != group_) {
        continue;
      }
      const Result sent = send(kind_, topic);
      if (sent == Result::kOwed) {
        --cursor_;  // refused: this topic is tried again, not skipped
        next_at_ms_ = now_ms + kOwedRetryMs;
        return true;
      }
      if (sent == Result::kFailed) {
        return false;
      }
      if (subscribing) {
        next_at_ms_ = now_ms + kSubscribeGapMs;
        return true;  // the next topic goes out one gap from now
      }
    }
    // Every topic of the group has been sent.
    subscribed_[group_] = subscribing;
    if (!subscribing) {
      systemcore_diag_invalidate_group(group_);  // never show what the hub stopped sending
    }
    kind_ = Kind::kNone;
    return true;
  }

  // The hub connection ended: nothing is subscribed any more and a group in flight is dropped (the next
  // session subscribes what is wanted).
  void hub_closed() {
    for (bool &s : subscribed_) {
      s = false;
    }
    kind_ = Kind::kNone;
  }

private:
  // Chooses the next group to work on and starts it, and folds every expired ask. A group that is wanted but
  // not subscribed is subscribed first, then one that is subscribed but no longer wanted is let go.
  bool pick(uint32_t now_ms, bool hub_open) {
    for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
      wanted_[g].expire(now_ms);
    }
    if (!hub_open) {
      return false;
    }
    for (int pass = 0; pass < 2; ++pass) {
      const bool subscribing = pass == 0;
      for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
        if (wanted_[g].wanted() == subscribing && subscribed_[g] != subscribing) {
          kind_ = subscribing ? Kind::kSubscribe : Kind::kUnsubscribe;
          group_ = static_cast<systemcore_diag_group_t>(g);
          cursor_ = SYSDIAG_CORE_TOPIC_COUNT;  // the core topics are never on demand
          next_at_ms_ = now_ms;
          return true;
        }
      }
    }
    return false;
  }

  network::Wanted wanted_[SYSDIAG_GROUP_COUNT];
  bool subscribed_[SYSDIAG_GROUP_COUNT] = {};
  Kind kind_ = Kind::kNone;  // what is being done to group_, kNone when idle
  systemcore_diag_group_t group_ = SYSDIAG_GROUP_CORE;
  size_t cursor_ = 0;  // the next topic of group_ to send
  uint32_t next_at_ms_ = 0;
};

}  // namespace hub_demand
