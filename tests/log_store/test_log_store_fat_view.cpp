// The synthesized read-only FAT12 volume the mass-storage export mode shows: read back through a
// small independent FAT reader (boot sector, FAT chains, long names), against a fake flash.

#include "log_store/log_fat_view.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "unity.h"
}

using namespace log_store;

void setUp() {}
void tearDown() {}

static constexpr uint32_t kRegion = 120;  // sectors in the test region

struct Fixture {
  std::vector<uint8_t> flash = std::vector<uint8_t>(kRegion * kSectorBytes, 0xFF);
  Index idx;

  // Stores a record the way the writer would: payload after the header sector, header last.
  void add(const char *name, const std::vector<uint8_t> &payload) {
    const WritePlan p = plan_write(idx, kRegion, static_cast<uint32_t>(payload.size()));
    TEST_ASSERT_EQUAL(Reject::kNone, p.reject);
    for (uint32_t i = 0; i < p.evict_count; ++i) {
      for (size_t k = 0; k < idx.count(); ++k)
        if (idx.at(k).seq == p.evict_seqs[i])
          std::memset(&flash[idx.at(k).first_sector * kSectorBytes], 0xFF, kSectorBytes);
    }
    std::memset(&flash[p.first_sector * kSectorBytes], 0xFF, p.sector_count * kSectorBytes);
    std::memcpy(&flash[(p.first_sector + 1) * kSectorBytes], payload.data(), payload.size());
    Header h;
    h.seq = p.seq;
    h.payload_len = static_cast<uint32_t>(payload.size());
    h.payload_crc = crc32_update(0, payload.data(), payload.size());
    sanitize_name(name, h.name);
    encode_header(h, &flash[p.first_sector * kSectorBytes]);
    commit(idx, p, h.payload_len);
  }
};

static std::vector<uint8_t> pattern(size_t n, uint8_t seed) {
  std::vector<uint8_t> v(n);
  for (size_t i = 0; i < n; ++i)
    v[i] = static_cast<uint8_t>(seed + i * 7);
  return v;
}

// ---- a minimal FAT12 reader -------------------------------------------------------------------------

struct Volume {
  const FatView &view;
  std::vector<uint8_t> sector(uint32_t lba) const {
    std::vector<uint8_t> s(512);
    view.read(lba, s.data());
    return s;
  }
  std::vector<uint8_t> bytes(uint32_t first_lba, uint32_t count) const {
    std::vector<uint8_t> out;
    for (uint32_t i = 0; i < count; ++i) {
      const auto s = sector(first_lba + i);
      out.insert(out.end(), s.begin(), s.end());
    }
    return out;
  }
};

static uint32_t le16(const uint8_t *p) {
  return p[0] | (p[1] << 8);
}
static uint32_t le32(const uint8_t *p) {
  return le16(p) | (le16(p + 2) << 16);
}

struct Entry {
  std::string name;
  uint32_t cluster;
  uint32_t size;
};

static uint8_t checksum(const uint8_t *n) {
  uint8_t sum = 0;
  for (int i = 0; i < 11; ++i)
    sum = static_cast<uint8_t>(((sum & 1) << 7) + (sum >> 1) + n[i]);
  return sum;
}

static std::vector<Entry> list_root(const Volume &v) {
  const auto boot = v.sector(0);
  const uint32_t reserved = le16(&boot[14]);
  const uint32_t fats = boot[16];
  const uint32_t fat_sectors = le16(&boot[22]);
  const uint32_t root_entries = le16(&boot[17]);
  const auto root = v.bytes(reserved + fats * fat_sectors, root_entries * 32 / 512);
  std::vector<Entry> out;
  std::u16string lfn;
  uint8_t lfn_sum = 0;
  for (uint32_t i = 0; i < root_entries; ++i) {
    const uint8_t *e = &root[i * 32];
    if (e[0] == 0)
      break;
    if (e[11] == 0x0F) {
      std::u16string part;
      static const int offs[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
      for (int c : offs)
        part.push_back(static_cast<char16_t>(le16(e + c)));
      if (e[0] & 0x40)
        lfn.clear();
      lfn = part + lfn;
      lfn_sum = e[13];
    } else if (e[11] & 0x08) {
      lfn.clear();  // volume label
    } else {
      TEST_ASSERT_EQUAL_UINT8(lfn_sum, checksum(e));
      std::string name;
      for (char16_t c : lfn) {
        if (c == 0 || c == 0xFFFF)
          break;
        name.push_back(static_cast<char>(c));
      }
      out.push_back({name, le16(e + 26), le32(e + 28)});
      lfn.clear();
    }
  }
  return out;
}

static std::vector<uint8_t> read_file(const Volume &v, const Entry &e) {
  const auto boot = v.sector(0);
  const uint32_t fat_sectors = le16(&boot[22]);
  const auto fat = v.bytes(1, fat_sectors);
  auto value = [&](uint32_t c) {
    const uint32_t o = c * 3 / 2;
    const uint32_t w = fat[o] | (fat[o + 1] << 8);
    return (c & 1) ? (w >> 4) : (w & 0xFFF);
  };
  const uint32_t data_start = 1 + 2 * fat_sectors + le16(&boot[17]) * 32 / 512;
  std::vector<uint8_t> out;
  for (uint32_t c = e.cluster; c >= 2 && c < 0xFF8 && out.size() < e.size + 4096; c = value(c)) {
    const auto b = v.bytes(data_start + (c - 2) * 8, 8);
    out.insert(out.end(), b.begin(), b.end());
  }
  out.resize(e.size);
  return out;
}

// ---- tests ------------------------------------------------------------------------------------------

static void test_boot_sector_describes_a_small_fat12_volume(void) {
  Fixture f;
  FatView view(f.idx, f.flash.data(), kRegion);
  const auto b = Volume{view}.sector(0);
  TEST_ASSERT_EQUAL_UINT32(512, le16(&b[11]));
  TEST_ASSERT_EQUAL_UINT8(8, b[13]);
  TEST_ASSERT_EQUAL_UINT8(2, b[16]);
  TEST_ASSERT_EQUAL_UINT32(256, le16(&b[17]));
  TEST_ASSERT_EQUAL_UINT32(view.sector_count(), le16(&b[19]));
  TEST_ASSERT_EQUAL_UINT8(0x55, b[510]);
  TEST_ASSERT_EQUAL_UINT8(0xAA, b[511]);
  TEST_ASSERT_EQUAL_STRING_LEN("FAT12   ", &b[54], 8);
  // FAT12 is chosen by cluster count: it must stay under 4085.
  TEST_ASSERT_TRUE((view.sector_count() - view.data_start()) / 8 < 4085);
}

static void test_an_empty_store_lists_no_files(void) {
  Fixture f;
  FatView view(f.idx, f.flash.data(), kRegion);
  TEST_ASSERT_EQUAL_UINT32(0, list_root(Volume{view}).size());
}

static void test_files_come_back_byte_for_byte_with_their_long_names(void) {
  Fixture f;
  const auto a = pattern(10000, 1);  // 3 clusters
  const auto b = pattern(4096, 9);   // exactly one cluster
  const auto c = pattern(1, 33);     // a single byte
  f.add("support-bundle-robot-20261026-224309.zip", a);
  f.add("second.zip", b);
  f.add("x.zip", c);
  FatView view(f.idx, f.flash.data(), kRegion);
  const Volume vol{view};
  const auto files = list_root(vol);
  TEST_ASSERT_EQUAL_UINT32(3, files.size());
  // Newest first.
  TEST_ASSERT_EQUAL_STRING("x.zip", files[0].name.c_str());
  TEST_ASSERT_EQUAL_STRING("second.zip", files[1].name.c_str());
  TEST_ASSERT_EQUAL_STRING("support-bundle-robot-20261026-224309.zip", files[2].name.c_str());
  TEST_ASSERT_TRUE(read_file(vol, files[0]) == c);
  TEST_ASSERT_TRUE(read_file(vol, files[1]) == b);
  TEST_ASSERT_TRUE(read_file(vol, files[2]) == a);
  TEST_ASSERT_EQUAL_UINT32(10000, files[2].size);
}

static void test_evicted_records_disappear_and_stale_bytes_stay_hidden(void) {
  Fixture f;
  // Fill past the region (each record is 1 header + 30 payload sectors; the region holds 3).
  const auto big = pattern(30 * 4096, 5);
  f.add("one.zip", big);
  f.add("two.zip", big);
  f.add("three.zip", big);
  f.add("four.zip", big);  // wraps and evicts the oldest
  FatView view(f.idx, f.flash.data(), kRegion);
  const Volume vol{view};
  const auto files = list_root(vol);
  TEST_ASSERT_EQUAL_UINT32(3, files.size());
  TEST_ASSERT_EQUAL_STRING("four.zip", files[0].name.c_str());
  for (const auto &e : files)
    TEST_ASSERT_TRUE(read_file(vol, e) == big);
  // A header sector is no file's data: it reads as zeros.
  const uint32_t header_cluster_lba = view.data_start() + 0 * 8;
  const auto s = vol.sector(header_cluster_lba);
  for (uint8_t byte : s)
    TEST_ASSERT_EQUAL_UINT8(0, byte);
}

static void test_fat_chains_end_and_free_space_is_free(void) {
  Fixture f;
  f.add("a.zip", pattern(8192, 3));  // payload clusters: flash sectors 1..2 -> clusters 3..4
  FatView view(f.idx, f.flash.data(), kRegion);
  const auto fat = Volume{view}.bytes(1, view.fat_sectors());
  auto value = [&](uint32_t c) {
    const uint32_t o = c * 3 / 2;
    const uint32_t w = fat[o] | (fat[o + 1] << 8);
    return (c & 1) ? (w >> 4) : (w & 0xFFF);
  };
  TEST_ASSERT_EQUAL_HEX32(0xFF8, value(0));
  TEST_ASSERT_EQUAL_HEX32(0xFFF, value(1));
  TEST_ASSERT_EQUAL_UINT32(0, value(2));  // the header sector
  TEST_ASSERT_EQUAL_UINT32(4, value(3));
  TEST_ASSERT_EQUAL_HEX32(0xFFF, value(4));
  TEST_ASSERT_EQUAL_UINT32(0, value(5));
}

// What a boot does after a run of saves that wrapped the ring: scan every sector for a header and rebuild
// the index. It must come back with exactly the records the live index held (stale payload sectors of
// evicted records stay in the flash and must not be mistaken for records).
static void test_a_boot_scan_after_wraparound_rebuilds_the_live_index(void) {
  constexpr uint32_t kBig = 4000;  // sectors in the ring: sizes below wrap it many times
  std::vector<uint8_t> flash(kBig * kSectorBytes, 0xFF);
  Index live;
  uint32_t seed = 7;
  for (int n = 0; n < 400; ++n) {
    seed = seed * 1664525u + 1013904223u;
    const uint32_t len = 700000u + (seed >> 8) % 200000u;  // 0.7 to 0.9 MB, like real bundles
    const WritePlan p = plan_write(live, kBig, len);
    TEST_ASSERT_EQUAL(Reject::kNone, p.reject);
    for (uint32_t i = 0; i < p.evict_count;
         ++i)  // count-evicted records outside the range lose their header
      for (size_t k = 0; k < live.count(); ++k)
        if (live.at(k).seq == p.evict_seqs[i])
          std::memset(&flash[live.at(k).first_sector * kSectorBytes], 0xFF, kSectorBytes);
    std::memset(&flash[p.first_sector * kSectorBytes], 0xFF, p.sector_count * kSectorBytes);
    std::vector<uint8_t> payload(len, static_cast<uint8_t>(n));
    std::memcpy(&flash[(p.first_sector + 1) * kSectorBytes], payload.data(), payload.size());
    Header h;
    h.seq = p.seq;
    h.payload_len = len;
    h.payload_crc = 0;
    sanitize_name("b.zip", h.name);
    encode_header(h, &flash[p.first_sector * kSectorBytes]);
    commit(live, p, len);

    if (n % 37 == 0 || n == 399) {  // scan like log_store.cpp's scan()
      Record found[kMaxRecords * 2];
      size_t count = 0;
      for (uint32_t s = 0; s < kBig && count < kMaxRecords * 2; ++s) {
        Header hh;
        if (!decode_header(&flash[s * kSectorBytes], hh))
          continue;
        found[count++] = {hh.seq, s, record_sectors(hh.payload_len), hh.payload_len};
      }
      Index rebuilt;
      rebuilt.rebuild(found, count, kBig);
      TEST_ASSERT_EQUAL_UINT32(live.count(), rebuilt.count());
      for (size_t k = 0; k < live.count(); ++k) {
        TEST_ASSERT_EQUAL_UINT32(live.at(k).seq, rebuilt.at(k).seq);
        TEST_ASSERT_EQUAL_UINT32(live.at(k).first_sector, rebuilt.at(k).first_sector);
      }
    }
  }
}

// Not a check: with CANARY_FAT_DUMP=<path> the volume is written out as a raw image, so a real
// operating system (or any FAT tool) can be pointed at it.
static void test_dump_the_volume_when_asked(void) {
  const char *path = std::getenv("CANARY_FAT_DUMP");
  if (path == nullptr)
    return;
  Fixture f;
  f.add("support-bundle-robot-20261026-224309.zip", pattern(436408 / 8, 1));
  f.add("support-bundle-robot-20261026-231500.zip", pattern(9000, 2));
  FatView view(f.idx, f.flash.data(), kRegion);
  std::FILE *out = std::fopen(path, "wb");
  TEST_ASSERT_NOT_NULL(out);
  uint8_t sector[512];
  for (uint32_t lba = 0; lba < view.sector_count(); ++lba) {
    view.read(lba, sector);
    std::fwrite(sector, 1, sizeof sector, out);
  }
  std::fclose(out);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_boot_sector_describes_a_small_fat12_volume);
  RUN_TEST(test_an_empty_store_lists_no_files);
  RUN_TEST(test_files_come_back_byte_for_byte_with_their_long_names);
  RUN_TEST(test_evicted_records_disappear_and_stale_bytes_stay_hidden);
  RUN_TEST(test_fat_chains_end_and_free_space_is_free);
  RUN_TEST(test_a_boot_scan_after_wraparound_rebuilds_the_live_index);
  RUN_TEST(test_dump_the_volume_when_asked);
  return UNITY_END();
}
