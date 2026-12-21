#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "log_store/log_store_layout.h"

// The pure half of the SD card log store (sd_store.cpp): how a saved bundle is named on the card and when
// the oldest ones go. No FatFs and no hardware, so it is host-tested (tests/log_store/test_sd_log_names.cpp).
//
// The same space policy as the flash ring (log_store_layout.h): files are numbered in the order they were
// written, the OLDEST goes first, the newest is never evicted to make room for itself, and there is a cap on
// the count. The card is also user media, so the store only ever touches files it named itself
// ("<6-digit sequence>-<name>", in the card's root folder); anything else on the card is left alone and never counted.
namespace sd_log {

// The card's root folder (FatFs reads "" as the root).
constexpr const char kDir[] = "";
constexpr uint32_t kMaxFiles = log_store::kMaxRecords;
// One bundle with a few robot logs in it can be tens of MB; a single file is capped so a runaway download
// cannot fill a card, and the total our files may take is capped so the card keeps room for its owner.
constexpr uint32_t kMaxFileBytes = 512u * 1024u * 1024u;
constexpr uint64_t kMaxTotalBytes = 1024ull * 1024ull * 1024ull;
// Free space kept on top of the incoming file when the card says how much it has.
constexpr uint32_t kFreeReserveBytes = 1024u * 1024u;

constexpr size_t kNameMax = 96;
constexpr const char kPartSuffix[] = ".part";

// Eight digits: 99,999,999 saves, which no board will reach (one save a minute would take 190 years).
constexpr int kSeqDigits = 8;
constexpr uint32_t kMaxSeq = 99999999u;

// "00000042-support-bundle-robot-20261111-120000.zip" ("name" already sanitized, at most 63 characters).
inline bool make_name(uint32_t seq, const char *name, bool part, char *out, size_t cap) {
  if (seq > kMaxSeq) {
    return false;
  }
  const int n = std::snprintf(out, cap, "%08u-%s%s", static_cast<unsigned>(seq), name,
                              part ? kPartSuffix : "");
  return n > 0 && static_cast<size_t>(n) < cap;
}

inline bool is_part(const char *file) {
  const size_t n = std::strlen(file);
  const size_t s = sizeof(kPartSuffix) - 1;
  return n > s && std::strcmp(file + n - s, kPartSuffix) == 0;
}

// The sequence number of a file this store wrote (eight digits, then a dash); false for anything else,
// including a ".part" left behind by an interrupted download.
inline bool parse_seq(const char *file, uint32_t *seq) {
  uint32_t v = 0;
  for (int i = 0; i < kSeqDigits; ++i) {
    if (file[i] < '0' || file[i] > '9') {
      return false;
    }
    v = v * 10u + static_cast<uint32_t>(file[i] - '0');
  }
  if (file[kSeqDigits] != '-' || file[kSeqDigits + 1] == '\0' || is_part(file)) {
    return false;
  }
  *seq = v;
  return true;
}

struct Tally {
  uint32_t count = 0;
  uint64_t total_bytes = 0;
  uint32_t oldest_seq = 0;
  uint32_t newest_seq = 0;
  uint32_t newest_bytes = 0;

  // True when this file is the oldest so far.
  bool add(uint32_t seq, uint32_t bytes) {
    const bool is_oldest = count == 0 || seq < oldest_seq;
    if (is_oldest) {
      oldest_seq = seq;
    }
    if (count == 0 || seq > newest_seq) {
      newest_seq = seq;
      newest_bytes = bytes;
    }
    ++count;
    total_bytes += bytes;
    return is_oldest;
  }
};

// The number for the next file: one past the newest (1 on an empty store); 0 when the numbers have run out.
inline uint32_t next_seq(const Tally &t) {
  const uint32_t next = t.count == 0 ? 1u : t.newest_seq + 1u;
  return next > kMaxSeq ? 0u : next;
}

// Whether sector 0 of a card starts a FAT12/16/32 volume the store can use: a FAT boot sector, or an MBR
// whose partitions include a FAT type. exFAT and NTFS (partition type 0x07) are not, and neither is a blank
// card. Used by the export mode, which hands the card to a computer as it is and so must not do that for a
// card the log store set aside in favour of the flash.
inline bool boot_sector_looks_fat(const uint8_t sector[512]) {
  if (sector[510] != 0x55 || sector[511] != 0xAA) {
    return false;
  }
  if (std::memcmp(sector + 54, "FAT", 3) == 0 || std::memcmp(sector + 82, "FAT", 3) == 0) {
    return true;
  }
  for (int i = 0; i < 4; ++i) {
    const uint8_t type = sector[446 + 16 * i + 4];
    if (type == 0x01 || type == 0x04 || type == 0x06 || type == 0x0B || type == 0x0C ||
        type == 0x0E) {
      return true;
    }
  }
  return false;
}

enum class Reject : uint8_t { kNone, kEmpty, kTooLarge };

inline Reject check_size(uint32_t bytes) {
  if (bytes == 0) {
    return Reject::kEmpty;
  }
  return bytes > kMaxFileBytes ? Reject::kTooLarge : Reject::kNone;
}

// True while the oldest file still has to go before `incoming` bytes can be written. `free_known` says
// whether the card reported its free space (`free_bytes` is meaningless otherwise). The newest file is
// never evicted to make room (as in the flash ring): with one file or none the write just proceeds, or fails
// on its own, and the last good bundle is still there.
inline bool must_evict(const Tally &t, uint32_t incoming, bool free_known, uint64_t free_bytes) {
  if (t.count <= 1) {
    return false;
  }
  if (t.count >= kMaxFiles) {
    return true;
  }
  if (t.total_bytes + incoming > kMaxTotalBytes) {
    return true;
  }
  return free_known && free_bytes < static_cast<uint64_t>(incoming) + kFreeReserveBytes;
}

// Whether `incoming` bytes could fit once every file but the newest was evicted. Checked BEFORE the first
// eviction, so a bundle that cannot fit costs the card nothing. Unknown free space cannot say no.
inline bool fits_after_evictions(const Tally &t, uint32_t incoming, bool free_known,
                                 uint64_t free_bytes) {
  if (!free_known) {
    return true;
  }
  const uint64_t reclaimable = t.count == 0 ? 0 : t.total_bytes - t.newest_bytes;
  return static_cast<uint64_t>(incoming) + kFreeReserveBytes <= free_bytes + reclaimable;
}

}  // namespace sd_log
