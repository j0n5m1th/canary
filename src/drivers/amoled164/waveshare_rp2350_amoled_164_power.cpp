// The CO5300 panel's brightness and display on/off commands, split out of
// waveshare_rp2350_amoled_164.cpp. That file is linked to run from SRAM
// (ld/default_text_excludes.incl) because it holds LVGL's flush and the camera's
// blit, and SRAM is nearly full. These run a few times a second at most (the
// screen-dimming ramp), so they stay in flash. They are ordinary member
// functions of the same class, using the same bus ownership (acquire_bus())
// every other panel access uses.

#include "waveshare_rp2350_amoled_164.h"

namespace {

constexpr uint8_t CMD_WRDISBV = 0x51;  // Write Display Brightness.
constexpr uint8_t CMD_DISPOFF = 0x28;  // Display Off.
constexpr uint8_t CMD_DISPON = 0x29;   // Display On.

// How long to wait for the panel bus before giving up and letting the caller
// retry: at most one LVGL strip or camera blit is ever in flight.
constexpr uint32_t kBusTimeoutUs = 20000;

}  // namespace

bool WaveshareRP2350AMOLED164::set_brightness(uint8_t percent) {
  if (percent > 100) {
    percent = 100;
  }

  const uint8_t scaled = static_cast<uint8_t>((static_cast<uint32_t>(percent) * 255) / 100);

  // A panel command must not interleave with a pixel transfer: LVGL's flush
  // (DMA, completing in an interrupt) and the camera's blit (core1) both hold
  // the bus for the duration of theirs.
  if (!acquire_bus(BusOwner::kCommand, kBusTimeoutUs)) {
    return false;
  }

  write_command(CMD_WRDISBV, scaled);

  release_bus();
  return true;
}

// Off is DISPOFF: the panel stops emitting light entirely (every pixel black, no
// residual glow at brightness 0), while its frame memory is kept, so DISPON
// brings the same image straight back.
bool WaveshareRP2350AMOLED164::set_display_on(bool on) {
  if (!acquire_bus(BusOwner::kCommand, kBusTimeoutUs)) {
    return false;
  }

  write_command(on ? CMD_DISPON : CMD_DISPOFF);

  release_bus();
  return true;
}

// Puts the panel in the state BoardDisplayPower asks for. Powering on comes
// before raising brightness and powering off after lowering it, so neither shows
// a flash at the wrong brightness; commands are skipped when the panel is already
// there. False if the bus was busy; the caller retries the same state.
bool amoled164_apply_output(WaveshareRP2350AMOLED164 &display, uint8_t percent, bool panel_on) {
  static bool awake = true;  // the panel is brought up with its display on

  if (panel_on) {
    if (!awake) {
      if (!display.set_display_on(true)) {
        return false;
      }
      awake = true;
    }
    return display.set_brightness(percent);
  }

  if (!display.set_brightness(0)) {
    return false;
  }
  if (!display.set_display_on(false)) {
    return false;
  }
  awake = false;
  return true;
}
