// Both boards' BoardInfo describe a board that can exist: the checks a new board's data must pass.

#include "board/board_info_types.h"

// Each board's data header defines the same name, so each goes in its own namespace here.
namespace amoled {
#include "amoled164/board_config.h"
}  // namespace amoled
namespace lcd {
#include "lcd147/board_config.h"
}  // namespace lcd

// The host-only profiles under tests/fakes/boards/.
namespace null_profile {
#include "null_board/board_config.h"
}  // namespace null_profile
namespace compact_profile {
#include "compact_board/board_config.h"
}  // namespace compact_profile

#include "board/board.h"

extern "C" {
#include "unity.h"
}

// A board with supports_blit blits at most this many pixels per call.
static_assert(kBoardBlitMaxPixels > 0, "the blit limit");

void setUp() {}
void tearDown() {}

static void check_self_consistent(const BoardInfo &info) {
  TEST_ASSERT_NOT_NULL(info.id);
  TEST_ASSERT_NOT_NULL(info.display_name);
  TEST_ASSERT_TRUE(info.id[0] != '\0');
  for (const char *c = info.id; *c != '\0'; ++c) {
    TEST_ASSERT_TRUE_MESSAGE((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9'), info.id);
  }
  TEST_ASSERT_TRUE(info.native_width > 0 && info.native_height > 0);
  // What pages see is the native panel as wired or turned a quarter turn.
  const bool same =
      info.default_width == info.native_width && info.default_height == info.native_height;
  const bool turned =
      info.default_width == info.native_height && info.default_height == info.native_width;
  TEST_ASSERT_TRUE_MESSAGE(same || turned, info.id);
  if (info.shape == DisplayShape::kRoundedRect || info.shape == DisplayShape::kRound) {
    TEST_ASSERT_TRUE_MESSAGE(info.bezel_clearance_px > 0, info.id);
  }
  TEST_ASSERT_TRUE_MESSAGE(info.flash_bytes >= 2u * 1024u * 1024u, info.id);
  // A whole number of erase sectors.
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, info.flash_bytes % 4096u, info.id);
}

static void test_amoled164_is_self_consistent(void) {
  check_self_consistent(amoled::kBoardInfo);
  TEST_ASSERT_EQUAL_STRING("amoled164", amoled::kBoardInfo.id);
}

static void test_lcd147_is_self_consistent(void) {
  check_self_consistent(lcd::kBoardInfo);
  TEST_ASSERT_EQUAL_STRING("lcd147", lcd::kBoardInfo.id);
}

static void test_the_host_profiles_are_self_consistent(void) {
  check_self_consistent(null_profile::kBoardInfo);
  check_self_consistent(compact_profile::kBoardInfo);
  // The compact profile is the small, touchless, blit-less panel the compact layouts are tested on.
  TEST_ASSERT_EQUAL_INT(320, compact_profile::kBoardInfo.default_width);
  TEST_ASSERT_EQUAL_INT(172, compact_profile::kBoardInfo.default_height);
  TEST_ASSERT_FALSE(compact_profile::kBoardInfo.supports_blit);
}

static void test_the_boards_differ_where_the_hardware_does(void) {
  TEST_ASSERT_TRUE(amoled::kBoardInfo.touch == TouchKind::kCapacitive);
  TEST_ASSERT_TRUE(amoled::kBoardInfo.rotation == RotationKind::kImu);
  TEST_ASSERT_TRUE(amoled::kBoardInfo.supports_blit);
  TEST_ASSERT_TRUE(lcd::kBoardInfo.touch == TouchKind::kNone);
  TEST_ASSERT_TRUE(lcd::kBoardInfo.rotation == RotationKind::kFixed);
  TEST_ASSERT_FALSE(lcd::kBoardInfo.supports_blit);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_amoled164_is_self_consistent);
  RUN_TEST(test_lcd147_is_self_consistent);
  RUN_TEST(test_the_host_profiles_are_self_consistent);
  RUN_TEST(test_the_boards_differ_where_the_hardware_does);
  return UNITY_END();
}
