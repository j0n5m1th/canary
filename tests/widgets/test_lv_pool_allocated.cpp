// LVPoolAllocated: an object of a derived class made with `new` lives in LVGL's memory pool (not
// the tiny C heap) and goes back to it on delete; objects not made with `new` are unaffected. The
// firmware's large per-widget objects (the Selectable's 1 KB option list) depend on this.

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_pool_allocated.h"

extern "C" {
#include "unity.h"
}

namespace {

struct PoolBlock : LVPoolAllocated {
  uint8_t bytes[1024];
};

size_t pool_free_bytes() {
  lv_mem_monitor_t monitor;
  lv_mem_monitor(&monitor);
  return monitor.free_size;
}

}  // namespace

void setUp() {
  lv_init();
}
void tearDown() {
  lv_deinit();
}

static void test_new_draws_from_the_lvgl_pool_and_delete_returns_it(void) {
  const size_t before = pool_free_bytes();
  auto *block = new PoolBlock;
  const size_t during = pool_free_bytes();
  TEST_ASSERT_TRUE_MESSAGE(before - during >= sizeof(PoolBlock),
                           "the object must come out of LVGL's pool");
  delete block;
  TEST_ASSERT_EQUAL_UINT(before, pool_free_bytes());
}

static void test_the_block_is_usable_memory(void) {
  auto *block = new PoolBlock;
  for (size_t i = 0; i < sizeof(block->bytes); ++i) {
    block->bytes[i] = static_cast<uint8_t>(i);
  }
  TEST_ASSERT_EQUAL_UINT8(0xff, block->bytes[255]);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(1023), block->bytes[1023]);
  delete block;
}

static void test_an_object_on_the_stack_does_not_touch_the_pool(void) {
  const size_t before = pool_free_bytes();
  {
    PoolBlock on_stack;
    on_stack.bytes[0] = 1;
    TEST_ASSERT_EQUAL_UINT8(1, on_stack.bytes[0]);
    TEST_ASSERT_EQUAL_UINT(before, pool_free_bytes());
  }
  TEST_ASSERT_EQUAL_UINT(before, pool_free_bytes());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_new_draws_from_the_lvgl_pool_and_delete_returns_it);
  RUN_TEST(test_the_block_is_usable_memory);
  RUN_TEST(test_an_object_on_the_stack_does_not_touch_the_pool);
  return UNITY_END();
}
