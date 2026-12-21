#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_chassis_velocities.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"

namespace {

// ChassisVelocitiesStruct.java: vx, vy (m/s, offsets 0 and 8), omega
// (rad/s, offset 16) -- 24 bytes total.
constexpr size_t kChassisVelocitiesStructSize = 24;

constexpr double kRadiansToDegrees = 180.0 / 3.14159265358979323846;

}  // namespace

// ============================================================================
// Constructor
// ============================================================================

NT4ChassisVelocities::NT4ChassisVelocities(lv_obj_t *parent, const char *key, const char *topic,
                                           Options opts)
    : value_(parent, key, "--"), gate_(opts.poll_rate_limit_ms) {
  // Match NT4Pose2d's key-left/value-right multiline layout so the two
  // Swerve data cards align identically.
  value_.set_layout(LVKeyValue::Layout::kKeyLeftValueRightMultiline);
  value_.set_content_padding(8);

  gate_.set(topic);
}

// ============================================================================
// Poll
// ============================================================================

void NT4ChassisVelocities::poll() {
  if (!gate_.ready()) {
    return;
  }

  uint8_t raw[kChassisVelocitiesStructSize];
  size_t raw_len = 0;
  if (!gate_.topic().get_raw(raw, sizeof(raw), &raw_len) ||
      raw_len < kChassisVelocitiesStructSize) {
    return;
  }

  double vx_mps = 0.0;
  double vy_mps = 0.0;
  double omega_rad = 0.0;
  std::memcpy(&vx_mps, raw + 0, sizeof(double));
  std::memcpy(&vy_mps, raw + 8, sizeof(double));
  std::memcpy(&omega_rad, raw + 16, sizeof(double));

  const double omega_deg = omega_rad * kRadiansToDegrees;

  // Three lines, using the same x/y/rot labels and layout as NT4Pose2d.
  // One decimal place on x/y is enough for a glanceable m/s readout;
  // rotation is shown in degrees per second.
  char text[64];
  std::snprintf(text, sizeof(text), "x:%.1fm/s\ny:%.1fm/s\nrot:%.0f\xC2\xB0/s", vx_mps, vy_mps,
                omega_deg);
  value_.set_value(text);
}

lv_obj_t *NT4ChassisVelocities::object() const {
  return value_.object();
}
