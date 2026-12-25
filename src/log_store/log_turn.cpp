#include "log_store/log_turn.h"

#include <cstring>

#include "canary_nt4/nt4_canary_publishers.h"
#include "canary_nt4/nt4_peers.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_publish.h"

namespace log_turn {
namespace {

enum class State : uint8_t { kNone, kWaiting, kHolding };

State s_state = State::kNone;
uint32_t s_waiting = NT4_INVALID_PUBUID;  // Status/SaveWaiting, from claim() to release()
uint32_t s_saving = NT4_INVALID_PUBUID;   // Status/Saving, once the turn is ours
uint32_t s_since_ms = 0;                  // listening since
uint32_t s_scanned_ms = 0;

uint32_t publish(device_topic_t signal) {
  const uint32_t publisher = nt4_publish_bool_start(device_topic(signal));
  nt4_publish_bool_set(publisher, true);  // only the topic's existence counts
  return publisher;
}

// Another Board is saving, or one with a lower ID is waiting.
bool holds_us_up(const char *leaf, int order) {
  return std::strcmp(leaf, "/Status/Saving") == 0 ||
         (order < 0 && std::strcmp(leaf, "/Status/SaveWaiting") == 0);
}

}  // namespace

void claim(uint32_t now_ms) {
  release();
  s_state = State::kWaiting;
  s_since_ms = now_ms;
  s_scanned_ms = now_ms;
  s_waiting = publish(DEVICE_TOPIC_STATUS_SAVE_WAITING);
  nt4_watch_devices();
}

bool granted(uint32_t now_ms) {
  if (s_state != State::kWaiting) {
    return s_state == State::kHolding;
  }
  if (!nt4_is_connected() || !nt4_watch_devices()) {
    s_since_ms = now_ms;  // nothing is heard: the settle time starts over
    return false;
  }
  if (now_ms - s_since_ms < kSettleMs || now_ms - s_scanned_ms < kScanMs) {
    return false;
  }
  s_scanned_ms = now_ms;
  if (nt4_peer_topic_present(holds_us_up)) {
    return false;
  }
  // SaveWaiting stays too: withdrawn here, it could reach the server before this does (a retried
  // send goes out in publisher slot order), and another Board would see neither.
  s_saving = publish(DEVICE_TOPIC_STATUS_SAVING);
  s_state = State::kHolding;
  return true;
}

void release() {
  if (s_state == State::kNone) {
    return;
  }
  nt4_publish_bool_stop(s_saving);  // stopping one that was never started does nothing
  nt4_publish_bool_stop(s_waiting);
  s_saving = s_waiting = NT4_INVALID_PUBUID;
  s_state = State::kNone;
}

}  // namespace log_turn
