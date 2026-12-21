#include "swerve/swerve_source.h"

#include <cstddef>
#include <cstring>

#include "debug_log.h"
#include "nt4/networktables_ws.h"

namespace {

struct SwerveSource {
  const char *name;
  const char *pose;
  const char *speeds;
  const char *module_states;
};

// Detection order is table order; the first row is the one used before anything is detected.
// The topic names and struct types were checked against YAGSL 2026.10.08 and AdvantageKit
// 27.0.0-alpha-6 running in a WPILib 2027 simulation, and the libraries' own documentation.
constexpr SwerveSource kSources[] = {
    // Phoenix 6 SwerveDrivetrain: the Telemetry class of the SwerveWithPathPlanner example.
    {"CTRE", "/DriveState/Pose", "/DriveState/Speeds", "/DriveState/ModuleStates"},
    // YAGSL (on YAMS) under its default drive name "swerve". Needs MID or HIGH telemetry for the
    // speeds and module states to be published at all.
    {"YAGSL", "/Mechanisms/swerve/pose", "/Mechanisms/swerve/chassis/current",
     "/Mechanisms/swerve/states/current"},
    // The AdvantageKit swerve templates (TalonFX and Spark), published by NT4Publisher.
    {"AdvantageKit", "/AdvantageKit/RealOutputs/Odometry/Robot",
     "/AdvantageKit/RealOutputs/SwerveChassisSpeeds/Measured",
     "/AdvantageKit/RealOutputs/SwerveStates/Measured"},
};
constexpr size_t kSourceCount = sizeof(kSources) / sizeof(kSources[0]);

constexpr char kRolePrefix[] = "@swerve/";
constexpr size_t kRolePrefixLen = sizeof(kRolePrefix) - 1;

// After the first fresh value, wait this long for the other sources' values to arrive before
// choosing, so a robot publishing two sources is read the same way every time.
constexpr uint32_t kSettleMs = 500;

// The page manager calls the search every main-loop iteration; the table is read at most this often.
constexpr uint32_t kCheckIntervalMs = 20;

size_t s_active = 0;
uint32_t s_generation = 0;
bool s_found = false;

// The search: one subscription and one value-generation baseline per source.
bool s_searching = false;
bool s_held[kSourceCount] = {};
nt4_topic_ref_t s_ref[kSourceCount] = {};
uint32_t s_baseline[kSourceCount] = {};
bool s_seen = false;
uint32_t s_seen_ms = 0;
bool s_checked = false;
uint32_t s_checked_ms = 0;

void set_active(size_t index) {
  if (index != s_active) {
    s_active = index;
    ++s_generation;
  }
}

// Whether the source's module-states topic has stored a value since the search began (a value left
// from an earlier robot program does not count; 0 is "no value", also after an unannounce).
bool fresh(size_t i) {
  const uint32_t generation = nt4_value_generation_ref(&s_ref[i], kSources[i].module_states);
  return generation != 0 && generation != s_baseline[i];
}

}  // namespace

bool swerve_source_topic_is_role(const char *topic) {
  return topic != nullptr && std::strncmp(topic, kRolePrefix, kRolePrefixLen) == 0;
}

const char *swerve_source_resolve(const char *topic) {
  if (!swerve_source_topic_is_role(topic)) {
    return topic;
  }
  const char *role = topic + kRolePrefixLen;
  const SwerveSource &source = kSources[s_active];
  if (std::strcmp(role, "pose") == 0) {
    return source.pose;
  }
  if (std::strcmp(role, "speeds") == 0) {
    return source.speeds;
  }
  if (std::strcmp(role, "module_states") == 0) {
    return source.module_states;
  }
  return topic;
}

const char *swerve_source_pose_topic() {
  return kSources[s_active].pose;
}

uint32_t swerve_source_generation() {
  return s_generation;
}

void swerve_source_release() {
  if (s_searching) {
    nt4_subscribe_defer_begin();
    for (size_t i = 0; i < kSourceCount; ++i) {
      if (s_held[i]) {
        nt4_unsubscribe(kSources[i].module_states);
        s_held[i] = false;
      }
    }
    nt4_subscribe_defer_end();
  }
  s_searching = false;
  s_seen = false;
  s_checked = false;
}

void swerve_source_begin_search() {
  if (s_found || s_searching) {
    return;
  }
  // Granted or not: a refused subscription (a full set) only means that source is never seen
  // unless something else holds its topic.
  nt4_subscribe_defer_begin();
  for (size_t i = 0; i < kSourceCount; ++i) {
    s_held[i] = nt4_subscribe(kSources[i].module_states);
    s_ref[i] = {};
    s_baseline[i] = nt4_value_generation_ref(&s_ref[i], kSources[i].module_states);
  }
  nt4_subscribe_defer_end();
  s_searching = true;
}

bool swerve_source_page_poll(uint32_t seen_generation, uint32_t now_ms) {
  if (s_generation != seen_generation) {
    return true;
  }
  if (!s_searching) {
    return false;  // found, or the search was released
  }
  if (s_checked &&
      static_cast<int32_t>(now_ms - s_checked_ms) < static_cast<int32_t>(kCheckIntervalMs)) {
    return false;
  }
  s_checked = true;
  s_checked_ms = now_ms;
  size_t chosen = kSourceCount;  // the first source, in table order, with a fresh value
  for (size_t i = 0; i < kSourceCount && chosen == kSourceCount; ++i) {
    if (fresh(i)) {
      chosen = i;
    }
  }
  if (chosen == kSourceCount) {
    return false;
  }
  if (!s_seen) {
    s_seen = true;
    s_seen_ms = now_ms;
    return false;
  }
  if (static_cast<int32_t>(now_ms - s_seen_ms) < static_cast<int32_t>(kSettleMs)) {
    return false;
  }
  s_found = true;
  swerve_source_release();
  set_active(chosen);
  debug_log_linef("[SwerveSource] found %s\n", kSources[chosen].name);
  return s_generation != seen_generation;
}

void swerve_source_connection_lost() {
  swerve_source_release();
  s_found = false;
  set_active(0);
}
