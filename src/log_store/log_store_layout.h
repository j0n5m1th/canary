#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// Where saved logs (Systemcore support bundles) live in flash, and how the store keeps itself
// from filling up. Pure and header-only so it is host-tested; the one place that touches the
// flash (the owner-approved exception to "nothing writes flash at runtime", CLAUDE.md) only
// executes what this plans.
//
// Layout: the log region is everything from 4 MiB to the end of the flash, so it never touches
// the firmware image, the license sector (last sector of the first 4 MiB) or anything an
// update erases. A flash of 4 MiB or less has no region and the store is disabled.
//
// The region is a ring of records. A record starts on a sector boundary: one header sector
// (the header is the first page) and then the payload, contiguous, ending in a partly used last
// sector. The header is written last, so a record that lost power mid-write has no valid header
// and is simply invisible. Records are written strictly in order, each after the previous one,
// wrapping to the start when the tail is too short, so the records an incoming write overlaps are
// always the oldest. That is the whole space policy: oldest first, newest never, plus a cap on
// the record count.
namespace log_store {

constexpr uint32_t kSectorBytes = 4096;
constexpr uint32_t kPageBytes = 256;
constexpr uint32_t kRegionOffsetBytes = 4u * 1024u * 1024u;
constexpr uint32_t kMaxRecords = 32;

constexpr size_t kNameBytes = 64;  // including the NUL
constexpr size_t kHeaderBytes = 96;
constexpr uint32_t kHeaderMagic = 0x474f4c4cu;  // "LLOG" little-endian
constexpr uint16_t kHeaderVersion = 1;

// Sectors in the log region for a flash of `flash_bytes` (0 = store disabled).
constexpr uint32_t kMaxRegionSectors = 4084;  // the most a FAT12 export volume can show (16 MiB)

constexpr uint32_t region_sectors(uint32_t flash_bytes) {
  return flash_bytes > kRegionOffsetBytes
             ? ((flash_bytes - kRegionOffsetBytes) / kSectorBytes < kMaxRegionSectors
                    ? (flash_bytes - kRegionOffsetBytes) / kSectorBytes
                    : kMaxRegionSectors)
             : 0;
}

// The ring is the region minus its last sector, which holds the "export on next boot" marker (so
// the board stays in export mode across a power cycle, e.g. when it is moved from the Systemcore to a
// computer). The marker is part of log management, the same exception as the records themselves.
constexpr uint32_t ring_sectors(uint32_t region) {
  return region > 1 ? region - 1 : 0;
}
constexpr uint32_t kExportMarkerMagic = 0x58454c4cu;  // "LLEX" little-endian

// Sectors a record of `payload_len` bytes occupies (header sector + payload).
constexpr uint32_t record_sectors(uint32_t payload_len) {
  return 1u + (payload_len + kSectorBytes - 1u) / kSectorBytes;
}

// Largest record accepted: a third of the region. With every record at most a third, the
// record being written can never overlap the newest one (see plan_write), so a bundle larger
// than that is refused instead of evicting the last good one.
constexpr uint32_t max_record_sectors(uint32_t region) {
  return region / 3u;
}

// IEEE 802.3 CRC-32 (the zip one), a nibble at a time: it runs over every received byte of a bundle,
// so the bitwise form would cost a third of a second of the receive path for one bundle.
inline uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
  static const uint32_t kNibble[16] = {0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
                                       0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
                                       0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
                                       0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu};
  crc = ~crc;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    crc = (crc >> 4) ^ kNibble[crc & 0x0f];
    crc = (crc >> 4) ^ kNibble[crc & 0x0f];
  }
  return ~crc;
}

struct Header {
  uint32_t seq = 0;
  uint32_t payload_len = 0;
  uint32_t payload_crc = 0;
  char name[kNameBytes] = {};
};

namespace detail {
inline void put32(uint8_t *p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
  p[2] = static_cast<uint8_t>(v >> 16);
  p[3] = static_cast<uint8_t>(v >> 24);
}
inline uint32_t get32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
}  // namespace detail

// Byte layout (little-endian): 0 magic, 4 version u16, 6 header size u16, 8 seq, 12 payload
// length, 16 payload CRC-32, 20 reserved, 24..87 name, 88 reserved, 92 CRC-32 of bytes 0..91.
inline void encode_header(const Header &h, uint8_t out[kHeaderBytes]) {
  std::memset(out, 0, kHeaderBytes);
  detail::put32(out + 0, kHeaderMagic);
  out[4] = static_cast<uint8_t>(kHeaderVersion);
  out[5] = static_cast<uint8_t>(kHeaderVersion >> 8);
  out[6] = static_cast<uint8_t>(kHeaderBytes);
  out[7] = static_cast<uint8_t>(kHeaderBytes >> 8);
  detail::put32(out + 8, h.seq);
  detail::put32(out + 12, h.payload_len);
  detail::put32(out + 16, h.payload_crc);
  std::memcpy(out + 24, h.name, kNameBytes - 1);  // the last byte stays NUL
  detail::put32(out + 92, crc32_update(0, out, 92));
}

// False for anything that is not a complete, intact header (erased flash reads as 0xFF).
inline bool decode_header(const uint8_t in[kHeaderBytes], Header &out) {
  if (detail::get32(in + 0) != kHeaderMagic)
    return false;
  if (in[4] != (kHeaderVersion & 0xffu) || in[5] != (kHeaderVersion >> 8))
    return false;
  if (in[6] != (kHeaderBytes & 0xffu) || in[7] != (kHeaderBytes >> 8))
    return false;
  if (detail::get32(in + 92) != crc32_update(0, in, 92))
    return false;
  const uint32_t len = detail::get32(in + 12);
  if (len == 0)
    return false;
  out.seq = detail::get32(in + 8);
  out.payload_len = len;
  out.payload_crc = detail::get32(in + 16);
  std::memcpy(out.name, in + 24, kNameBytes - 1);
  out.name[kNameBytes - 1] = '\0';
  return true;
}

// A character a saved file name may carry (and a Systemcore path is made of, plus its slashes).
inline bool is_name_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
         c == '_' || c == '-';
}

// A name that is safe to show and to hand to a host: [A-Za-z0-9._-] only, at most 63
// characters, never empty. The Systemcore's own name is used when it is sane.
inline void sanitize_name(const char *in, char out[kNameBytes]) {
  size_t n = 0;
  for (; in != nullptr && in[n] != '\0' && n < kNameBytes - 1; ++n) {
    out[n] = is_name_char(in[n]) ? in[n] : '_';
  }
  if (n == 0) {
    const char *fallback = "support-bundle.zip";
    n = std::strlen(fallback);
    std::memcpy(out, fallback, n);
  }
  out[n] = '\0';
}

struct Record {
  uint32_t seq = 0;
  uint32_t first_sector = 0;  // header sector
  uint32_t sector_count = 0;  // header sector + payload sectors
  uint32_t payload_len = 0;
};

// The valid records in the region, oldest first (ascending seq).
class Index {
public:
  size_t count() const {
    return count_;
  }
  const Record &at(size_t i) const {
    return recs_[i];
  }
  const Record *newest() const {
    return count_ ? &recs_[count_ - 1] : nullptr;
  }
  uint32_t next_seq() const {
    return count_ ? recs_[count_ - 1].seq + 1u : 1u;
  }

  uint32_t used_sectors() const {
    uint32_t n = 0;
    for (size_t i = 0; i < count_; ++i)
      n += recs_[i].sector_count;
    return n;
  }

  // Rebuilds the index from headers found by a scan. A record that overlaps a newer one is
  // stale (an old header whose sector a later write did not erase) and is dropped, as is
  // anything beyond the region or past kMaxRecords.
  void rebuild(const Record *found, size_t n, uint32_t region) {
    count_ = 0;
    // Insert newest first so an older overlapping record loses.
    bool taken[kMaxRecords * 2] = {};
    for (size_t pass = 0; pass < n && pass < kMaxRecords * 2; ++pass) {
      size_t best = n;
      for (size_t i = 0; i < n && i < kMaxRecords * 2; ++i)
        if (!taken[i] && (best == n || found[i].seq > found[best].seq))
          best = i;
      if (best == n)
        break;
      taken[best] = true;
      const Record &r = found[best];
      if (r.sector_count == 0 || r.first_sector + r.sector_count > region)
        continue;
      bool clash = false;
      for (size_t i = 0; i < count_; ++i)
        clash = clash || overlaps(recs_[i], r.first_sector, r.sector_count);
      if (clash || count_ == kMaxRecords)
        continue;
      recs_[count_++] = r;  // currently newest-first; reversed below
    }
    for (size_t i = 0; i < count_ / 2; ++i) {
      const Record t = recs_[i];
      recs_[i] = recs_[count_ - 1 - i];
      recs_[count_ - 1 - i] = t;
    }
  }

  void remove(uint32_t seq) {
    for (size_t i = 0; i < count_; ++i) {
      if (recs_[i].seq != seq)
        continue;
      for (size_t j = i + 1; j < count_; ++j)
        recs_[j - 1] = recs_[j];
      --count_;
      return;
    }
  }

  void append(const Record &r) {
    if (count_ < kMaxRecords)
      recs_[count_++] = r;
  }

  static bool overlaps(const Record &r, uint32_t first, uint32_t count) {
    return r.first_sector < first + count && first < r.first_sector + r.sector_count;
  }

private:
  Record recs_[kMaxRecords] = {};
  size_t count_ = 0;
};

enum class Reject : uint8_t { kNone, kDisabled, kEmpty, kTooLarge };

struct WritePlan {
  Reject reject = Reject::kNone;
  uint32_t seq = 0;
  uint32_t first_sector = 0;
  uint32_t sector_count = 0;
  uint32_t evict_seqs[kMaxRecords] = {};  // records to erase
  uint32_t evict_count = 0;
};

// Where a new record of `payload_len` bytes goes and which old records it displaces. Nothing is
// modified; the caller erases the evicted records' header sectors (and the sectors it is about to
// write), writes the payload, and only then writes the header and calls Index::append.
inline WritePlan plan_write(const Index &idx, uint32_t region, uint32_t payload_len) {
  WritePlan p;
  if (region == 0) {
    p.reject = Reject::kDisabled;
    return p;
  }
  if (payload_len == 0) {
    p.reject = Reject::kEmpty;
    return p;
  }
  const uint32_t need = record_sectors(payload_len);
  if (need > max_record_sectors(region)) {
    p.reject = Reject::kTooLarge;
    return p;
  }

  uint32_t head = 0;
  if (const Record *n = idx.newest())
    head = n->first_sector + n->sector_count;
  if (head + need > region)
    head = 0;  // the tail is too short: wrap, wasting it
  p.seq = idx.next_seq();
  p.first_sector = head;
  p.sector_count = need;

  bool evicted[kMaxRecords] = {};
  for (size_t i = 0; i < idx.count(); ++i) {
    if (Index::overlaps(idx.at(i), head, need)) {
      evicted[i] = true;
      p.evict_seqs[p.evict_count++] = idx.at(i).seq;
    }
  }
  // Keep one slot free for the record being added.
  size_t kept = idx.count() - p.evict_count;
  for (size_t i = 0; kept + 1 > kMaxRecords && i < idx.count(); ++i) {
    if (evicted[i])
      continue;
    evicted[i] = true;
    p.evict_seqs[p.evict_count++] = idx.at(i).seq;
    --kept;
  }
  return p;
}

// Applies a plan whose flash work has succeeded.
inline void commit(Index &idx, const WritePlan &p, uint32_t payload_len) {
  for (uint32_t i = 0; i < p.evict_count; ++i)
    idx.remove(p.evict_seqs[i]);
  Record r;
  r.seq = p.seq;
  r.first_sector = p.first_sector;
  r.sector_count = p.sector_count;
  r.payload_len = payload_len;
  idx.append(r);
}

}  // namespace log_store
