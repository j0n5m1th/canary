// BEHAVIOR: PAGE-020 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "input/hold_decision.h"

#include "pages/page.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {

bool opens(bool modal, bool owner, bool camera) {
  HoldFacts facts;
  facts.modal_open = modal;
  facts.on_long_press_owner = owner;
  facts.camera_view_up = camera;
  return hold_opens_menu(facts);
}

}  // namespace

// Every combination of the three facts: a hold opens the menu only when none of them is set.
void test_a_hold_opens_the_menu_only_when_no_fact_blocks_it() {
  for (int bits = 0; bits < 8; ++bits) {
    const bool modal = (bits & 1) != 0;
    const bool owner = (bits & 2) != 0;
    const bool camera = (bits & 4) != 0;
    TEST_ASSERT_EQUAL_INT_MESSAGE(bits == 0, opens(modal, owner, camera), "facts");
  }
}

// The kinds that act on a touch own a hold; every other kind leaves it to the System menu. A new
// kind states which in widget_types.def, so this list changes only when that decision does.
void test_the_kinds_that_act_on_a_touch_own_a_long_press() {
  const WidgetType owners[] = {WidgetType::kNT4CommandButton, WidgetType::kNT4Selectable,
                               WidgetType::kNT4ButtonGroup,   WidgetType::kNT4ToggleSwitch,
                               WidgetType::kNT4NumberSlider,  WidgetType::kAlertCount};
  size_t found = 0;
  for (size_t i = 0; i < kWidgetTypeCount; ++i) {
    const WidgetType type = static_cast<WidgetType>(i);
    bool is_owner = false;
    for (WidgetType owner : owners) {
      is_owner = is_owner || owner == type;
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(is_owner, widget_type_owns_long_press(type), "kind");
    found += is_owner ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_UINT(sizeof(owners) / sizeof(owners[0]), found);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_hold_opens_the_menu_only_when_no_fact_blocks_it);
  RUN_TEST(test_the_kinds_that_act_on_a_touch_own_a_long_press);
  return UNITY_END();
}
