// BEHAVIOR: NT4-CONN-015 (see docs/internals/behavior.md)
//
// src/canary_nt4/nt4_solo.c, the real file, against a stubbed NT4 client: which topics exist, the
// session,
// and whether the board was told to serve the plain topics.

#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "canary_nt4/nt4_canary_publishers.h"
#include "canary_nt4/nt4_solo.h"
#include "identity/device_identity.h"
#include "unity.h"

namespace {

std::vector<std::string> s_table;  // every topic name the board has, stale ones included
std::set<std::string> s_live;      // the ones announced in this session
uint32_t s_session;
uint32_t s_now;
bool s_plain;
unsigned s_changes;

std::string topic(const char *id, const char *leaf) {
  return std::string(DEVICE_TOPIC_ROOT) + id + "/" + leaf;
}
void announce(const char *id, const char *leaf) {
  s_table.push_back(topic(id, leaf));
  s_live.insert(s_table.back());
}
void unannounce(const char *id, const char *leaf) {
  const std::string name = topic(id, leaf);
  s_live.erase(name);
  for (size_t i = 0; i < s_table.size(); ++i) {
    if (s_table[i] == name) {
      s_table.erase(s_table.begin() + i);
      return;
    }
  }
}
void run_for(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 50) {
    nt4_solo_poll(s_now += 50);
  }
}
void reconnect() {
  ++s_session;
  s_plain = false;  // the publishers forget everything with the session
}

}  // namespace

extern "C" {
uint32_t nt4_session_id(void) {
  return s_session;
}
bool nt4_watch_devices(void) {
  return s_session != 0;
}
void nt4_set_plain_topics(bool on) {
  s_plain = on;
  ++s_changes;
}
size_t nt4_topic_count(void) {
  return s_table.size();
}
const char *nt4_name_at(size_t i) {
  return i < s_table.size() ? s_table[i].c_str() : nullptr;
}
bool nt4_get_announced_type(const char *name, char *out, size_t out_size) {
  for (const std::string &have : s_table) {
    if (have == name) {
      std::snprintf(out, out_size, "json");
      return true;
    }
  }
  return false;
}
void nt4_forget_unannounced(const char *name) {
  if (s_live.count(name) != 0) {
    return;
  }
  for (size_t i = 0; i < s_table.size(); ++i) {
    if (s_table[i] == name) {
      s_table.erase(s_table.begin() + i);
      return;
    }
  }
}
}

void setUp(void) {
  s_table.clear();
  s_live.clear();
  s_changes = 0;
  reconnect();
}
void tearDown(void) {}

static void test_alone_it_serves_the_plain_topics_after_the_settle_time(void) {
  run_for(NT4_SOLO_SETTLE_MS - 200);
  TEST_ASSERT_FALSE(s_plain);
  run_for(700);
  TEST_ASSERT_TRUE(s_plain);
  run_for(10000);
  TEST_ASSERT_EQUAL_UINT(1, s_changes);  // told once, not every poll
}

static void test_it_never_serves_them_beside_another_board(void) {
  announce("A58269", "Status/Info");
  run_for(20000);
  TEST_ASSERT_FALSE(s_plain);
}

static void test_it_withdraws_them_when_a_board_appears_and_takes_them_back_when_it_goes(void) {
  run_for(5000);
  TEST_ASSERT_TRUE(s_plain);
  announce("A58269", "Status/Info");
  run_for(500);
  TEST_ASSERT_FALSE(s_plain);
  unannounce("A58269", "Status/Info");
  run_for(500);
  TEST_ASSERT_TRUE(s_plain);
}

// A robot program writing to a Board that is not there must not look like a second one.
static void test_only_a_boards_own_status_counts(void) {
  announce("A58269", "ActivePage");
  announce("A58269", "AccentColor");
  announce(device_id(), "Status/Info");  // itself
  run_for(5000);
  TEST_ASSERT_TRUE(s_plain);
}

static void test_a_name_kept_from_an_earlier_session_does_not_count(void) {
  announce("A58269", "Status/Info");
  s_live.clear();  // reconnected: not announced again
  run_for(5000);
  TEST_ASSERT_TRUE(s_plain);
}

static void test_a_new_session_settles_again_and_a_dropped_one_counts_no_time(void) {
  run_for(5000);
  reconnect();
  run_for(NT4_SOLO_SETTLE_MS - 200);
  TEST_ASSERT_FALSE(s_plain);
  run_for(700);
  TEST_ASSERT_TRUE(s_plain);
  const uint32_t session = s_session;
  s_session = 0;
  s_plain = false;
  run_for(20000);
  TEST_ASSERT_FALSE(s_plain);
  s_session = session + 1;
  run_for(NT4_SOLO_SETTLE_MS - 200);
  TEST_ASSERT_FALSE(s_plain);
  run_for(700);
  TEST_ASSERT_TRUE(s_plain);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_alone_it_serves_the_plain_topics_after_the_settle_time);
  RUN_TEST(test_it_never_serves_them_beside_another_board);
  RUN_TEST(test_it_withdraws_them_when_a_board_appears_and_takes_them_back_when_it_goes);
  RUN_TEST(test_only_a_boards_own_status_counts);
  RUN_TEST(test_a_name_kept_from_an_earlier_session_does_not_count);
  RUN_TEST(test_a_new_session_settles_again_and_a_dropped_one_counts_no_time);
  return UNITY_END();
}
