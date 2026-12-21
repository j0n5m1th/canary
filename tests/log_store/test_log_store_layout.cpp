// Where saved logs go in flash and how the store keeps itself from filling up: the ring
// planner, the record header and the name sanitizer (pure; the flash writer only executes this).

#include "log_store/log_store_layout.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "unity.h"
}

using namespace log_store;

void setUp() {}
void tearDown() {}

// 12 MiB region on a 16 MiB flash.
static constexpr uint32_t kRegion = region_sectors(16u * 1024u * 1024u);

static uint32_t write(Index &idx, uint32_t len) {
  const WritePlan p = plan_write(idx, kRegion, len);
  TEST_ASSERT_EQUAL(Reject::kNone, p.reject);
  commit(idx, p, len);
  return p.seq;
}

static void test_region_is_everything_above_4_mib(void) {
  TEST_ASSERT_EQUAL_UINT32(3072, kRegion);
  TEST_ASSERT_EQUAL_UINT32(0, region_sectors(4u * 1024u * 1024u));
  TEST_ASSERT_EQUAL_UINT32(0, region_sectors(2u * 1024u * 1024u));
}

static void test_a_record_is_a_header_sector_plus_payload(void) {
  TEST_ASSERT_EQUAL_UINT32(2, record_sectors(1));
  TEST_ASSERT_EQUAL_UINT32(2, record_sectors(4096));
  TEST_ASSERT_EQUAL_UINT32(3, record_sectors(4097));
  TEST_ASSERT_EQUAL_UINT32(1 + 107, record_sectors(436408));
}

static void test_first_write_starts_at_the_beginning(void) {
  Index idx;
  const WritePlan p = plan_write(idx, kRegion, 436408);
  TEST_ASSERT_EQUAL(Reject::kNone, p.reject);
  TEST_ASSERT_EQUAL_UINT32(0, p.first_sector);
  TEST_ASSERT_EQUAL_UINT32(0, p.evict_count);
  TEST_ASSERT_EQUAL_UINT32(1, p.seq);
}

static void test_writes_follow_each_other_and_nothing_is_evicted_while_there_is_room(void) {
  Index idx;
  write(idx, 436408);
  const WritePlan p = plan_write(idx, kRegion, 436408);
  TEST_ASSERT_EQUAL_UINT32(108, p.first_sector);
  TEST_ASSERT_EQUAL_UINT32(0, p.evict_count);
  TEST_ASSERT_EQUAL_UINT32(2, p.seq);
}

static void test_the_oldest_record_goes_first_when_the_region_is_full(void) {
  Index idx;
  // Records of 1 MiB payload: 257 sectors each, 11 fit in 3072 sectors (2827), the 12th wraps.
  for (int i = 0; i < 11; ++i)
    write(idx, 1024u * 1024u);
  TEST_ASSERT_EQUAL_UINT32(11, idx.count());
  const WritePlan p = plan_write(idx, kRegion, 1024u * 1024u);
  TEST_ASSERT_EQUAL_UINT32(0, p.first_sector);
  TEST_ASSERT_EQUAL_UINT32(1, p.evict_count);
  TEST_ASSERT_EQUAL_UINT32(1, p.evict_seqs[0]);  // seq 1 was the oldest
}

static void test_the_record_count_is_capped_by_evicting_the_oldest(void) {
  Index idx;
  for (uint32_t i = 0; i < kMaxRecords; ++i)
    write(idx, 1);  // 2 sectors each
  TEST_ASSERT_EQUAL_UINT32(kMaxRecords, idx.count());
  const WritePlan p = plan_write(idx, kRegion, 1);
  TEST_ASSERT_EQUAL_UINT32(1, p.evict_count);
  TEST_ASSERT_EQUAL_UINT32(1, p.evict_seqs[0]);
  commit(idx, p, 1);
  TEST_ASSERT_EQUAL_UINT32(kMaxRecords, idx.count());
  TEST_ASSERT_EQUAL_UINT32(2, idx.at(0).seq);
  TEST_ASSERT_EQUAL_UINT32(kMaxRecords + 1, idx.newest()->seq);
}

static void test_refusals(void) {
  Index idx;
  TEST_ASSERT_EQUAL(Reject::kDisabled, plan_write(idx, 0, 100).reject);
  TEST_ASSERT_EQUAL(Reject::kEmpty, plan_write(idx, kRegion, 0).reject);
  // A third of the region (1024 sectors) is the largest record, header sector included.
  TEST_ASSERT_EQUAL(Reject::kNone, plan_write(idx, kRegion, 1023u * kSectorBytes).reject);
  TEST_ASSERT_EQUAL(Reject::kTooLarge, plan_write(idx, kRegion, 1023u * kSectorBytes + 1u).reject);
}

// Property: whatever sequence of sizes is written, the newest record is never lost, records
// never overlap or leave the region, and the count and order stay sane.
static void test_random_writes_never_lose_the_newest_or_overlap(void) {
  Index idx;
  std::srand(12345);
  for (int n = 0; n < 20000; ++n) {
    const uint32_t len = 1u + static_cast<uint32_t>(std::rand()) % (1023u * kSectorBytes);
    const WritePlan p = plan_write(idx, kRegion, len);
    TEST_ASSERT_EQUAL(Reject::kNone, p.reject);
    const uint32_t before_newest = idx.count() ? idx.newest()->seq : 0;
    for (uint32_t i = 0; i < p.evict_count; ++i)
      TEST_ASSERT_NOT_EQUAL(before_newest, p.evict_seqs[i]);
    TEST_ASSERT_TRUE(p.first_sector + p.sector_count <= kRegion);
    commit(idx, p, len);

    TEST_ASSERT_TRUE(idx.count() >= 1 && idx.count() <= kMaxRecords);
    TEST_ASSERT_EQUAL_UINT32(p.seq, idx.newest()->seq);
    TEST_ASSERT_TRUE(idx.used_sectors() <= kRegion);
    for (size_t i = 0; i < idx.count(); ++i) {
      const Record &a = idx.at(i);
      TEST_ASSERT_TRUE(a.first_sector + a.sector_count <= kRegion);
      if (i)
        TEST_ASSERT_TRUE(idx.at(i - 1).seq < a.seq);
      for (size_t j = i + 1; j < idx.count(); ++j)
        TEST_ASSERT_FALSE(Index::overlaps(idx.at(j), a.first_sector, a.sector_count));
    }
  }
}

static void test_rebuild_drops_stale_overlapping_headers_and_orders_oldest_first(void) {
  // A scan found four headers; seq 2's sectors were reused by the newer seq 5, and seq 4 lies
  // outside the region.
  const Record found[] = {{5, 10, 20, 1}, {2, 15, 10, 1}, {3, 100, 5, 1}, {4, 5000, 3, 1}};
  Index idx;
  idx.rebuild(found, 4, kRegion);
  TEST_ASSERT_EQUAL_UINT32(2, idx.count());
  TEST_ASSERT_EQUAL_UINT32(3, idx.at(0).seq);
  TEST_ASSERT_EQUAL_UINT32(5, idx.at(1).seq);
  TEST_ASSERT_EQUAL_UINT32(6, idx.next_seq());
}

static void test_header_round_trips_and_rejects_damage(void) {
  Header h;
  h.seq = 7;
  h.payload_len = 436408;
  h.payload_crc = 0xdeadbeefu;
  const char name[] = "support-bundle-robot-20261026-224309.zip";
  std::memcpy(h.name, name, sizeof name);
  uint8_t raw[kHeaderBytes];
  encode_header(h, raw);

  Header out;
  TEST_ASSERT_TRUE(decode_header(raw, out));
  TEST_ASSERT_EQUAL_UINT32(7, out.seq);
  TEST_ASSERT_EQUAL_UINT32(436408, out.payload_len);
  TEST_ASSERT_EQUAL_HEX32(0xdeadbeefu, out.payload_crc);
  TEST_ASSERT_EQUAL_STRING(h.name, out.name);

  raw[13] ^= 0x01;  // a flipped length bit
  TEST_ASSERT_FALSE(decode_header(raw, out));
}

static void test_erased_flash_and_a_zero_length_header_are_not_records(void) {
  uint8_t erased[kHeaderBytes];
  std::memset(erased, 0xff, sizeof erased);
  Header out;
  TEST_ASSERT_FALSE(decode_header(erased, out));

  Header h;  // payload_len 0
  uint8_t raw[kHeaderBytes];
  encode_header(h, raw);
  TEST_ASSERT_FALSE(decode_header(raw, out));
}

static void test_long_names_are_cut_and_unsafe_characters_replaced(void) {
  char out[kNameBytes];
  sanitize_name("support bundle/../x\\y.zip", out);
  TEST_ASSERT_EQUAL_STRING("support_bundle_.._x_y.zip", out);
  sanitize_name("", out);
  TEST_ASSERT_EQUAL_STRING("support-bundle.zip", out);
  sanitize_name(nullptr, out);
  TEST_ASSERT_EQUAL_STRING("support-bundle.zip", out);

  char longname[200];
  std::memset(longname, 'a', sizeof longname);
  longname[199] = '\0';
  sanitize_name(longname, out);
  TEST_ASSERT_EQUAL_UINT32(kNameBytes - 1, std::strlen(out));
}

static void test_crc32_matches_the_zip_check_value(void) {
  const uint8_t data[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  TEST_ASSERT_EQUAL_HEX32(0xcbf43926u, crc32_update(0, data, sizeof data));
  // Streaming in pieces gives the same answer.
  uint32_t c = crc32_update(0, data, 4);
  c = crc32_update(c, data + 4, 5);
  TEST_ASSERT_EQUAL_HEX32(0xcbf43926u, c);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_region_is_everything_above_4_mib);
  RUN_TEST(test_a_record_is_a_header_sector_plus_payload);
  RUN_TEST(test_first_write_starts_at_the_beginning);
  RUN_TEST(test_writes_follow_each_other_and_nothing_is_evicted_while_there_is_room);
  RUN_TEST(test_the_oldest_record_goes_first_when_the_region_is_full);
  RUN_TEST(test_the_record_count_is_capped_by_evicting_the_oldest);
  RUN_TEST(test_refusals);
  RUN_TEST(test_random_writes_never_lose_the_newest_or_overlap);
  RUN_TEST(test_rebuild_drops_stale_overlapping_headers_and_orders_oldest_first);
  RUN_TEST(test_header_round_trips_and_rejects_damage);
  RUN_TEST(test_erased_flash_and_a_zero_length_header_are_not_records);
  RUN_TEST(test_long_names_are_cut_and_unsafe_characters_replaced);
  RUN_TEST(test_crc32_matches_the_zip_check_value);
  return UNITY_END();
}
