#include "control_word.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_all_flags_clear_on_zero_word(void) {
  TEST_ASSERT_FALSE(control_word_is_enabled(0));
  TEST_ASSERT_FALSE(control_word_is_estopped(0));
  TEST_ASSERT_FALSE(control_word_is_fms_attached(0));
  TEST_ASSERT_FALSE(control_word_is_ds_attached(0));
  TEST_ASSERT_EQUAL_INT(CONTROL_WORD_MODE_UNKNOWN, control_word_robot_mode(0));
  TEST_ASSERT_EQUAL_UINT64(0, control_word_opmode_id(0));
}

static void test_enabled_bit(void) {
  TEST_ASSERT_TRUE(control_word_is_enabled(0x0400000000000000ULL));
  TEST_ASSERT_FALSE(control_word_is_estopped(0x0400000000000000ULL));
}

static void test_estop_bit(void) {
  TEST_ASSERT_TRUE(control_word_is_estopped(0x0800000000000000ULL));
  TEST_ASSERT_FALSE(control_word_is_enabled(0x0800000000000000ULL));
}

static void test_fms_attached_bit(void) {
  TEST_ASSERT_TRUE(control_word_is_fms_attached(0x1000000000000000ULL));
}

static void test_ds_attached_bit(void) {
  TEST_ASSERT_TRUE(control_word_is_ds_attached(0x2000000000000000ULL));
}

static void test_robot_mode_values(void) {
  TEST_ASSERT_EQUAL_INT(CONTROL_WORD_MODE_AUTONOMOUS,
                        control_word_robot_mode(0x0100000000000000ULL));
  TEST_ASSERT_EQUAL_INT(CONTROL_WORD_MODE_TELEOPERATED,
                        control_word_robot_mode(0x0200000000000000ULL));
  TEST_ASSERT_EQUAL_INT(CONTROL_WORD_MODE_UTILITY, control_word_robot_mode(0x0300000000000000ULL));
}

static void test_is_autonomous_teleop_utility(void) {
  const uint64_t autonomous = 0x0100000000000000ULL;
  const uint64_t teleop = 0x0200000000000000ULL;
  const uint64_t utility = 0x0300000000000000ULL;

  TEST_ASSERT_TRUE(control_word_is_autonomous(autonomous));
  TEST_ASSERT_FALSE(control_word_is_teleop(autonomous));
  TEST_ASSERT_FALSE(control_word_is_utility(autonomous));

  TEST_ASSERT_TRUE(control_word_is_teleop(teleop));
  TEST_ASSERT_FALSE(control_word_is_autonomous(teleop));

  TEST_ASSERT_TRUE(control_word_is_utility(utility));
  TEST_ASSERT_FALSE(control_word_is_teleop(utility));
}

// Mirrors ControlWord.isAutonomousEnabled(): mode alone isn't enough --
// enabled and dsAttached both have to be set too.
static void test_is_autonomous_enabled_requires_enabled_and_ds_attached(void) {
  const uint64_t mode_only = 0x0100000000000000ULL;
  const uint64_t mode_and_enabled = mode_only | 0x0400000000000000ULL;
  const uint64_t mode_enabled_and_ds = mode_and_enabled | 0x2000000000000000ULL;

  TEST_ASSERT_FALSE(control_word_is_autonomous_enabled(mode_only));
  TEST_ASSERT_FALSE(control_word_is_autonomous_enabled(mode_and_enabled));
  TEST_ASSERT_TRUE(control_word_is_autonomous_enabled(mode_enabled_and_ds));
}

static void test_is_teleop_enabled_wrong_mode_fails_even_if_enabled_and_ds_attached(void) {
  const uint64_t word = 0x0100000000000000ULL /* autonomous */ |
                        0x0400000000000000ULL /* enabled */ |
                        0x2000000000000000ULL /* dsAttached */;
  TEST_ASSERT_FALSE(control_word_is_teleop_enabled(word));
  TEST_ASSERT_TRUE(control_word_is_autonomous_enabled(word));
}

static void test_opmode_id_zero_when_hash_portion_is_zero_even_with_other_bits_set(void) {
  // Robot mode + enabled + estop + attached bits set, but the low 56
  // opmode-hash bits are all zero -- getOpModeId() special-cases this
  // to 0 regardless of the other bits.
  const uint64_t word = 0x0F00000000000000ULL;
  TEST_ASSERT_EQUAL_UINT64(0, control_word_opmode_id(word));
}

static void test_opmode_id_includes_hash_and_robot_mode_but_not_other_flags(void) {
  const uint64_t hash = 0x00123456789ABCDEULL;
  const uint64_t mode = 0x0200000000000000ULL;  // teleoperated
  const uint64_t word = hash | mode | 0x0400000000000000ULL /* enabled, not part of the id */;

  TEST_ASSERT_EQUAL_UINT64(hash | mode, control_word_opmode_id(word));
}

// Pinned against a value captured off a live Systemcore's
// /DriverStation/ControlWord, cross-checked with the schema the server
// publishes at /.schema/struct:ControlWord:
//
//   uint64 opModeHash:56;
//   enum{unknown=0,autonomous=1,teleoperated=2,utility=3} uint64 robotMode:2;
//   bool enabled:1; bool eStop:1; bool fmsAttached:1; bool dsAttached:1;
//
// Worth pinning because every other test here is built from this module's
// own idea of the layout, so all of them would agree with each other even
// if the layout were wrong. The wire bytes are 00 00 00 00 00 00 00 22,
// little-endian, which reassembles to the word below -- and the server
// independently reports that as teleoperated + dsAttached, nothing else.
static void test_decodes_a_real_captured_control_word(void) {
  const uint64_t word = 0x2200000000000000ULL;

  TEST_ASSERT_EQUAL_INT(CONTROL_WORD_MODE_TELEOPERATED, control_word_robot_mode(word));
  TEST_ASSERT_TRUE(control_word_is_teleop(word));
  TEST_ASSERT_TRUE(control_word_is_ds_attached(word));
  TEST_ASSERT_FALSE(control_word_is_enabled(word));
  TEST_ASSERT_FALSE(control_word_is_estopped(word));
  TEST_ASSERT_FALSE(control_word_is_fms_attached(word));
  // Disabled, so no mode counts as "enabled" regardless of robotMode.
  TEST_ASSERT_FALSE(control_word_is_teleop_enabled(word));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_decodes_a_real_captured_control_word);
  RUN_TEST(test_all_flags_clear_on_zero_word);
  RUN_TEST(test_enabled_bit);
  RUN_TEST(test_estop_bit);
  RUN_TEST(test_fms_attached_bit);
  RUN_TEST(test_ds_attached_bit);
  RUN_TEST(test_robot_mode_values);
  RUN_TEST(test_is_autonomous_teleop_utility);
  RUN_TEST(test_is_autonomous_enabled_requires_enabled_and_ds_attached);
  RUN_TEST(test_is_teleop_enabled_wrong_mode_fails_even_if_enabled_and_ds_attached);
  RUN_TEST(test_opmode_id_zero_when_hash_portion_is_zero_even_with_other_bits_set);
  RUN_TEST(test_opmode_id_includes_hash_and_robot_mode_but_not_other_flags);
  return UNITY_END();
}
