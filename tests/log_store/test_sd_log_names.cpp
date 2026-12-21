// The pure half of the SD card log store: file names and the oldest-first space policy.

#include "log_store/sd_log_names.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

using namespace sd_log;

void setUp() {}
void tearDown() {}

static void test_names_carry_the_sequence_and_round_trip(void) {
  char name[kNameMax];
  TEST_ASSERT_TRUE(
      make_name(42, "support-bundle-robot-20261111-120000.zip", false, name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("00000042-support-bundle-robot-20261111-120000.zip", name);
  uint32_t seq = 0;
  TEST_ASSERT_TRUE(parse_seq(name, &seq));
  TEST_ASSERT_EQUAL_UINT32(42, seq);
  TEST_ASSERT_FALSE(is_part(name));

  TEST_ASSERT_TRUE(make_name(42, "b.zip", true, name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("00000042-b.zip.part", name);
  TEST_ASSERT_TRUE(is_part(name));
  // An unfinished download is never counted as a saved bundle.
  TEST_ASSERT_FALSE(parse_seq(name, &seq));

  char tiny[8];
  TEST_ASSERT_FALSE(make_name(1, "too-long-for-the-buffer.zip", false, tiny, sizeof(tiny)));
}

static void test_the_longest_sanitized_name_fits_a_long_file_name(void) {
  char name[log_store::kNameBytes];
  log_store::sanitize_name(
      "support-bundle-robot-with-a-very-long-name-that-goes-on-and-on-and-on-1234567890.zip", name);
  char file[kNameMax];
  TEST_ASSERT_TRUE(make_name(kMaxSeq, name, true, file, sizeof(file)));
  // FatFs is built with an 80 character long-file-name buffer.
  TEST_ASSERT_TRUE(std::strlen(file) <= 80);
}

static void test_the_numbers_run_on_and_then_run_out(void) {
  Tally t;
  TEST_ASSERT_EQUAL_UINT32(1, next_seq(t));
  t.add(41, 10);
  TEST_ASSERT_EQUAL_UINT32(42, next_seq(t));
  Tally last;
  last.add(kMaxSeq, 10);
  TEST_ASSERT_EQUAL_UINT32(0, next_seq(last));
  char name[kNameMax];
  TEST_ASSERT_FALSE(make_name(kMaxSeq + 1, "x.zip", false, name, sizeof(name)));
}

static void test_only_a_fat_card_is_handed_to_the_host(void) {
  uint8_t s[512] = {};
  TEST_ASSERT_FALSE(boot_sector_looks_fat(s));  // a blank card
  s[510] = 0x55;
  s[511] = 0xAA;
  TEST_ASSERT_FALSE(boot_sector_looks_fat(s));  // a signature alone
  std::memcpy(s + 82, "FAT32   ", 8);
  TEST_ASSERT_TRUE(boot_sector_looks_fat(s));  // a FAT32 boot sector

  uint8_t mbr[512] = {};
  mbr[510] = 0x55;
  mbr[511] = 0xAA;
  mbr[446 + 4] = 0x0C;  // FAT32 (LBA)
  TEST_ASSERT_TRUE(boot_sector_looks_fat(mbr));
  mbr[446 + 4] = 0x07;  // exFAT or NTFS: the store cannot use it, so the flash records are exported
  TEST_ASSERT_FALSE(boot_sector_looks_fat(mbr));
  mbr[446 + 16 * 2 + 4] = 0x06;  // a FAT16 partition further down the table
  TEST_ASSERT_TRUE(boot_sector_looks_fat(mbr));
}

static void test_only_files_this_store_named_are_recognised(void) {
  uint32_t seq;
  TEST_ASSERT_FALSE(parse_seq("holiday.jpg", &seq));
  TEST_ASSERT_FALSE(parse_seq("1234567-short.zip", &seq));
  TEST_ASSERT_FALSE(parse_seq("123456.zip", &seq));
  TEST_ASSERT_FALSE(parse_seq("12345678-", &seq));
  TEST_ASSERT_FALSE(parse_seq("12a45678-x.zip", &seq));
  TEST_ASSERT_FALSE(parse_seq("000001-x.zip", &seq));  // the six-digit names of the first build
  TEST_ASSERT_TRUE(parse_seq("00000001-x", &seq));
  TEST_ASSERT_EQUAL_UINT32(1, seq);
}

static void test_the_tally_finds_oldest_and_newest(void) {
  Tally t;
  t.add(7, 100);
  t.add(3, 50);
  t.add(9, 25);
  TEST_ASSERT_EQUAL_UINT32(3, t.count);
  TEST_ASSERT_EQUAL_UINT32(3, t.oldest_seq);
  TEST_ASSERT_EQUAL_UINT32(9, t.newest_seq);
  TEST_ASSERT_EQUAL_UINT64(175, t.total_bytes);
}

static void test_sizes_are_checked_before_anything_is_written(void) {
  TEST_ASSERT_EQUAL(Reject::kEmpty, check_size(0));
  TEST_ASSERT_EQUAL(Reject::kNone, check_size(500u * 1024u));
  TEST_ASSERT_EQUAL(Reject::kNone, check_size(kMaxFileBytes));
  TEST_ASSERT_EQUAL(Reject::kTooLarge, check_size(kMaxFileBytes + 1));
}

static void test_the_oldest_goes_when_the_count_the_total_or_the_free_space_says_so(void) {
  Tally t;
  // An empty card: nothing of ours to evict, whatever the free space says (the write fails on its own).
  TEST_ASSERT_FALSE(must_evict(t, 1000, true, 0));

  for (uint32_t i = 1; i < kMaxFiles; ++i) {
    t.add(i, 1000);
  }
  TEST_ASSERT_FALSE(must_evict(t, 1000, false, 0));
  t.add(kMaxFiles, 1000);  // at the cap: the next one needs a slot
  TEST_ASSERT_TRUE(must_evict(t, 1000, false, 0));

  Tally big;
  big.add(1, 600u * 1024u * 1024u);
  big.add(2, 400u * 1024u * 1024u);
  TEST_ASSERT_FALSE(must_evict(big, 1, false, 0));
  TEST_ASSERT_TRUE(
      must_evict(big, 30u * 1024u * 1024u, false, 0));  // past the total the store may use

  Tally some;
  some.add(1, 1000);
  some.add(2, 1000);
  TEST_ASSERT_FALSE(must_evict(some, 10000, true, 100u * 1024u * 1024u));
  TEST_ASSERT_TRUE(must_evict(some, 10000, true, 10000));  // the reserve is not there
  TEST_ASSERT_FALSE(
      must_evict(some, 10000, false, 0));  // free space unknown: not a reason by itself

  // The newest file is never evicted for room: one file, however full the card is, stays.
  Tally one;
  one.add(5, 1000);
  TEST_ASSERT_FALSE(must_evict(one, 10000, true, 0));
}

static void test_a_bundle_that_cannot_fit_evicts_nothing(void) {
  Tally t;
  t.add(1, 10u * 1024u * 1024u);
  t.add(2, 10u * 1024u * 1024u);
  t.add(3, 10u * 1024u * 1024u);
  // 5 MB free; evicting the two older files frees 20 MB more (the newest stays): 25 MB in all.
  const uint64_t free_bytes = 5u * 1024u * 1024u;
  TEST_ASSERT_TRUE(fits_after_evictions(t, 20u * 1024u * 1024u, true, free_bytes));
  TEST_ASSERT_FALSE(fits_after_evictions(t, 30u * 1024u * 1024u, true, free_bytes));
  TEST_ASSERT_TRUE(
      fits_after_evictions(t, 300u * 1024u * 1024u, false, 0));  // unknown: cannot say no
  Tally empty;
  TEST_ASSERT_FALSE(fits_after_evictions(empty, 6u * 1024u * 1024u, true, free_bytes));
  TEST_ASSERT_TRUE(fits_after_evictions(empty, 1000, true, free_bytes));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_names_carry_the_sequence_and_round_trip);
  RUN_TEST(test_the_longest_sanitized_name_fits_a_long_file_name);
  RUN_TEST(test_the_numbers_run_on_and_then_run_out);
  RUN_TEST(test_only_a_fat_card_is_handed_to_the_host);
  RUN_TEST(test_only_files_this_store_named_are_recognised);
  RUN_TEST(test_the_tally_finds_oldest_and_newest);
  RUN_TEST(test_a_bundle_that_cannot_fit_evicts_nothing);
  RUN_TEST(test_sizes_are_checked_before_anything_is_written);
  RUN_TEST(test_the_oldest_goes_when_the_count_the_total_or_the_free_space_says_so);
  return UNITY_END();
}
