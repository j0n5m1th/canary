// Every function of src/board/board.h exists in the null board (tests/fakes/boards/null_board/), taken by
// address with its declared signature. A function added to board.h and not to board_null.cpp stops
// this test linking, which is the cue that each real board needs it as well.

#include "board/board.h"
#include "board/board_info.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {

// One entry per board.h function; the type of each member is the declaration's own.
struct BoardInterface {
  void (*init)();
  lv_display_t *(*init_lvgl)();
  BoardGesture (*poll)();
  BoardHold (*hold)();
  void (*note_activity)();
  void (*set_display_held_on)(bool);
  void (*set_robot_state)(const robot_contact::RobotState &);
  void (*set_render_orientation)(RenderOrientation);
  bool (*diagnostics_orientation)(char *, size_t);
  bool (*diagnostics_touch_status)(char *, size_t);
  bool (*blit)(const lv_area_t &, const uint16_t *, int32_t);
};

const BoardInterface kBoard = {
    canary_board_init,
    canary_board_init_lvgl,
    canary_board_poll,
    canary_board_hold,
    canary_board_note_activity,
    canary_board_set_display_held_on,
    canary_board_set_robot_state,
    canary_board_set_render_orientation,
    canary_board_diagnostics_orientation,
    canary_board_diagnostics_touch_status,
    canary_board_blit,
};

}  // namespace

static void test_every_board_function_is_implemented(void) {
  TEST_ASSERT_TRUE(kBoard.init != nullptr);
  TEST_ASSERT_TRUE(kBoard.init_lvgl != nullptr);
  TEST_ASSERT_TRUE(kBoard.poll != nullptr);
  TEST_ASSERT_TRUE(kBoard.hold != nullptr);
  TEST_ASSERT_TRUE(kBoard.note_activity != nullptr);
  TEST_ASSERT_TRUE(kBoard.set_display_held_on != nullptr);
  TEST_ASSERT_TRUE(kBoard.set_robot_state != nullptr);
  TEST_ASSERT_TRUE(kBoard.set_render_orientation != nullptr);
  TEST_ASSERT_TRUE(kBoard.diagnostics_orientation != nullptr);
  TEST_ASSERT_TRUE(kBoard.diagnostics_touch_status != nullptr);
  TEST_ASSERT_TRUE(kBoard.blit != nullptr);
}

static void test_the_null_board_does_nothing_and_says_so(void) {
  kBoard.init();
  kBoard.note_activity();
  kBoard.set_display_held_on(true);
  kBoard.set_robot_state(robot_contact::RobotState{});
  kBoard.set_render_orientation(RenderOrientation::kDynamic);

  TEST_ASSERT_TRUE(kBoard.poll() == BoardGesture::kNone);
  const BoardHold hold = kBoard.hold();
  TEST_ASSERT_FALSE(hold.active);

  char text[16] = "unchanged";
  TEST_ASSERT_FALSE(kBoard.diagnostics_orientation(text, sizeof(text)));
  TEST_ASSERT_FALSE(kBoard.diagnostics_touch_status(text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("unchanged", text);

  const lv_area_t area = {0, 0, 1, 1};
  const uint16_t pixels[4] = {};
  TEST_ASSERT_FALSE(canary_board_info().supports_blit);
  TEST_ASSERT_FALSE(kBoard.blit(area, pixels, 2));
}

static void test_the_null_board_creates_a_display_of_its_profile_size(void) {
  lv_init();
  lv_display_t *display = kBoard.init_lvgl();
  TEST_ASSERT_NOT_NULL(display);
  TEST_ASSERT_EQUAL_INT32(canary_board_info().default_width,
                          lv_display_get_horizontal_resolution(display));
  TEST_ASSERT_EQUAL_INT32(canary_board_info().default_height,
                          lv_display_get_vertical_resolution(display));
  TEST_ASSERT_EQUAL_STRING("null", canary_board_info().id);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_every_board_function_is_implemented);
  RUN_TEST(test_the_null_board_does_nothing_and_says_so);
  RUN_TEST(test_the_null_board_creates_a_display_of_its_profile_size);
  return UNITY_END();
}
