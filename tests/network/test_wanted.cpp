// src/network/wanted.h: the claim readers make on a data source. An ask keeps the source wanted for the
// duration the caller gives it; an expired one is folded away by expire() so a stale deadline cannot age
// into the future when the uint32 millisecond clock wraps. Schedule (test_http_poll_schedule.cpp) and
// hub_demand.h (test_hub_demand.cpp) build on it.

#include <cstdint>

#include "network/wanted.h"

extern "C" {
#include "unity.h"
}

using network::Wanted;

namespace {

// Half the uint32 millisecond range, ~24.8 days: a deadline further off than this compares with the
// wrong sign, which is the window the fold is valid for.
constexpr uint32_t kHalfRange = 0x80000000u;
// An ask this far before the clock wraps, so its own deadline lands past zero.
constexpr uint32_t kNearWrap = 0xFFFFFFFFu - 1000u;

}  // namespace

void setUp() {}
void tearDown() {}

static void test_nothing_is_wanted_until_something_asks(void) {
  Wanted w;
  TEST_ASSERT_FALSE(w.wanted());
  w.expire(0);
  TEST_ASSERT_FALSE(w.wanted());
}

static void test_an_ask_is_wanted_until_exactly_its_deadline(void) {
  Wanted w;
  w.want(1000, 5000);
  w.expire(1000);
  TEST_ASSERT_TRUE(w.wanted());
  w.expire(5999);
  TEST_ASSERT_TRUE(w.wanted());
  w.expire(6000);  // the >= fold: the deadline itself is already let go
  TEST_ASSERT_FALSE(w.wanted());
}

static void test_each_ask_extends_the_claim(void) {
  Wanted w;
  w.want(0, 5000);
  w.want(4000, 5000);
  w.expire(8999);
  TEST_ASSERT_TRUE(w.wanted());
  w.expire(9000);
  TEST_ASSERT_FALSE(w.wanted());
}

static void test_the_claim_survives_the_clock_wrapping(void) {
  Wanted w;
  w.want(kNearWrap, 5000);
  w.expire(kNearWrap);
  TEST_ASSERT_TRUE(w.wanted());
  const uint32_t deadline = kNearWrap + 5000;
  static_assert(kNearWrap + 5000 < kNearWrap, "the deadline really does wrap");
  w.expire(deadline - 1);
  TEST_ASSERT_TRUE(w.wanted());
  w.expire(deadline);  // across the wrap too
  TEST_ASSERT_FALSE(w.wanted());
}

// An expired claim must stay let go, however long the clock runs on: a deadline left holding its elapsed
// value flips sign once the clock is 2^31 ms past it, which is why expire() must run on every pass.
static void test_an_expired_claim_stays_let_go_when_it_is_folded_on_every_pass(void) {
  Wanted w;
  w.want(1000, 5000);
  w.expire(6000);
  TEST_ASSERT_FALSE(w.wanted());
  w.expire(6000 + kHalfRange + 1000u);
  TEST_ASSERT_FALSE(w.wanted());
}

static void test_abort_drops_an_unexpired_claim_for_good(void) {
  Wanted w;
  w.want(0, 5000);
  TEST_ASSERT_TRUE(w.wanted());
  w.abort();
  TEST_ASSERT_FALSE(w.wanted());
  // And it stays dropped at a much later pass: no stale deadline to be revived by the fold.
  w.expire(kHalfRange + 7u);
  TEST_ASSERT_FALSE(w.wanted());
  w.want(kHalfRange + 7u, 5000);
  w.expire(kHalfRange + 7u);
  TEST_ASSERT_TRUE(w.wanted());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_wanted_until_something_asks);
  RUN_TEST(test_an_ask_is_wanted_until_exactly_its_deadline);
  RUN_TEST(test_each_ask_extends_the_claim);
  RUN_TEST(test_the_claim_survives_the_clock_wrapping);
  RUN_TEST(test_an_expired_claim_stays_let_go_when_it_is_folded_on_every_pass);
  RUN_TEST(test_abort_drops_an_unexpired_claim_for_good);
  return UNITY_END();
}
