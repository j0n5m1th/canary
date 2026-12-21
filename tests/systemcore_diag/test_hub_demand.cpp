// The hub's on-demand topic groups (src/systemcore_diag/hub_demand.h): wanted groups are subscribed one at a
// time, one topic per gap, an unwanted one is let go after a grace period, a topic the client could not send
// is tried again, and nothing happens while the hub is down. Driven through want() and step() with a fake
// client that records each topic it is asked to send.

#include "hub_demand.h"

#include <cstring>
#include <vector>

extern "C" {
#include "unity.h"
}

using hub_demand::Demand;
using hub_demand::Kind;
using hub_demand::kOwedRetryMs;
using hub_demand::kSubscribeGapMs;
using hub_demand::kWantedForMs;
using hub_demand::Result;

void setUp() {}
void tearDown() {}

namespace {

struct Sent {
  Kind kind;
  size_t topic;
};

// The client: records what it is asked to send, and answers with `answer` once (then kSent again).
struct FakeClient {
  std::vector<Sent> sent;
  unsigned calls = 0;
  Result answer = Result::kSent;

  Result operator()(Kind kind, size_t topic) {
    ++calls;
    const Result result = answer;
    answer = Result::kSent;
    if (result == Result::kSent) {
      sent.push_back({kind, topic});
    }
    return result;
  }
};

std::vector<size_t> topics_of(systemcore_diag_group_t group) {
  std::vector<size_t> topics;
  for (size_t i = 0; i < SYSDIAG_TOPIC_COUNT; ++i) {
    if (systemcore_diag_topic_group(static_cast<systemcore_diag_topic_t>(i)) == group) {
      topics.push_back(i);
    }
  }
  return topics;
}

// Steps once; true unless the client failed for good.
bool step(Demand &demand, FakeClient &client, uint32_t now, bool open = true) {
  return demand.step(now, open, client);
}

// Steps one gap at a time from `now` until every group is done: a step that finishes a group sends nothing,
// so an idle step is repeated once at the same time to see whether another group starts.
uint32_t drain(Demand &demand, FakeClient &client, uint32_t now) {
  for (int i = 0; i < 200; ++i) {
    const size_t before = client.sent.size();
    TEST_ASSERT_TRUE(step(demand, client, now));
    if (!demand.busy() && client.sent.size() == before) {
      TEST_ASSERT_TRUE(step(demand, client, now));
      if (!demand.busy() && client.sent.size() == before) {
        return now;
      }
    }
    now += kSubscribeGapMs;
  }
  TEST_FAIL_MESSAGE("the demand module never went idle");
  return now;
}

size_t count_of(const FakeClient &client, Kind kind) {
  size_t n = 0;
  for (const Sent &s : client.sent) {
    n += s.kind == kind;
  }
  return n;
}

// Gives SYSDIAG_BROWNOUT (a POWER group topic) a value, as the hub's announce and first value would.
void seed_power_value() {
  systemcore_diag_protocol_reset();
  systemcore_diag_protocol_ingest_announce_name(SYSDIAG_BROWNOUT + 1,
                                                kSystemcoreDiagTopicNames[SYSDIAG_BROWNOUT]);
  const uint8_t record[] = {0x94, SYSDIAG_BROWNOUT + 1, 0x00, 0x02, 0x00};
  systemcore_diag_protocol_ingest_binary_frame(record, sizeof(record));
}

bool power_value_is_valid() {
  int64_t value = 0;
  return systemcore_diag_get_int(SYSDIAG_BROWNOUT, &value);
}

}  // namespace

static void test_nothing_is_subscribed_until_a_widget_asks(void) {
  Demand demand;
  FakeClient client;
  TEST_ASSERT_TRUE(step(demand, client, 0));
  TEST_ASSERT_TRUE(step(demand, client, 1000000));
  TEST_ASSERT_EQUAL_UINT(0, client.calls);
  TEST_ASSERT_FALSE(demand.busy());
}

// BEHAVIOR: SYSDIAG-008
static void test_a_wanted_group_is_subscribed_once_topic_by_topic(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_NET, 100);
  drain(demand, client, 100);
  const std::vector<size_t> topics = topics_of(SYSDIAG_GROUP_NET);
  TEST_ASSERT_TRUE(topics.size() > 1);
  TEST_ASSERT_EQUAL_UINT(topics.size(), client.sent.size());
  for (size_t i = 0; i < topics.size(); ++i) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Kind::kSubscribe),
                          static_cast<int>(client.sent[i].kind));
    TEST_ASSERT_EQUAL_UINT(topics[i], client.sent[i].topic);
  }
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_NET));
  // Asking again (every poll does) changes nothing.
  demand.want(SYSDIAG_GROUP_NET, 1000);
  drain(demand, client, 1000);
  TEST_ASSERT_EQUAL_UINT(topics.size(), client.sent.size());
}

// The hub batches the requests that reach it within one tick into one reply, so subscribes are paced.
// BEHAVIOR: SYSDIAG-008
static void test_subscribes_are_paced_one_topic_per_gap(void) {
  // Measured on a real hub: requests inside one ~100 ms tick come back as one batched reply.
  TEST_ASSERT_GREATER_THAN_UINT32(100, kSubscribeGapMs);
  TEST_ASSERT_LESS_THAN_UINT32(kWantedForMs / 10, kSubscribeGapMs);

  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_NET, 1000);
  step(demand, client, 1000);
  TEST_ASSERT_EQUAL_UINT(1, client.sent.size());
  step(demand, client, 1000 + kSubscribeGapMs - 1);
  TEST_ASSERT_EQUAL_UINT(1, client.sent.size());  // not before the gap has passed
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_NET));
  step(demand, client, 1000 + kSubscribeGapMs);
  TEST_ASSERT_EQUAL_UINT(2, client.sent.size());
  TEST_ASSERT_TRUE(
      demand.busy());  // the group counts as subscribed only once its last topic is out
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_NET));
}

// BEHAVIOR: SYSDIAG-008
static void test_a_group_is_let_go_a_grace_period_after_the_last_ask_all_at_once(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_NET, 0);
  drain(demand, client, 0);
  client.sent.clear();
  // Still wanted just before the grace period ends.
  step(demand, client, kWantedForMs - 1);
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
  // Letting a group go sends no replies worth pacing: every unsubscribe goes out in the one step.
  step(demand, client, kWantedForMs);
  const std::vector<size_t> topics = topics_of(SYSDIAG_GROUP_NET);
  TEST_ASSERT_EQUAL_UINT(topics.size(), client.sent.size());
  for (size_t i = 0; i < topics.size(); ++i) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Kind::kUnsubscribe),
                          static_cast<int>(client.sent[i].kind));
    TEST_ASSERT_EQUAL_UINT(topics[i], client.sent[i].topic);
  }
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_NET));
  TEST_ASSERT_FALSE(demand.busy());
  client.sent.clear();
  step(demand, client, kWantedForMs + 1);
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
}

// BEHAVIOR: SYSDIAG-008
static void test_each_ask_extends_the_grace_period(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_ROBOT, 0);
  drain(demand, client, 0);
  client.sent.clear();
  demand.want(SYSDIAG_GROUP_ROBOT, 4000);
  step(demand, client, kWantedForMs + 3000);
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
  step(demand, client, 4000 + kWantedForMs);
  TEST_ASSERT_TRUE(client.sent.size() > 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Kind::kUnsubscribe),
                        static_cast<int>(client.sent[0].kind));
}

static void test_a_dropped_group_is_subscribed_again_when_wanted_again(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_CAN_FPS, 0);
  drain(demand, client, 0);
  step(demand, client, kWantedForMs);  // dropped
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_CAN_FPS));
  client.sent.clear();
  demand.want(SYSDIAG_GROUP_CAN_FPS, kWantedForMs + 10);
  drain(demand, client, kWantedForMs + 10);
  TEST_ASSERT_EQUAL_UINT(topics_of(SYSDIAG_GROUP_CAN_FPS).size(), client.sent.size());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Kind::kSubscribe), static_cast<int>(client.sent[0].kind));
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_CAN_FPS));
}

// Subscribing comes before letting go, and one group is finished before the next starts.
static void test_subscribing_comes_before_letting_go_and_one_group_at_a_time(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_POWER, 0);
  drain(demand, client, 0);
  client.sent.clear();
  demand.want(SYSDIAG_GROUP_IO_LINK, kWantedForMs);  // power is now stale, io link is new
  demand.want(SYSDIAG_GROUP_FAULTS, kWantedForMs);
  drain(demand, client, kWantedForMs);

  std::vector<size_t> expected;
  for (const systemcore_diag_group_t g :
       {SYSDIAG_GROUP_IO_LINK, SYSDIAG_GROUP_FAULTS, SYSDIAG_GROUP_POWER}) {
    for (const size_t t : topics_of(g)) {
      expected.push_back(t);
    }
  }
  TEST_ASSERT_EQUAL_UINT(expected.size(), client.sent.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    TEST_ASSERT_EQUAL_UINT(expected[i], client.sent[i].topic);
  }
  TEST_ASSERT_EQUAL_UINT(topics_of(SYSDIAG_GROUP_POWER).size(),
                         count_of(client, Kind::kUnsubscribe));
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_IO_LINK));
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_FAULTS));
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_POWER));
}

// BEHAVIOR: SYSDIAG-008
static void test_nothing_happens_while_the_hub_is_not_open(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_IMU, 0);
  TEST_ASSERT_TRUE(step(demand, client, 0, false));
  TEST_ASSERT_EQUAL_UINT(0, client.calls);
  TEST_ASSERT_FALSE(demand.busy());
  // It is still wanted when the hub opens a moment later.
  TEST_ASSERT_TRUE(step(demand, client, 10, true));
  TEST_ASSERT_EQUAL_UINT(1, client.sent.size());
}

// A group part way through is dropped when the link ends; the next session starts it again from its first
// topic, so nothing is skipped and nothing is marked subscribed that the hub never fully got.
// BEHAVIOR: SYSDIAG-008
static void test_a_group_in_flight_is_abandoned_when_the_link_is_not_open(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_NET, 0);
  step(demand, client, 0);
  TEST_ASSERT_EQUAL_UINT(1, client.sent.size());
  TEST_ASSERT_TRUE(demand.busy());
  step(demand, client, kSubscribeGapMs, false);  // the link went down before the second topic
  TEST_ASSERT_EQUAL_UINT(1, client.sent.size());
  TEST_ASSERT_FALSE(demand.busy());
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_NET));

  demand.hub_closed();
  client.sent.clear();
  drain(demand, client, 2 * kSubscribeGapMs);
  const std::vector<size_t> topics = topics_of(SYSDIAG_GROUP_NET);
  TEST_ASSERT_EQUAL_UINT(topics.size(), client.sent.size());
  TEST_ASSERT_EQUAL_UINT(topics[0], client.sent[0].topic);
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_NET));
}

// BEHAVIOR: SYSDIAG-008
static void test_a_closed_hub_forgets_the_subscriptions_but_not_the_wants(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_IMU, 0);
  drain(demand, client, 0);
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_IMU));
  demand.hub_closed();
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_IMU));
  client.sent.clear();
  drain(demand, client, 1000);  // the next session
  TEST_ASSERT_EQUAL_UINT(1, client.sent.size());
  TEST_ASSERT_EQUAL_UINT(topics_of(SYSDIAG_GROUP_IMU)[0], client.sent[0].topic);
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_IMU));
}

// A topic the client could not send for lack of buffer is asked for again after the retry delay, not skipped
// and not sent twice; the group still finishes.
// BEHAVIOR: SYSDIAG-012
static void test_an_owed_subscribe_is_tried_again_after_the_retry_delay(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_NET, 0);
  client.answer = Result::kOwed;
  TEST_ASSERT_TRUE(step(demand, client, 0));
  TEST_ASSERT_EQUAL_UINT(1, client.calls);
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
  step(demand, client, kOwedRetryMs - 1);
  TEST_ASSERT_EQUAL_UINT(1, client.calls);  // not earlier
  drain(demand, client, kOwedRetryMs);
  const std::vector<size_t> topics = topics_of(SYSDIAG_GROUP_NET);
  TEST_ASSERT_EQUAL_UINT(topics.size(), client.sent.size());
  for (size_t i = 0; i < topics.size(); ++i) {
    TEST_ASSERT_EQUAL_UINT(topics[i], client.sent[i].topic);
  }
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_NET));
}

// BEHAVIOR: SYSDIAG-012
static void test_an_owed_unsubscribe_is_tried_again_after_the_retry_delay(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_NET, 0);
  drain(demand, client, 0);
  client.sent.clear();
  client.answer = Result::kOwed;
  step(demand, client, kWantedForMs);  // the first unsubscribe is refused
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_NET));  // still subscribed: not let go yet
  step(demand, client, kWantedForMs + kOwedRetryMs - 1);
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
  step(demand, client, kWantedForMs + kOwedRetryMs);
  TEST_ASSERT_EQUAL_UINT(topics_of(SYSDIAG_GROUP_NET).size(), client.sent.size());
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_NET));
}

// BEHAVIOR: SYSDIAG-012
static void test_a_send_that_failed_for_good_is_reported_and_the_close_resets_the_group(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_IMU, 0);
  client.answer = Result::kFailed;
  TEST_ASSERT_FALSE(step(demand, client, 0));  // the client closes the link
  demand.hub_closed();
  TEST_ASSERT_FALSE(demand.busy());
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_IMU));
}

static void test_the_core_group_and_bad_groups_need_no_ask(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_CORE, 0);
  demand.want(SYSDIAG_GROUP_COUNT, 0);
  // Past the last group, but still a value the enum can hold (its range is the 4 bits that cover COUNT = 11):
  // UBSan's enum check rejects a cast to anything wider, such as 99, so these are the largest out-of-range groups
  // a test can build.
  demand.want(static_cast<systemcore_diag_group_t>(SYSDIAG_GROUP_COUNT + 1), 0);
  demand.want(static_cast<systemcore_diag_group_t>(15), 0);
  step(demand, client, 0);
  TEST_ASSERT_EQUAL_UINT(0, client.calls);
}

static void test_the_grace_period_survives_the_millisecond_clock_wrapping(void) {
  Demand demand;
  FakeClient client;
  const uint32_t near_wrap = 0xFFFFFFFFu - 1000u;
  demand.want(SYSDIAG_GROUP_CONSOLE, near_wrap);
  drain(demand, client, near_wrap);
  TEST_ASSERT_TRUE(demand.subscribed(SYSDIAG_GROUP_CONSOLE));
  client.sent.clear();
  // 2 s later the clock has wrapped past zero; the group is still wanted, then let go after 5 s.
  step(demand, client, near_wrap + 2000u);
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
  step(demand, client, near_wrap + kWantedForMs);
  TEST_ASSERT_TRUE(client.sent.size() > 0);
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_CONSOLE));
}

// A group nobody asks for any more must stay let go, however long the board runs. A deadline left holding
// its elapsed value flips sign once the clock is 2^31 ms (~24.8 days) past it, and the group would read as
// wanted again with nobody asking; the expiry is folded on every step(), by the same network::Wanted the HTTP clients use.
static void test_a_let_go_group_stays_let_go_after_the_clock_passes_half_its_range(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_IMU, 1000);
  drain(demand, client, 1000);
  step(demand, client, 1000 + kWantedForMs);
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_IMU));
  client.sent.clear();
  const uint32_t twenty_five_days = 1000 + kWantedForMs + 0x80000000u + 1000u;
  step(demand, client, twenty_five_days);
  TEST_ASSERT_EQUAL_UINT(0, client.sent.size());
}

// The same while the hub is not open: step() is still polled, so the expiry is folded there too.
static void test_an_expired_ask_is_folded_even_while_the_hub_is_not_open(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_NET, 1000);
  step(demand, client, 1000 + kWantedForMs, false);
  const uint32_t twenty_five_days = 1000 + kWantedForMs + 0x80000000u + 1000u;
  step(demand, client, twenty_five_days, true);
  TEST_ASSERT_EQUAL_UINT(0, client.calls);
}

static void test_every_on_demand_group_can_be_wanted_and_dropped(void) {
  Demand demand;
  FakeClient client;
  size_t on_demand_topics = 0;
  for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
    on_demand_topics += topics_of(static_cast<systemcore_diag_group_t>(g)).size();
  }
  // A page that reads every group keeps asking while the paced subscribes take their time.
  uint32_t now = 0;
  while (client.sent.size() < on_demand_topics && now < 100 * kWantedForMs) {
    for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
      demand.want(static_cast<systemcore_diag_group_t>(g), now);
    }
    step(demand, client, now);
    now += kSubscribeGapMs;
  }
  now = drain(demand, client, now);
  TEST_ASSERT_EQUAL_UINT(on_demand_topics, count_of(client, Kind::kSubscribe));
  for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
    TEST_ASSERT_TRUE(demand.subscribed(static_cast<systemcore_diag_group_t>(g)));
  }
  drain(demand, client, now + kWantedForMs);
  TEST_ASSERT_EQUAL_UINT(on_demand_topics, count_of(client, Kind::kUnsubscribe));
  for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
    TEST_ASSERT_FALSE(demand.subscribed(static_cast<systemcore_diag_group_t>(g)));
  }
}

// A let-go group's values are forgotten when its last unsubscribe is out, not before: the hub stops
// sending them, so a widget must not keep showing the last one.
// BEHAVIOR: SYSDIAG-008
static void test_a_let_go_groups_values_are_forgotten_with_its_last_unsubscribe(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_POWER, 0);
  drain(demand, client, 0);
  seed_power_value();
  TEST_ASSERT_TRUE(power_value_is_valid());
  const std::vector<size_t> topics = topics_of(SYSDIAG_GROUP_POWER);
  size_t unsubscribed = 0;
  TEST_ASSERT_TRUE(demand.step(kWantedForMs, true, [&](Kind kind, size_t topic) {
    TEST_ASSERT_TRUE(power_value_is_valid());  // still valid as the last unsubscribe is sent
    unsubscribed += kind == Kind::kUnsubscribe;
    return client(kind, topic);
  }));
  TEST_ASSERT_EQUAL_UINT(topics.size(), unsubscribed);
  TEST_ASSERT_FALSE(demand.subscribed(SYSDIAG_GROUP_POWER));
  TEST_ASSERT_FALSE(power_value_is_valid());
}

// A let-go cut short by the link going down does not invalidate: the client's close() forgets every
// on-demand group itself.
static void test_a_let_go_cut_short_by_link_loss_leaves_the_values_to_the_close(void) {
  Demand demand;
  FakeClient client;
  demand.want(SYSDIAG_GROUP_POWER, 0);
  drain(demand, client, 0);
  seed_power_value();
  unsigned calls = 0;
  TEST_ASSERT_TRUE(demand.step(kWantedForMs, true, [&](Kind kind, size_t topic) {
    return ++calls == 1 ? client(kind, topic) : Result::kOwed;  // the second topic is owed
  }));
  TEST_ASSERT_TRUE(demand.busy());
  step(demand, client, kWantedForMs + kOwedRetryMs, false);  // the link went down
  TEST_ASSERT_FALSE(demand.busy());
  TEST_ASSERT_TRUE(power_value_is_valid());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_subscribed_until_a_widget_asks);
  RUN_TEST(test_a_wanted_group_is_subscribed_once_topic_by_topic);
  RUN_TEST(test_subscribes_are_paced_one_topic_per_gap);
  RUN_TEST(test_a_group_is_let_go_a_grace_period_after_the_last_ask_all_at_once);
  RUN_TEST(test_each_ask_extends_the_grace_period);
  RUN_TEST(test_a_dropped_group_is_subscribed_again_when_wanted_again);
  RUN_TEST(test_subscribing_comes_before_letting_go_and_one_group_at_a_time);
  RUN_TEST(test_nothing_happens_while_the_hub_is_not_open);
  RUN_TEST(test_a_group_in_flight_is_abandoned_when_the_link_is_not_open);
  RUN_TEST(test_a_closed_hub_forgets_the_subscriptions_but_not_the_wants);
  RUN_TEST(test_an_owed_subscribe_is_tried_again_after_the_retry_delay);
  RUN_TEST(test_an_owed_unsubscribe_is_tried_again_after_the_retry_delay);
  RUN_TEST(test_a_send_that_failed_for_good_is_reported_and_the_close_resets_the_group);
  RUN_TEST(test_the_core_group_and_bad_groups_need_no_ask);
  RUN_TEST(test_the_grace_period_survives_the_millisecond_clock_wrapping);
  RUN_TEST(test_a_let_go_group_stays_let_go_after_the_clock_passes_half_its_range);
  RUN_TEST(test_an_expired_ask_is_folded_even_while_the_hub_is_not_open);
  RUN_TEST(test_every_on_demand_group_can_be_wanted_and_dropped);
  RUN_TEST(test_a_let_go_groups_values_are_forgotten_with_its_last_unsubscribe);
  RUN_TEST(test_a_let_go_cut_short_by_link_loss_leaves_the_values_to_the_close);
  return UNITY_END();
}
