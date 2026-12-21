// BEHAVIOR: DISP-012 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "robot_contact/robot_state.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

using namespace robot_contact;

void setUp() {}
void tearDown() {}

namespace {

// ControlWord bit positions (wpilib/control_word.h): robot mode 56-57, enabled
// 58, e-stop 59, FMS attached 60, DS attached 61.
constexpr uint64_t kEnabled = 1ull << 58;
constexpr uint64_t kEStop = 1ull << 59;
constexpr uint64_t kFms = 1ull << 60;
constexpr uint64_t kDs = 1ull << 61;

RobotState decode(uint64_t word) {
  uint8_t raw[kControlWordBytes];
  std::memcpy(raw, &word, sizeof(raw));
  return robot_state_from_control_word(raw, sizeof(raw));
}

}  // namespace

static void test_an_enabled_robot_with_a_driver_station_is_enabled(void) {
  const RobotState state = decode(kEnabled | kDs);
  TEST_ASSERT_TRUE(state.known);
  TEST_ASSERT_TRUE(state.enabled);
  TEST_ASSERT_FALSE(state.fms_attached);
}

static void test_the_enable_bit_without_a_driver_station_is_not_enabled(void) {
  // Meaningless without a DS attached, as WPILib's own ControlWord treats it.
  TEST_ASSERT_FALSE(decode(kEnabled).enabled);
}

static void test_a_disabled_robot_is_not_enabled(void) {
  const RobotState state = decode(kDs);
  TEST_ASSERT_TRUE(state.known);
  TEST_ASSERT_FALSE(state.enabled);
}

static void test_fms_attachment_is_reported_independently(void) {
  TEST_ASSERT_TRUE(decode(kEnabled | kDs | kFms).fms_attached);
  TEST_ASSERT_TRUE(decode(kDs | kFms).fms_attached);  // attached but disabled (pre-match)
  TEST_ASSERT_FALSE(decode(kEnabled | kDs).fms_attached);
}

static void test_a_driver_station_attachment_is_reported_independently_of_enabling(void) {
  TEST_ASSERT_TRUE(decode(kDs).ds_attached);  // attached but disabled
  TEST_ASSERT_TRUE(decode(kEnabled | kDs).ds_attached);
  TEST_ASSERT_FALSE(decode(kEnabled).ds_attached);  // the enable bit alone is no Driver Station
  TEST_ASSERT_FALSE(decode(0).ds_attached);
}

static void test_an_estopped_robot_is_never_enabled(void) {
  TEST_ASSERT_FALSE(decode(kEnabled | kDs | kEStop).enabled);
}

static void test_the_robot_mode_and_opmode_bits_do_not_confuse_it(void) {
  const uint64_t teleop_word =
      (2ull << 56) | 0x00123456789ABCull;  // mode + opmode hash, nothing else
  const RobotState state = decode(teleop_word);
  TEST_ASSERT_TRUE(state.known);
  TEST_ASSERT_FALSE(state.enabled);
  TEST_ASSERT_FALSE(state.fms_attached);
}

static void test_a_missing_or_short_value_is_unknown_and_not_enabled(void) {
  const RobotState none = robot_state_from_control_word(nullptr, 0);
  TEST_ASSERT_FALSE(none.known);
  TEST_ASSERT_FALSE(none.enabled);
  TEST_ASSERT_FALSE(none.fms_attached);

  const uint8_t short_value[4] = {0xFF, 0xFF, 0xFF, 0xFF};
  const RobotState truncated = robot_state_from_control_word(short_value, sizeof(short_value));
  TEST_ASSERT_FALSE(truncated.known);
  TEST_ASSERT_FALSE(truncated.enabled);
}

static void test_a_longer_value_still_uses_the_first_eight_bytes(void) {
  uint8_t raw[12] = {};
  const uint64_t word = kEnabled | kDs | kFms;
  std::memcpy(raw, &word, sizeof(word));
  const RobotState state = robot_state_from_control_word(raw, sizeof(raw));
  TEST_ASSERT_TRUE(state.known && state.enabled && state.fms_attached);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_an_enabled_robot_with_a_driver_station_is_enabled);
  RUN_TEST(test_the_enable_bit_without_a_driver_station_is_not_enabled);
  RUN_TEST(test_a_disabled_robot_is_not_enabled);
  RUN_TEST(test_fms_attachment_is_reported_independently);
  RUN_TEST(test_a_driver_station_attachment_is_reported_independently_of_enabling);
  RUN_TEST(test_an_estopped_robot_is_never_enabled);
  RUN_TEST(test_the_robot_mode_and_opmode_bits_do_not_confuse_it);
  RUN_TEST(test_a_missing_or_short_value_is_unknown_and_not_enabled);
  RUN_TEST(test_a_longer_value_still_uses_the_first_eight_bytes);
  return UNITY_END();
}
