#include "control_word.h"

// Bit layout copied from org.wpilib.hardware.hal.ControlWord (see
// control_word.h for the source path). Kept as the exact same
// hex/shift constants rather than re-derived bit positions so this file
// stays a verifiable transcription of that class, not a reinterpretation
// of it.
#define OPMODE_HASH_MASK 0x00FFFFFFFFFFFFFFULL
#define ROBOT_MODE_MASK 0x0300000000000000ULL
#define ROBOT_MODE_SHIFT 56
#define ENABLED_MASK 0x0400000000000000ULL
#define ESTOP_MASK 0x0800000000000000ULL
#define FMS_ATTACHED_MASK 0x1000000000000000ULL
#define DS_ATTACHED_MASK 0x2000000000000000ULL

bool control_word_is_enabled(uint64_t word) {
  return (word & ENABLED_MASK) != 0;
}

bool control_word_is_estopped(uint64_t word) {
  return (word & ESTOP_MASK) != 0;
}

bool control_word_is_fms_attached(uint64_t word) {
  return (word & FMS_ATTACHED_MASK) != 0;
}

bool control_word_is_ds_attached(uint64_t word) {
  return (word & DS_ATTACHED_MASK) != 0;
}

control_word_robot_mode_t control_word_robot_mode(uint64_t word) {
  switch ((word & ROBOT_MODE_MASK) >> ROBOT_MODE_SHIFT) {
    case 1:
      return CONTROL_WORD_MODE_AUTONOMOUS;
    case 2:
      return CONTROL_WORD_MODE_TELEOPERATED;
    case 3:
      return CONTROL_WORD_MODE_UTILITY;
    default:
      return CONTROL_WORD_MODE_UNKNOWN;
  }
}

bool control_word_is_autonomous(uint64_t word) {
  return control_word_robot_mode(word) == CONTROL_WORD_MODE_AUTONOMOUS;
}

bool control_word_is_teleop(uint64_t word) {
  return control_word_robot_mode(word) == CONTROL_WORD_MODE_TELEOPERATED;
}

bool control_word_is_utility(uint64_t word) {
  return control_word_robot_mode(word) == CONTROL_WORD_MODE_UTILITY;
}

bool control_word_is_autonomous_enabled(uint64_t word) {
  return control_word_is_autonomous(word) && control_word_is_enabled(word) &&
         control_word_is_ds_attached(word);
}

bool control_word_is_teleop_enabled(uint64_t word) {
  return control_word_is_teleop(word) && control_word_is_enabled(word) &&
         control_word_is_ds_attached(word);
}

bool control_word_is_utility_enabled(uint64_t word) {
  return control_word_is_utility(word) && control_word_is_enabled(word) &&
         control_word_is_ds_attached(word);
}

uint64_t control_word_opmode_id(uint64_t word) {
  if ((word & OPMODE_HASH_MASK) == 0) {
    return 0;
  }
  return word & (OPMODE_HASH_MASK | ROBOT_MODE_MASK);
}
