#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "log_store/log_store_layout.h"

// A read-only FAT12 volume synthesized, sector by sector, straight from the log store's records, for
// the mass-storage export mode. Nothing is stored: the boot sector, both FATs and the root directory are
// computed from the index on every read, and file data is read from the flash itself, so no filesystem
// library and almost no RAM are needed. Pure (the flash is passed in as a pointer), so it is host-tested
// (tests/log_store/test_log_store_fat_view.cpp) with a small FAT reader.
//
// Geometry: 512-byte sectors, 4096-byte clusters, so one cluster is exactly one flash sector and
// cluster (n + 2) is the log region's sector n. A record's payload is contiguous, so a file is a run of
// consecutive clusters starting at its header sector + 1 (the header sector itself belongs to no file
// and reads as zeros). The root directory lists the newest record first, with long names so the
// Systemcore's own file name (it carries the timestamp) is what the user sees.
namespace log_store {

class FatView {
public:
  static constexpr uint32_t kBytesPerSector = 512;
  static constexpr uint32_t kSectorsPerCluster = kSectorBytes / kBytesPerSector;
  static constexpr uint32_t kRootEntries = 256;
  static constexpr uint32_t kRootSectors = kRootEntries * 32 / kBytesPerSector;
  static constexpr uint32_t kReservedSectors = 1;
  static constexpr uint32_t kNumFats = 2;
  // FAT12 holds at most 4084 clusters; the region (3072 clusters for a 16 MiB flash) is below that.
  static constexpr uint32_t kMaxClusters = 4084;

  // `flash` points at the first byte of the log region (the XIP mapping on the board).
  FatView(const Index &index, const uint8_t *flash, uint32_t region_sectors)
      : index_(index),
        flash_(flash),
        clusters_(region_sectors < kMaxClusters ? region_sectors : kMaxClusters) {}

  uint32_t fat_sectors() const {
    return ((clusters_ + 2) * 3 / 2 + kBytesPerSector - 1) / kBytesPerSector;
  }
  uint32_t root_start() const {
    return kReservedSectors + kNumFats * fat_sectors();
  }
  uint32_t data_start() const {
    return root_start() + kRootSectors;
  }
  uint32_t sector_count() const {
    return data_start() + clusters_ * kSectorsPerCluster;
  }

  // The 512 bytes of logical sector `lba` (zeros past the end).
  void read(uint32_t lba, uint8_t out[kBytesPerSector]) const {
    std::memset(out, 0, kBytesPerSector);
    if (lba == 0) {
      boot_sector(out);
    } else if (lba < root_start()) {
      fat_sector((lba - kReservedSectors) % fat_sectors(), out);
    } else if (lba < data_start()) {
      root_sector(lba - root_start(), out);
    } else if (lba < sector_count()) {
      data_sector(lba - data_start(), out);
    }
  }

  // Number of directory entries the listing needs for `name_len` characters: the long-name entries plus
  // the short one.
  static uint32_t entries_for(size_t name_len) {
    return static_cast<uint32_t>((name_len + 12) / 13) + 1u;
  }

private:
  static void put16(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
  }
  static void put32(uint8_t *p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
  }

  void boot_sector(uint8_t *b) const {
    b[0] = 0xEB;
    b[1] = 0x3C;
    b[2] = 0x90;
    std::memcpy(b + 3, "CANARY  ", 8);
    put16(b + 11, kBytesPerSector);
    b[13] = static_cast<uint8_t>(kSectorsPerCluster);
    put16(b + 14, kReservedSectors);
    b[16] = static_cast<uint8_t>(kNumFats);
    put16(b + 17, kRootEntries);
    put16(b + 19, sector_count());  // fits 16 bits for any FAT12 volume this small
    b[21] = 0xF8;
    put16(b + 22, fat_sectors());
    put16(b + 24, 63);
    put16(b + 26, 255);
    put32(b + 28, 0);
    put32(b + 32, 0);
    b[36] = 0x80;
    b[38] = 0x29;
    put32(b + 39, 0x4C4F4753);  // volume serial
    std::memcpy(b + 43, "CANARYLOG  ", 11);
    std::memcpy(b + 54, "FAT12   ", 8);
    b[510] = 0x55;
    b[511] = 0xAA;
  }

  // The 12-bit FAT value of `cluster`.
  uint32_t fat_value(uint32_t cluster) const {
    if (cluster == 0)
      return 0xFF8;  // media descriptor
    if (cluster == 1)
      return 0xFFF;
    const uint32_t flash_sector = cluster - 2;
    for (size_t i = 0; i < index_.count(); ++i) {
      const Record &r = index_.at(i);
      const uint32_t first = r.first_sector + 1;
      const uint32_t last = first + payload_clusters(r) - 1;
      if (flash_sector >= first && flash_sector <= last)
        return flash_sector == last ? 0xFFF : cluster + 1;
    }
    return 0;  // free
  }

  static uint32_t payload_clusters(const Record &r) {
    return (r.payload_len + kSectorBytes - 1) / kSectorBytes;
  }

  void fat_sector(uint32_t sector_in_fat, uint8_t *out) const {
    const uint32_t first_byte = sector_in_fat * kBytesPerSector;
    for (uint32_t i = 0; i < kBytesPerSector; ++i) {
      const uint32_t byte = first_byte + i;
      // Two 12-bit entries share three bytes: [e0 lo][e0 hi | e1 lo << 4][e1 hi].
      const uint32_t e0 = fat_value(byte / 3 * 2);
      const uint32_t e1 = fat_value(byte / 3 * 2 + 1);
      switch (byte % 3) {
        case 0:
          out[i] = static_cast<uint8_t>(e0);
          break;
        case 1:
          out[i] = static_cast<uint8_t>(((e0 >> 8) & 0x0F) | ((e1 & 0x0F) << 4));
          break;
        default:
          out[i] = static_cast<uint8_t>(e1 >> 4);
          break;
      }
    }
  }

  static uint8_t lfn_checksum(const uint8_t short_name[11]) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; ++i)
      sum = static_cast<uint8_t>(((sum & 1) << 7) + (sum >> 1) + short_name[i]);
    return sum;
  }

  // "BNDL" + the record's sequence number (4 digits) + ".ZIP".
  static void short_name(uint32_t seq, uint8_t out[11]) {
    std::memcpy(out, "BNDL0000ZIP", 11);
    for (int d = 7; d >= 4; --d) {
      out[d] = static_cast<uint8_t>('0' + seq % 10);
      seq /= 10;
    }
  }

  bool read_header(const Record &r, Header *h) const {
    return decode_header(flash_ + static_cast<size_t>(r.first_sector) * kSectorBytes, *h);
  }

  // Directory entry number `n` of the listing, into 32 bytes (all zeros past the last entry).
  void dir_entry(uint32_t n, uint8_t *e) const {
    std::memset(e, 0, 32);
    if (n == 0) {
      std::memcpy(e, "CANARYLOG  ", 11);
      e[11] = 0x08;
      return;
    }
    uint32_t at = 1;
    for (size_t k = index_.count(); k-- > 0;) {  // newest first
      const Record &r = index_.at(k);
      Header h;
      if (!read_header(r, &h))
        continue;
      const size_t len = std::strlen(h.name);
      const uint32_t entries = entries_for(len);
      if (n >= at + entries) {
        at += entries;
        continue;
      }
      const uint32_t within = n - at;
      uint8_t sname[11];
      short_name(r.seq, sname);
      if (within + 1 == entries) {  // the short entry closes the group
        std::memcpy(e, sname, 11);
        e[11] = 0x01;  // read-only
        put16(e + 14, 0x0000);
        put16(e + 16, kFatDate);
        put16(e + 18, kFatDate);
        put16(e + 22, 0x0000);
        put16(e + 24, kFatDate);
        put16(e + 26, r.first_sector + 1 + 2);  // cluster of the payload's first sector
        put32(e + 28, r.payload_len);
        return;
      }
      // Long-name entries run last-to-first: the first one in the listing carries the highest order.
      const uint32_t lfn_count = entries - 1;
      const uint32_t order = lfn_count - within;
      e[0] = static_cast<uint8_t>(order | (within == 0 ? 0x40u : 0u));
      e[11] = 0x0F;
      e[13] = lfn_checksum(sname);
      static const uint8_t kOffsets[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
      for (uint32_t c = 0; c < 13; ++c) {
        const size_t idx = static_cast<size_t>(order - 1) * 13 + c;
        uint16_t ch = 0xFFFF;
        if (idx < len)
          ch = static_cast<uint8_t>(h.name[idx]);
        else if (idx == len)
          ch = 0x0000;
        put16(e + kOffsets[c], ch);
      }
      return;
    }
  }

  void root_sector(uint32_t sector_in_root, uint8_t *out) const {
    for (uint32_t i = 0; i < kBytesPerSector / 32; ++i)
      dir_entry(sector_in_root * (kBytesPerSector / 32) + i, out + i * 32);
  }

  void data_sector(uint32_t sector_in_data, uint8_t *out) const {
    const uint32_t flash_sector = sector_in_data / kSectorsPerCluster;
    for (size_t i = 0; i < index_.count(); ++i) {
      const Record &r = index_.at(i);
      const uint32_t first = r.first_sector + 1;
      if (flash_sector < first || flash_sector >= first + payload_clusters(r))
        continue;
      std::memcpy(out, flash_ + static_cast<size_t>(sector_in_data) * kBytesPerSector,
                  kBytesPerSector);
      return;
    }
    // Header sectors and free space read as zeros: stale bytes of an evicted record stay hidden.
  }

  // 2026-01-01 as a FAT date: the board has no clock, so every file carries the same one.
  static constexpr uint32_t kFatDate = ((2026u - 1980u) << 9) | (1u << 5) | 1u;

  const Index &index_;
  const uint8_t *flash_;
  uint32_t clusters_;
};

}  // namespace log_store
