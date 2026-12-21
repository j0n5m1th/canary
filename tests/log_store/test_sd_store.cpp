// sd_store.cpp itself (bundles on a MicroSD card through FatFs) against a RAM disk: naming, rotation, the
// root folder shared with the card owner's own files, leftovers, aborts, free-space eviction and an
// unformatted card. The disk is a 39 MB FAT32 volume made by f_mkfs (the vendored FatFs is built with
// mkfs only for this test, CANARY_FATFS_HOST_TEST).

#include "log_store/sd_store.h"

#include <cstdio>
#include <cstring>

extern "C" {
#include "unity.h"
}

#include "ff.h"
#include "diskio.h"

#include "drivers/sd/sd_spi.h"
#include "log_store/sd_log_names.h"

// ---- the RAM disk and the stand-ins sd_store.cpp links against ------------------------------------------

namespace {
constexpr uint32_t kSectors = 80000;
uint8_t g_disk[kSectors * 512u];
bool g_formatted = false;
bool g_card_answers = true;
}  // namespace

extern "C" {
DSTATUS disk_status(BYTE) {
  return 0;
}
DSTATUS disk_initialize(BYTE) {
  return 0;
}
DRESULT disk_read(BYTE, BYTE *buff, LBA_t sector, UINT count) {
  std::memcpy(buff, g_disk + sector * 512u, count * 512u);
  return RES_OK;
}
DRESULT disk_write(BYTE, const BYTE *buff, LBA_t sector, UINT count) {
  std::memcpy(g_disk + sector * 512u, buff, count * 512u);
  return RES_OK;
}
DRESULT disk_ioctl(BYTE, BYTE cmd, void *buff) {
  switch (cmd) {
    case CTRL_SYNC:
      return RES_OK;
    case GET_SECTOR_COUNT:
      *static_cast<LBA_t *>(buff) = kSectors;
      return RES_OK;
    case GET_SECTOR_SIZE:
      *static_cast<WORD *>(buff) = 512;
      return RES_OK;
    case GET_BLOCK_SIZE:
      *static_cast<DWORD *>(buff) = 1;
      return RES_OK;
    default:
      return RES_PARERR;
  }
}
}

namespace sd_spi {
bool init() {
  return g_card_answers;
}
void deinit() {}
bool ready() {
  return g_card_answers;
}
uint32_t sector_count() {
  return kSectors;
}
bool read_sectors(uint32_t, uint8_t *, uint32_t) {
  return false;
}
}  // namespace sd_spi

uint8_t log_store_died_stage() {
  return 0;
}
void log_store_guard_stage(uint8_t) {}
void log_store_guard_clear() {}

// ---- helpers ----------------------------------------------------------------------------------------------

static void make_card(bool format) {
  std::memset(g_disk, 0, sizeof(g_disk));
  g_card_answers = true;
  g_formatted = format;
  if (format) {
    static BYTE work[512];
    MKFS_PARM opt = {FM_FAT32, 0, 0, 0, 0};
    TEST_ASSERT_EQUAL(FR_OK, f_mkfs("", &opt, work, sizeof(work)));
  }
}

static void put_user_file(const char *name, const char *text) {
  FATFS fs;
  TEST_ASSERT_EQUAL(FR_OK, f_mount(&fs, "", 1));
  FIL f;
  TEST_ASSERT_EQUAL(FR_OK, f_open(&f, name, FA_CREATE_ALWAYS | FA_WRITE));
  UINT w;
  TEST_ASSERT_EQUAL(FR_OK, f_write(&f, text, static_cast<UINT>(std::strlen(text)), &w));
  TEST_ASSERT_EQUAL(FR_OK, f_close(&f));
  f_mount(nullptr, "", 0);
}

// One complete save the way log_fetch.cpp drives it: begin, prepare steps, 1,460-byte writes, commit.
static bool save(const char *name, uint32_t len, uint8_t fill) {
  if (sd_store_begin(name, len) != LogStoreBegin::kOk) {
    return false;
  }
  for (int guard = 0; !sd_store_prepare_step(); ++guard) {
    if (sd_store_failed() || guard > 200) {
      sd_store_abort();
      return false;
    }
  }
  static uint8_t chunk[1460];
  std::memset(chunk, fill, sizeof(chunk));
  uint32_t left = len;
  while (left > 0) {
    const uint32_t n = left < sizeof(chunk) ? left : static_cast<uint32_t>(sizeof(chunk));
    if (!sd_store_write(chunk, n)) {
      sd_store_abort();
      return false;
    }
    left -= n;
  }
  if (!sd_store_commit()) {
    sd_store_abort();
    return false;
  }
  return true;
}

// Every name in the card's root folder, comma separated and in directory order.
static void list_root(char *out, size_t cap) {
  out[0] = '\0';
  FATFS fs;
  TEST_ASSERT_EQUAL(FR_OK, f_mount(&fs, "", 1));
  DIR dir;
  FILINFO info;
  TEST_ASSERT_EQUAL(FR_OK, f_opendir(&dir, ""));
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0) {
    if (out[0] != '\0') {
      std::strncat(out, ",", cap - std::strlen(out) - 1);
    }
    std::strncat(out, info.fname, cap - std::strlen(out) - 1);
  }
  f_closedir(&dir);
  f_mount(nullptr, "", 0);
}

static bool file_exists(const char *name) {
  FATFS fs;
  f_mount(&fs, "", 1);
  FILINFO info;
  const bool found = f_stat(name, &info) == FR_OK;
  f_mount(nullptr, "", 0);
  return found;
}

void setUp() {}
void tearDown() {}

// ---- tests ------------------------------------------------------------------------------------------------

static void test_a_bundle_lands_in_the_root_under_its_sequence_name_with_its_bytes(void) {
  make_card(true);
  TEST_ASSERT_TRUE(sd_store_init());
  TEST_ASSERT_TRUE(sd_store_present());
  TEST_ASSERT_EQUAL_UINT(0, sd_store_count());
  TEST_ASSERT_TRUE(save("support-bundle-robot-20261111-120000.zip", 300000, 0xA5));
  TEST_ASSERT_EQUAL_UINT(1, sd_store_count());

  char names[256];
  list_root(names, sizeof(names));
  TEST_ASSERT_EQUAL_STRING("00000001-support-bundle-robot-20261111-120000.zip", names);

  FATFS fs;
  TEST_ASSERT_EQUAL(FR_OK, f_mount(&fs, "", 1));
  FIL f;
  TEST_ASSERT_EQUAL(FR_OK,
                    f_open(&f, "00000001-support-bundle-robot-20261111-120000.zip", FA_READ));
  TEST_ASSERT_EQUAL_UINT32(300000, static_cast<uint32_t>(f_size(&f)));
  uint8_t buf[512];
  UINT r;
  TEST_ASSERT_EQUAL(FR_OK, f_lseek(&f, 299000));
  TEST_ASSERT_EQUAL(FR_OK, f_read(&f, buf, 512, &r));
  TEST_ASSERT_EQUAL_UINT(512, r);
  TEST_ASSERT_EQUAL_UINT8(0xA5, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0xA5, buf[511]);
  f_close(&f);
  f_mount(nullptr, "", 0);
}

static void test_the_oldest_goes_at_32_files_and_the_newest_never(void) {
  make_card(true);
  TEST_ASSERT_TRUE(sd_store_init());
  for (int i = 1; i <= 35; ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "b%d.zip", i);
    TEST_ASSERT_TRUE(save(name, 4000, static_cast<uint8_t>(i)));
  }
  TEST_ASSERT_EQUAL_UINT(sd_log::kMaxFiles, sd_store_count());
  TEST_ASSERT_FALSE(file_exists("00000001-b1.zip"));
  TEST_ASSERT_FALSE(file_exists("00000003-b3.zip"));
  TEST_ASSERT_TRUE(file_exists("00000004-b4.zip"));
  TEST_ASSERT_TRUE(file_exists("00000035-b35.zip"));
}

static void test_the_card_owners_files_are_left_alone_and_never_counted(void) {
  make_card(true);
  // A long name (FatFs reads names past its 80-character buffer back as their short form, never as an empty
  // string, so the scan cannot be cut short by one): it must be skipped, not counted.
  const char *long_name =
      "a-photo-album-with-a-long-name-that-sorts-before-all-of-our-files-12345.txt";
  put_user_file(long_name, "mine");
  put_user_file("notes.txt", "mine");
  put_user_file("12345-looks-almost-ours.zip", "mine");
  TEST_ASSERT_TRUE(sd_store_init());
  TEST_ASSERT_EQUAL_UINT(0, sd_store_count());
  for (int i = 1; i <= 34; ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "b%d.zip", i);
    TEST_ASSERT_TRUE(save(name, 2000, 1));
  }
  TEST_ASSERT_EQUAL_UINT(sd_log::kMaxFiles, sd_store_count());
  TEST_ASSERT_TRUE(sd_store_init());  // a fresh scan agrees
  TEST_ASSERT_EQUAL_UINT(sd_log::kMaxFiles, sd_store_count());
  TEST_ASSERT_TRUE(file_exists("notes.txt"));
  TEST_ASSERT_TRUE(file_exists("12345-looks-almost-ours.zip"));
  TEST_ASSERT_FALSE(file_exists("00000001-b1.zip"));
  TEST_ASSERT_TRUE(file_exists("00000034-b34.zip"));
  char names[4096];
  list_root(names, sizeof(names));
  TEST_ASSERT_NOT_NULL(std::strstr(names, "a-photo-album"));
}

static void test_an_unfinished_download_is_removed_at_mount_but_not_the_owners_part_files(void) {
  make_card(true);
  put_user_file("00000007-b7.zip.part", "an interrupted download");
  put_user_file("backup.part", "the owner's");
  TEST_ASSERT_TRUE(sd_store_init());
  TEST_ASSERT_FALSE(file_exists("00000007-b7.zip.part"));
  TEST_ASSERT_TRUE(file_exists("backup.part"));
  TEST_ASSERT_EQUAL_UINT(0, sd_store_count());
}

static void test_an_abort_leaves_nothing_behind(void) {
  make_card(true);
  TEST_ASSERT_TRUE(sd_store_init());
  TEST_ASSERT_EQUAL(LogStoreBegin::kOk, sd_store_begin("half.zip", 100000));
  while (!sd_store_prepare_step()) {
  }
  uint8_t chunk[1460] = {};
  TEST_ASSERT_TRUE(sd_store_write(chunk, sizeof(chunk)));
  sd_store_abort();
  TEST_ASSERT_FALSE(sd_store_busy());
  char names[64];
  list_root(names, sizeof(names));
  TEST_ASSERT_EQUAL_STRING("", names);
  TEST_ASSERT_EQUAL_UINT(0, sd_store_count());
}

static void test_a_short_download_cannot_be_committed(void) {
  make_card(true);
  TEST_ASSERT_TRUE(sd_store_init());
  TEST_ASSERT_EQUAL(LogStoreBegin::kOk, sd_store_begin("short.zip", 5000));
  while (!sd_store_prepare_step()) {
  }
  uint8_t chunk[1000] = {};
  TEST_ASSERT_TRUE(sd_store_write(chunk, sizeof(chunk)));
  TEST_ASSERT_FALSE(sd_store_commit());
  TEST_ASSERT_TRUE(sd_store_failed());
  sd_store_abort();
  TEST_ASSERT_FALSE(file_exists("00000001-short.zip"));
}

static void test_a_full_card_evicts_the_oldest_by_free_space(void) {
  make_card(true);
  TEST_ASSERT_TRUE(sd_store_init());
  // 4 MB bundles on a 39 MB card: nine would not fit with the reserve, so the oldest must make room.
  for (int i = 1; i <= 14; ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "big%d.zip", i);
    TEST_ASSERT_TRUE(save(name, 4u * 1024u * 1024u, static_cast<uint8_t>(i)));
  }
  TEST_ASSERT_TRUE(sd_store_count() < 10);
  TEST_ASSERT_TRUE(sd_store_count() >= 5);
  TEST_ASSERT_TRUE(file_exists("00000014-big14.zip"));
  TEST_ASSERT_FALSE(file_exists("00000001-big1.zip"));
}

static void test_a_bundle_bigger_than_the_card_is_refused_without_losing_what_is_there(void) {
  make_card(true);
  TEST_ASSERT_TRUE(sd_store_init());
  TEST_ASSERT_TRUE(save("keep.zip", 100000, 7));
  TEST_ASSERT_TRUE(save("keep2.zip", 100000, 8));
  TEST_ASSERT_FALSE(
      save("huge.zip", 100u * 1024u * 1024u, 1));  // more than the card holds: nothing helps
  TEST_ASSERT_FALSE(sd_store_busy());
  TEST_ASSERT_EQUAL_UINT(
      2, sd_store_count());  // nothing was evicted for a bundle that could never fit
  TEST_ASSERT_TRUE(file_exists("00000001-keep.zip"));
  TEST_ASSERT_TRUE(file_exists("00000002-keep2.zip"));
  TEST_ASSERT_FALSE(file_exists("00000003-huge.zip.part"));
  TEST_ASSERT_TRUE(sd_store_init());  // the helpers above remounted the volume under the store
  TEST_ASSERT_TRUE(save("after.zip", 50000, 2));
  TEST_ASSERT_EQUAL_UINT(3, sd_store_count());
}

static void test_sizes_are_refused_before_anything_is_written(void) {
  make_card(true);
  TEST_ASSERT_TRUE(sd_store_init());
  TEST_ASSERT_EQUAL(LogStoreBegin::kEmpty, sd_store_begin("x.zip", 0));
  TEST_ASSERT_EQUAL(LogStoreBegin::kTooLarge, sd_store_begin("x.zip", sd_log::kMaxFileBytes + 1));
  TEST_ASSERT_FALSE(sd_store_busy());
}

static void test_an_unformatted_card_is_set_aside_and_an_absent_one_is_not_present(void) {
  make_card(false);
  TEST_ASSERT_FALSE(sd_store_init());
  TEST_ASSERT_FALSE(sd_store_present());
  TEST_ASSERT_EQUAL(LogStoreBegin::kDisabled, sd_store_begin("x.zip", 100));

  make_card(true);
  g_card_answers = false;  // an empty slot
  TEST_ASSERT_FALSE(sd_store_init());
  TEST_ASSERT_FALSE(sd_store_present());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_bundle_lands_in_the_root_under_its_sequence_name_with_its_bytes);
  RUN_TEST(test_the_oldest_goes_at_32_files_and_the_newest_never);
  RUN_TEST(test_the_card_owners_files_are_left_alone_and_never_counted);
  RUN_TEST(test_an_unfinished_download_is_removed_at_mount_but_not_the_owners_part_files);
  RUN_TEST(test_an_abort_leaves_nothing_behind);
  RUN_TEST(test_a_short_download_cannot_be_committed);
  RUN_TEST(test_a_full_card_evicts_the_oldest_by_free_space);
  RUN_TEST(test_a_bundle_bigger_than_the_card_is_refused_without_losing_what_is_there);
  RUN_TEST(test_sizes_are_refused_before_anything_is_written);
  RUN_TEST(test_an_unformatted_card_is_set_aside_and_an_absent_one_is_not_present);
  return UNITY_END();
}
