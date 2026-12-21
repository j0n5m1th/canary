#pragma once

#include <cstdint>

// When a /Canary/BootselMode value reboots the board into BOOTSEL. Pure, so it is
// host-tested; bootsel_trigger.cpp feeds it the connection state and the topic's value.
//
// The board only SUBSCRIBES to the topic (it publishes nothing, so it cannot reset a value
// a client left behind). A `true` already sitting on the server when the board connects --
// a `--forever` hold, a dashboard checkbox left on, a trigger script that crashed before
// un-publishing -- would otherwise reboot every boot straight back into BOOTSEL, which only a
// physical button press escapes. So a `true` that is there at connect time is stale and is
// ignored until the value has been seen not-true.
namespace bootsel_trigger {

// A server delivers its current values in a burst right after the connection opens, so a
// `true` read inside this window is the stale one. A genuine request written in the first
// couple of seconds after a (re)connect is therefore ignored until the client writes false
// and then true again.
constexpr uint32_t kConnectGraceMs = 2000;

class Policy {
public:
  // Call every main-loop iteration. Returns true on the iteration that should reboot.
  // `have_value` is false when the topic is absent or not a boolean.
  bool update(bool connected, bool have_value, bool value, uint32_t now_ms) {
    if (!connected) {
      // A new connection starts a new grace window, whatever the topic still holds.
      was_connected_ = false;
      stale_true_ = false;
      return false;
    }
    if (!was_connected_) {
      was_connected_ = true;
      connected_at_ms_ = now_ms;
      stale_true_ = false;
    }

    if (!have_value || !value) {
      stale_true_ = false;
      return false;
    }
    if (now_ms - connected_at_ms_ < kConnectGraceMs) {
      stale_true_ = true;
    }
    return !stale_true_;
  }

private:
  bool was_connected_ = false;
  bool stale_true_ = false;
  uint32_t connected_at_ms_ = 0;
};

}  // namespace bootsel_trigger
