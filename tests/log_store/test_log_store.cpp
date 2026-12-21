// log_store.cpp -- the one flash writer -- compiled for the host against a RAM flash that obeys real
// NOR rules (tests/fakes/pico_sdk/fake_flash.cpp): erase sets a sector to 0xFF, program only clears
// bits, offsets and lengths are aligned. The pure placement/eviction logic has its own test
// (test_log_store_layout); this one drives the state machine around it: init and its guards, the
// erase -> write -> commit order, what a failed erase or an abort leaves behind, eviction on disk,
// the export marker, and that a record written now is found again by a fresh scan after a "reboot".

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "fake_flash.h"
#include "hardware/watchdog.h"
#include "log_store/log_store.h"

extern "C" {
#include "unity.h"
}

// log_store.cpp asks whether core 1 runs (to park it around a flash job). The host has none, but
// answering "yes" routes every job through flash_safe_execute(), whose return value is how the fake
// reports an injected failure.
static bool s_core1_launched = true;
bool camera_stream_core1_launched() {
  return s_core1_launched;
}

using namespace log_store;

void setUp() {
  fake_flash_reset();
  s_core1_launched = true;
  TEST_ASSERT_TRUE(log_store_init());
}
void tearDown() {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      0, fake_flash_rule_violations(),
      "the store broke a NOR rule (misaligned op, or programmed a 0 -> 1)");
}

namespace {

std::vector<uint8_t> payload_of(size_t len, uint8_t seed) {
  std::vector<uint8_t> v(len);
  for (size_t i = 0; i < len; ++i) {
    v[i] = static_cast<uint8_t>(seed + i * 7);
  }
  return v;
}

void prepare_all() {
  int guard = 0;
  while (!log_store_prepare_step()) {
    TEST_ASSERT_FALSE_MESSAGE(log_store_failed(), "an erase failed");
    TEST_ASSERT_TRUE_MESSAGE(++guard < 10000, "prepare never finished");
  }
}

// Saves one record end to end, writing in odd-sized pieces to exercise the page buffer.
bool save(const char *name, const std::vector<uint8_t> &bytes) {
  if (log_store_begin(name, static_cast<uint32_t>(bytes.size())) != LogStoreBegin::kOk) {
    return false;
  }
  prepare_all();
  size_t pos = 0;
  size_t piece = 97;
  while (pos < bytes.size()) {
    const size_t n = bytes.size() - pos < piece ? bytes.size() - pos : piece;
    if (!log_store_write(bytes.data() + pos, n)) {
      return false;
    }
    pos += n;
    piece += 131;
  }
  return log_store_commit();
}

const uint8_t *sector(uint32_t region_sector) {
  return fake_flash_base() + kRegionOffsetBytes + region_sector * kSectorBytes;
}

}  // namespace

static void test_init_enables_the_store_on_a_16_mib_flash(void) {
  TEST_ASSERT_TRUE(log_store_enabled());
  TEST_ASSERT_EQUAL_UINT(ring_sectors(region_sectors(FAKE_FLASH_BYTES)),
                         log_store_region_sectors());
  TEST_ASSERT_EQUAL_UINT(0, log_store_count());
}

static void test_an_unrecognised_flash_size_keeps_the_store_off(void) {
  fake_flash_reset();
  fake_flash_set_jedec_capacity(0x10);  // 64 KiB: not a size to guess at
  TEST_ASSERT_FALSE(log_store_init());
  TEST_ASSERT_FALSE(log_store_enabled());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kDisabled),
                        static_cast<int>(log_store_begin("x", 100)));
}

static void test_a_record_round_trips_through_commit_and_a_fresh_scan(void) {
  const std::vector<uint8_t> bytes = payload_of(10000, 3);
  TEST_ASSERT_TRUE(save("first.txt", bytes));
  TEST_ASSERT_EQUAL_UINT(1, log_store_count());

  const Record r = log_store_index().at(0);
  TEST_ASSERT_EQUAL_UINT(bytes.size(), r.payload_len);
  TEST_ASSERT_EQUAL_MEMORY(bytes.data(), sector(r.first_sector + 1), bytes.size());
  Header h;
  TEST_ASSERT_TRUE(decode_header(sector(r.first_sector), h));
  TEST_ASSERT_EQUAL_STRING("first.txt", h.name);
  TEST_ASSERT_EQUAL_UINT32(crc32_update(0, bytes.data(), bytes.size()), h.payload_crc);

  // A reboot: a fresh init scans the flash and finds the same record.
  TEST_ASSERT_TRUE(log_store_init());
  TEST_ASSERT_EQUAL_UINT(1, log_store_count());
  TEST_ASSERT_EQUAL_UINT(bytes.size(), log_store_index().at(0).payload_len);
}

static void test_the_payload_cannot_be_written_before_the_erases_are_done(void) {
  const std::vector<uint8_t> bytes = payload_of(5000, 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kOk),
                        static_cast<int>(log_store_begin("early", 5000)));
  TEST_ASSERT_FALSE(log_store_write(bytes.data(), 16));
  TEST_ASSERT_TRUE(log_store_failed());
  TEST_ASSERT_EQUAL_UINT(0, fake_flash_program_count());
  log_store_abort();
}

static void test_commit_needs_every_declared_byte(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kOk),
                        static_cast<int>(log_store_begin("short", 5000)));
  prepare_all();
  const std::vector<uint8_t> bytes = payload_of(4000, 2);
  TEST_ASSERT_TRUE(log_store_write(bytes.data(), bytes.size()));
  TEST_ASSERT_FALSE(log_store_commit());
  log_store_abort();
  TEST_ASSERT_EQUAL_UINT(0, log_store_count());
}

static void test_a_second_begin_while_one_is_open_is_busy(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kOk),
                        static_cast<int>(log_store_begin("a", 100)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kBusy),
                        static_cast<int>(log_store_begin("b", 100)));
  log_store_abort();
}

static void test_an_aborted_record_leaves_no_header_and_the_rest_intact(void) {
  TEST_ASSERT_TRUE(save("keep", payload_of(3000, 9)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kOk),
                        static_cast<int>(log_store_begin("dropped", 20000)));
  prepare_all();
  const std::vector<uint8_t> part = payload_of(8000, 4);
  TEST_ASSERT_TRUE(log_store_write(part.data(), part.size()));
  log_store_abort();
  TEST_ASSERT_FALSE(log_store_busy());

  TEST_ASSERT_TRUE(log_store_init());
  TEST_ASSERT_EQUAL_UINT(1, log_store_count());
  Header h;
  TEST_ASSERT_TRUE(decode_header(sector(log_store_index().at(0).first_sector), h));
  TEST_ASSERT_EQUAL_STRING("keep", h.name);
}

static void test_a_failed_erase_fails_the_record_and_commit_refuses(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kOk),
                        static_cast<int>(log_store_begin("doomed", 9000)));
  fake_flash_fail_op_number(1);  // the second erase of the record's range
  int guard = 0;
  while (!log_store_failed() && !log_store_prepare_step() && ++guard < 100) {
  }
  TEST_ASSERT_TRUE(log_store_failed());
  TEST_ASSERT_FALSE(log_store_commit());
  log_store_abort();
  TEST_ASSERT_EQUAL_UINT(0, log_store_count());
}

static void test_a_failed_program_fails_the_record(void) {
  const std::vector<uint8_t> bytes = payload_of(4096, 5);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kOk),
                        static_cast<int>(log_store_begin("doomed", 4096)));
  prepare_all();
  fake_flash_fail_op_number(0);  // the first page program
  TEST_ASSERT_FALSE(log_store_write(bytes.data(), bytes.size()));
  TEST_ASSERT_TRUE(log_store_failed());
  log_store_abort();
  TEST_ASSERT_EQUAL_UINT(0, log_store_count());
}

static void test_the_record_count_cap_evicts_the_oldest_and_it_stays_gone_after_a_reboot(void) {
  for (uint32_t i = 0; i < kMaxRecords + 3; ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "r%u", static_cast<unsigned>(i));
    TEST_ASSERT_TRUE(save(name, payload_of(100, static_cast<uint8_t>(i))));
  }
  TEST_ASSERT_EQUAL_UINT(kMaxRecords, log_store_count());
  TEST_ASSERT_TRUE(log_store_init());
  TEST_ASSERT_EQUAL_UINT_MESSAGE(kMaxRecords, log_store_count(),
                                 "an evicted record's header must have been erased");
  // The oldest three (r0..r2) are gone, the newest is there.
  bool found_r0 = false;
  bool found_newest = false;
  for (size_t k = 0; k < log_store_index().count(); ++k) {
    Header h;
    TEST_ASSERT_TRUE(decode_header(sector(log_store_index().at(k).first_sector), h));
    found_r0 = found_r0 || std::strcmp(h.name, "r0") == 0;
    found_newest = found_newest || std::strcmp(h.name, "r34") == 0;
  }
  TEST_ASSERT_FALSE(found_r0);
  TEST_ASSERT_TRUE(found_newest);
}

static void test_a_full_ring_evicts_the_records_a_new_one_overlaps(void) {
  const uint32_t big_payload = (max_record_sectors(log_store_region_sectors()) - 1u) * kSectorBytes;
  for (int i = 0; i < 4; ++i) {  // four near-maximal records cannot all fit
    char name[16];
    std::snprintf(name, sizeof(name), "big%d", i);
    TEST_ASSERT_TRUE(save(name, payload_of(big_payload, static_cast<uint8_t>(i))));
  }
  TEST_ASSERT_TRUE_MESSAGE(log_store_count() < 4, "the oldest must have been evicted");
  const size_t before = log_store_count();
  TEST_ASSERT_TRUE(log_store_init());
  TEST_ASSERT_EQUAL_UINT(before, log_store_count());
  Header h;
  bool newest = false;
  for (size_t k = 0; k < log_store_index().count(); ++k) {
    TEST_ASSERT_TRUE(decode_header(sector(log_store_index().at(k).first_sector), h));
    newest = newest || std::strcmp(h.name, "big3") == 0;
  }
  TEST_ASSERT_TRUE_MESSAGE(newest, "the newest record is never the one evicted");
}

static void test_a_record_over_a_third_of_the_region_is_refused(void) {
  const uint32_t too_big = max_record_sectors(log_store_region_sectors()) * kSectorBytes + 1u;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kTooLarge),
                        static_cast<int>(log_store_begin("huge", too_big)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LogStoreBegin::kEmpty),
                        static_cast<int>(log_store_begin("none", 0)));
}

static void test_clear_all_erases_every_record(void) {
  TEST_ASSERT_TRUE(save("a", payload_of(500, 1)));
  TEST_ASSERT_TRUE(save("b", payload_of(500, 2)));
  TEST_ASSERT_TRUE(log_store_clear_all());
  TEST_ASSERT_EQUAL_UINT(0, log_store_count());
  TEST_ASSERT_TRUE(log_store_init());
  TEST_ASSERT_EQUAL_UINT(0, log_store_count());
}

static void test_the_export_marker_survives_a_reboot_and_clears(void) {
  TEST_ASSERT_FALSE(log_store_export_marker());
  TEST_ASSERT_TRUE(log_store_set_export_marker(true));
  TEST_ASSERT_TRUE(log_store_export_marker());
  TEST_ASSERT_TRUE(log_store_init());
  TEST_ASSERT_TRUE(log_store_export_marker());
  TEST_ASSERT_TRUE(log_store_set_export_marker(false));
  TEST_ASSERT_FALSE(log_store_export_marker());
  // The marker sector is not part of the ring: saving records never touches it.
  TEST_ASSERT_TRUE(log_store_set_export_marker(true));
  TEST_ASSERT_TRUE(save("x", payload_of(2000, 6)));
  TEST_ASSERT_TRUE(log_store_export_marker());
}

static void test_a_boot_that_died_inside_init_keeps_the_store_off_until_power_cycle(void) {
  fake_flash_reset();
  fake_watchdog_registers.scratch[3] = 0x4C534900u | 2u;  // "LSI", died at stage 2
  fake_watchdog_caused_reboot = true;
  TEST_ASSERT_FALSE(log_store_init());
  TEST_ASSERT_EQUAL_UINT8(2, log_store_died_stage());
  TEST_ASSERT_FALSE(log_store_enabled());
  // Still off on the next watchdog boot ("LSD"), whatever the flash says.
  TEST_ASSERT_FALSE(log_store_init());
  TEST_ASSERT_FALSE(log_store_enabled());
  // A power cycle clears the register: the store comes back.
  fake_watchdog_registers.scratch[3] = 0;
  fake_watchdog_caused_reboot = false;
  TEST_ASSERT_TRUE(log_store_init());
}

static void test_without_core1_the_jobs_still_run_directly(void) {
  s_core1_launched = false;
  TEST_ASSERT_TRUE(save("direct", payload_of(1500, 8)));
  TEST_ASSERT_EQUAL_UINT(1, log_store_count());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_init_enables_the_store_on_a_16_mib_flash);
  RUN_TEST(test_an_unrecognised_flash_size_keeps_the_store_off);
  RUN_TEST(test_a_record_round_trips_through_commit_and_a_fresh_scan);
  RUN_TEST(test_the_payload_cannot_be_written_before_the_erases_are_done);
  RUN_TEST(test_commit_needs_every_declared_byte);
  RUN_TEST(test_a_second_begin_while_one_is_open_is_busy);
  RUN_TEST(test_an_aborted_record_leaves_no_header_and_the_rest_intact);
  RUN_TEST(test_a_failed_erase_fails_the_record_and_commit_refuses);
  RUN_TEST(test_a_failed_program_fails_the_record);
  RUN_TEST(test_the_record_count_cap_evicts_the_oldest_and_it_stays_gone_after_a_reboot);
  RUN_TEST(test_a_full_ring_evicts_the_records_a_new_one_overlaps);
  RUN_TEST(test_a_record_over_a_third_of_the_region_is_refused);
  RUN_TEST(test_clear_all_erases_every_record);
  RUN_TEST(test_the_export_marker_survives_a_reboot_and_clears);
  RUN_TEST(test_a_boot_that_died_inside_init_keeps_the_store_off_until_power_cycle);
  RUN_TEST(test_without_core1_the_jobs_still_run_directly);
  return UNITY_END();
}
