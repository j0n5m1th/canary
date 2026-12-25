// BEHAVIOR: SYSMENU-012 (see docs/internals/behavior.md)
//
// src/log_store/log_turn.cpp, the real file, against a stubbed NT4 client: which topics exist, whether
// the board is connected, and what it publishes.

#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "canary_nt4/nt4_canary_publishers.h"
#include "identity/device_identity.h"
#include "log_store/log_turn.h"
#include "unity.h"

namespace {

std::vector<std::string> s_table;  // every topic name the board has, stale ones included
std::set<std::string> s_live;      // the ones the server has announced in this session
std::set<std::string> s_published;
std::vector<std::string> s_pool;  // topic of each publisher handle
bool s_connected;
bool s_watching;
uint32_t s_now;

std::string topic(const char *id, const char *leaf) {
  return std::string(DEVICE_TOPIC_ROOT) + id + "/Status/" + leaf;
}
void announce(const char *id, const char *leaf) {
  const std::string name = topic(id, leaf);
  for (const std::string &have : s_table) {
    if (have == name) {
      s_live.insert(name);
      return;
    }
  }
  s_table.push_back(name);
  s_live.insert(name);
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
bool publishing(const char *leaf) {
  return s_published.count(topic(device_id(), leaf)) != 0;
}
// Time passes, polled as the main loop does; true if the turn was granted by the end.
bool run_for(uint32_t ms) {
  bool granted = false;
  for (uint32_t t = 0; t <= ms; t += 50) {
    granted = log_turn::granted(s_now);
    s_now += 50;
  }
  return granted;
}

}  // namespace

extern "C" {
bool nt4_is_connected(void) {
  return s_connected;
}
bool nt4_watch_devices(void) {
  s_watching = s_connected;
  return s_watching;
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
      std::snprintf(out, out_size, "boolean");
      return true;
    }
  }
  return false;
}
void nt4_forget_unannounced(const char *name) {
  const std::string key = name;
  if (s_live.count(key) != 0) {
    return;
  }
  for (size_t i = 0; i < s_table.size(); ++i) {
    if (s_table[i] == key) {
      s_table.erase(s_table.begin() + i);
      return;
    }
  }
}
uint32_t nt4_publish_bool_start(const char *name) {
  s_pool.push_back(name);
  s_published.insert(name);
  return static_cast<uint32_t>(s_pool.size() - 1);
}
bool nt4_publish_bool_set(uint32_t, bool) {
  return true;
}
void nt4_publish_bool_stop(uint32_t id) {
  if (id < s_pool.size()) {
    s_published.erase(s_pool[id]);
  }
}
}

void setUp(void) {
  log_turn::release();
  s_table.clear();
  s_live.clear();
  s_published.clear();
  s_pool.clear();
  s_connected = true;
  s_watching = false;
  s_now = 10000;
}
void tearDown(void) {}

// This board is "000000" (no device_identity_init()), the lowest there is.

static void test_alone_the_turn_comes_after_the_settle_time(void) {
  log_turn::claim(s_now);
  TEST_ASSERT_TRUE(s_watching);
  TEST_ASSERT_TRUE(publishing("SaveWaiting"));
  TEST_ASSERT_FALSE(run_for(log_turn::kSettleMs - 100));
  TEST_ASSERT_FALSE(publishing("Saving"));
  TEST_ASSERT_TRUE(run_for(500));
  TEST_ASSERT_TRUE(publishing("Saving"));
  // Kept until the save ends: withdrawing it here could reach the server before Saving does (a
  // send that is being retried goes out in slot order), leaving a moment with neither.
  TEST_ASSERT_TRUE(publishing("SaveWaiting"));
}

static void test_release_removes_both_signals(void) {
  log_turn::claim(s_now);
  run_for(log_turn::kSettleMs + 500);
  log_turn::release();
  TEST_ASSERT_TRUE(s_published.empty());
  log_turn::claim(s_now);
  log_turn::release();
  TEST_ASSERT_TRUE(s_published.empty());
}

static void test_it_waits_while_another_board_is_saving_and_goes_when_it_stops(void) {
  announce("A58269", "Saving");
  log_turn::claim(s_now);
  TEST_ASSERT_FALSE(run_for(600000));
  TEST_ASSERT_TRUE(publishing("SaveWaiting"));
  unannounce("A58269", "Saving");
  TEST_ASSERT_TRUE(run_for(500));
}

static void test_a_higher_id_waiting_does_not_hold_it_up(void) {
  announce("A58269", "SaveWaiting");
  log_turn::claim(s_now);
  TEST_ASSERT_TRUE(run_for(log_turn::kSettleMs + 500));
}

static void test_a_lower_id_waiting_goes_first(void) {
  // A board whose ID sorts above the other's.
  const uint8_t raw[DEVICE_RAW_ID_BYTES] = {1, 2, 3, 4, 5, 6, 7, 8};
  device_identity_init(raw);
  TEST_ASSERT_TRUE(std::strcmp(device_id(), "000000") > 0);
  announce("000000", "SaveWaiting");
  log_turn::claim(s_now);
  TEST_ASSERT_FALSE(run_for(20000));
  unannounce("000000", "SaveWaiting");
  announce("000000", "Saving");  // it took its turn
  TEST_ASSERT_FALSE(run_for(20000));
  unannounce("000000", "Saving");
  TEST_ASSERT_TRUE(run_for(500));
}

static void test_its_own_announced_signals_do_not_block_it(void) {
  announce(device_id(), "Saving");
  announce(device_id(), "SaveWaiting");
  log_turn::claim(s_now);
  TEST_ASSERT_TRUE(run_for(log_turn::kSettleMs + 500));
}

static void test_a_signal_kept_from_an_earlier_session_does_not_count(void) {
  announce("A58269", "Saving");
  s_live.clear();  // reconnected: the server has not announced it again
  log_turn::claim(s_now);
  TEST_ASSERT_TRUE(run_for(log_turn::kSettleMs + 500));
}

static void test_disconnected_it_neither_goes_nor_counts_the_time(void) {
  s_connected = false;
  log_turn::claim(s_now);
  TEST_ASSERT_FALSE(run_for(20000));
  s_connected = true;
  TEST_ASSERT_FALSE(run_for(log_turn::kSettleMs - 200));
  TEST_ASSERT_TRUE(run_for(600));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_alone_the_turn_comes_after_the_settle_time);
  RUN_TEST(test_release_removes_both_signals);
  RUN_TEST(test_it_waits_while_another_board_is_saving_and_goes_when_it_stops);
  RUN_TEST(test_a_higher_id_waiting_does_not_hold_it_up);
  RUN_TEST(test_its_own_announced_signals_do_not_block_it);
  RUN_TEST(test_a_signal_kept_from_an_earlier_session_does_not_count);
  RUN_TEST(test_disconnected_it_neither_goes_nor_counts_the_time);
  RUN_TEST(test_a_lower_id_waiting_goes_first);  // last: it changes this board's ID
  return UNITY_END();
}
