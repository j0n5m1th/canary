#pragma once

// Decodes WPILib's packed HAL ControlWord: a single 64-bit value
// published over NT4 as a "ControlWord" struct topic (e.g.
// "/DriverStation/ControlWord"), 8 bytes, little-endian -- see
// org.wpilib.hardware.hal.ControlWord and
// org.wpilib.hardware.hal.struct.ControlWordStruct in the platform's
// WPILib fork (also confirmed against Elastic Dashboard's
// driver_station_info.dart, which subscribes to this topic as raw bytes
// and parses them with its own NT4 struct-schema decoder). This module
// is a line-for-line port of ControlWord.java's bit masks and derived
// accessors, kept in one place instead of duplicated per caller:
// opModeHash (bits 0-55), robotMode (bits 56-57), enabled (bit 58),
// eStop (bit 59), fmsAttached (bit 60), dsAttached (bit 61).
//
// Pure bit manipulation on a caller-supplied word -- no NT4/LVGL
// dependency, no I/O -- so it's host-testable on its own; see
// tests/wpilib/test_control_word.c. Fetching the raw 8 bytes from NT4
// and reassembling them into the uint64_t passed here is the caller's
// job (see nt4_widgets/nt4_control_word_bool_box.h).

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  CONTROL_WORD_MODE_UNKNOWN = 0,
  CONTROL_WORD_MODE_AUTONOMOUS = 1,
  CONTROL_WORD_MODE_TELEOPERATED = 2,
  CONTROL_WORD_MODE_UTILITY = 3,
} control_word_robot_mode_t;

bool control_word_is_enabled(uint64_t word);
bool control_word_is_estopped(uint64_t word);
bool control_word_is_fms_attached(uint64_t word);
bool control_word_is_ds_attached(uint64_t word);

control_word_robot_mode_t control_word_robot_mode(uint64_t word);
bool control_word_is_autonomous(uint64_t word);
bool control_word_is_teleop(uint64_t word);
bool control_word_is_utility(uint64_t word);

// True if the given mode should be running AND the robot is enabled AND
// the DS is attached -- matches ControlWord.java's is*Enabled() helpers,
// which fold in dsAttached because WPILib treats "enabled" as
// meaningless without a driver station actually present.
bool control_word_is_autonomous_enabled(uint64_t word);
bool control_word_is_teleop_enabled(uint64_t word);
bool control_word_is_utility_enabled(uint64_t word);

// 0 if the opmode hash portion of word is zero (matching
// ControlWord.getOpModeId()'s "no opmode selected" case), otherwise the
// hash plus the robot mode bits.
uint64_t control_word_opmode_id(uint64_t word);

#ifdef __cplusplus
}
#endif
