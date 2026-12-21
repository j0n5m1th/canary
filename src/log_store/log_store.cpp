#include "log_store/log_store.h"

#include <cstring>

#include "hardware/flash.h"
#include "hardware/structs/xip_ctrl.h"
#include "hardware/watchdog.h"
#include "hardware/sync.h"
#include "pico/flash.h"

#include "camera/camera_stream.h"
#include "debug_log.h"

namespace {

using namespace log_store;

Index s_index;
uint32_t s_region = 0;         // ring sectors; 0 = the store is disabled
uint32_t s_marker_sector = 0;  // the region's last sector

// The record being written.
bool s_writing = false;
bool s_failed = false;
WritePlan s_plan;
uint32_t s_payload_len = 0;
char s_name[kNameBytes];
uint32_t s_pos = 0;  // payload bytes accepted so far
uint32_t s_crc = 0;
uint32_t s_erase_next = 0;  // next sector (of the record's range) to erase
uint32_t s_extra_next = 0;  // next evicted-by-count header sector to erase
uint32_t s_extra_sectors[kMaxRecords];
uint32_t s_extra_count = 0;
bool s_erased = false;
uint8_t s_page[kPageBytes];  // the payload bytes of the page being filled
uint32_t s_page_fill = 0;

// Boot-loop guard. log_store_init() runs before USB and the display, so a hang or crash in it would leave a
// board that never enumerates and can only be recovered with a BOOTSEL press. Its progress is kept in watchdog
// scratch register 3 (which survives the watchdog reset but not a power cycle): a boot that finds the
// register still saying "inside init" knows the last one died there, and keeps the store off (the marker
// ignored, nothing read or written) until the board is power-cycled, so the board comes up as a plain
// network adapter instead of resetting forever.
constexpr uint32_t kGuardInit = 0x4C534900u;      // "LSI" + stage in the low byte
constexpr uint32_t kGuardDisabled = 0x4C534400u;  // "LSD" + the stage it died at
uint8_t s_died_stage = 0;                         // 0: the previous boot did not die in init

void guard_stage(uint8_t stage) {
  watchdog_hw->scratch[3] = kGuardInit | stage;
}

uint32_t flash_offset_of_sector(uint32_t sector) {
  return kRegionOffsetBytes + sector * kSectorBytes;
}

const uint8_t *xip_ptr(uint32_t flash_offset) {
  return reinterpret_cast<const uint8_t *>(XIP_BASE + flash_offset);
}

// ---- the one place a flash erase or program happens ------------------------------------------------

struct Job {
  enum Kind : uint8_t { kErase, kProgram, kJedec } kind;
  uint32_t offset;
  const uint8_t *data;
  size_t len;
  uint8_t jedec[4];
};

void run_flash_job(void *p) {
  Job *j = static_cast<Job *>(p);
  switch (j->kind) {
    case Job::kErase:
      flash_range_erase(j->offset, j->len);
      break;
    case Job::kProgram:
      flash_range_program(j->offset, j->data, j->len);
      break;
    case Job::kJedec: {
      const uint8_t tx[4] = {0x9F, 0, 0, 0};
      flash_do_cmd(tx, j->jedec, 4);
      break;
    }
  }
}

// Core 1 (the camera decoder) executes from flash once it has been launched, so a flash operation has to
// park it (flash_safe_execute, whose victim side camera_stream's core1 entry initializes). Until core 1
// has been launched there is nothing to park and interrupts are simply held off, which is what
// flash_safe_execute would do after waiting for a core that does not exist.
bool execute_flash_job(Job *job) {
  if (camera_stream_core1_launched()) {
    return flash_safe_execute(run_flash_job, job, 1000) == PICO_OK;
  }
  const uint32_t saved = save_and_disable_interrupts();
  run_flash_job(job);
  restore_interrupts(saved);
  return true;
}

bool erase_sector(uint32_t region_sector) {
  Job j = {Job::kErase, flash_offset_of_sector(region_sector), nullptr, kSectorBytes, {}};
  return execute_flash_job(&j);
}

bool program(uint32_t flash_offset, const uint8_t *data, size_t len) {
  Job j = {Job::kProgram, flash_offset, data, len, {}};
  return execute_flash_job(&j);
}

uint32_t detect_flash_bytes() {
  Job j = {Job::kJedec, 0, nullptr, 0, {}};
  if (!execute_flash_job(&j))
    return 0;
  const uint8_t capacity = j.jedec[3];  // JEDEC capacity code: 2^n bytes
  if (capacity < 0x16 || capacity > 0x19)
    return 0;  // 4 MiB to 32 MiB; anything else: do not guess
  return 1u << capacity;
}

// ---- the index -------------------------------------------------------------------------------------

void scan() {
  Record found[kMaxRecords * 2];
  size_t n = 0;
  for (uint32_t s = 0; s < s_region && n < kMaxRecords * 2; ++s) {
    Header h;
    if (!decode_header(xip_ptr(flash_offset_of_sector(s)), h))
      continue;
    found[n].seq = h.seq;
    found[n].first_sector = s;
    found[n].sector_count = record_sectors(h.payload_len);
    found[n].payload_len = h.payload_len;
    ++n;
  }
  s_index.rebuild(found, n, s_region);
}

void reset_write_state() {
  s_writing = false;
  s_erased = false;
  s_page_fill = 0;
  s_pos = 0;
}

bool flush_page(bool pad) {
  if (s_page_fill == 0)
    return true;
  if (pad)
    std::memset(s_page + s_page_fill, 0xFF, kPageBytes - s_page_fill);
  else if (s_page_fill < kPageBytes)
    return true;
  const uint32_t page_index = (s_pos - s_page_fill) / kPageBytes;
  const uint32_t offset = flash_offset_of_sector(s_plan.first_sector + 1) + page_index * kPageBytes;
  const bool ok = program(offset, s_page, kPageBytes);
  s_page_fill = 0;
  return ok;
}

}  // namespace

bool log_store_init() {
  const uint32_t prev = watchdog_hw->scratch[3];
  if (watchdog_caused_reboot() && (prev & 0xFFFFFF00u) == kGuardDisabled) {
    s_died_stage = static_cast<uint8_t>(prev);
    s_region = 0;
    return false;  // still off: only a power cycle clears it
  }
  if (watchdog_caused_reboot() && (prev & 0xFFFFFF00u) == kGuardInit && (prev & 0xFFu) != 0) {
    s_died_stage = static_cast<uint8_t>(prev);
    watchdog_hw->scratch[3] = kGuardDisabled | s_died_stage;
    s_region = 0;
    return false;
  }
  guard_stage(1);
  uint32_t flash_bytes = detect_flash_bytes();
  guard_stage(2);
  // flash_range_*() assert against the size this build was told about (PICO_FLASH_SIZE_BYTES): never plan
  // a record past it, whatever the chip says.
  if (flash_bytes > PICO_FLASH_SIZE_BYTES) {
    flash_bytes = PICO_FLASH_SIZE_BYTES;
  }
  const uint32_t total = region_sectors(flash_bytes);
  s_region = ring_sectors(total);
  s_marker_sector = s_region;
  reset_write_state();
  s_failed = false;
  if (s_region == 0) {
    debug_log_linef("[LogStore] disabled (flash %u bytes)", (unsigned)flash_bytes);
    return false;
  }
  guard_stage(3);
  scan();
  watchdog_hw->scratch[3] = 0;  // init finished
  debug_log_linef("[LogStore] %u sectors, %u records", (unsigned)s_region,
                  (unsigned)s_index.count());
  return true;
}

void log_store_guard_stage(uint8_t stage) {
  guard_stage(stage);
}

void log_store_guard_clear() {
  watchdog_hw->scratch[3] = 0;
}

uint8_t log_store_died_stage() {
  return s_died_stage;
}

bool log_store_enabled() {
  return s_region != 0;
}

LogStoreBegin log_store_begin(const char *name, uint32_t payload_len) {
  if (s_writing)
    return LogStoreBegin::kBusy;
  const WritePlan plan = plan_write(s_index, s_region, payload_len);
  switch (plan.reject) {
    case Reject::kDisabled:
      return LogStoreBegin::kDisabled;
    case Reject::kEmpty:
      return LogStoreBegin::kEmpty;
    case Reject::kTooLarge:
      return LogStoreBegin::kTooLarge;
    case Reject::kNone:
      break;
  }
  reset_write_state();
  s_failed = false;
  s_plan = plan;
  s_payload_len = payload_len;
  sanitize_name(name, s_name);
  s_crc = 0;
  s_erase_next = plan.first_sector;
  s_extra_next = 0;
  s_extra_count = 0;
  // A record evicted by the count limit (not by overlap) still needs its header sector erased, or it
  // would come back at the next scan.
  for (uint32_t i = 0; i < plan.evict_count; ++i) {
    for (size_t k = 0; k < s_index.count(); ++k) {
      const Record &r = s_index.at(k);
      if (r.seq == plan.evict_seqs[i] && !Index::overlaps(r, plan.first_sector, plan.sector_count))
        s_extra_sectors[s_extra_count++] = r.first_sector;
    }
  }
  s_writing = true;
  return LogStoreBegin::kOk;
}

bool log_store_prepare_step() {
  if (!s_writing || s_failed)
    return false;
  if (s_erased)
    return true;
  if (s_extra_next < s_extra_count) {
    s_failed = !erase_sector(s_extra_sectors[s_extra_next++]);
    return false;
  }
  if (s_erase_next < s_plan.first_sector + s_plan.sector_count) {
    s_failed = !erase_sector(s_erase_next++);
    return false;
  }
  // Everything the record displaces is gone: the index follows.
  for (uint32_t i = 0; i < s_plan.evict_count; ++i)
    s_index.remove(s_plan.evict_seqs[i]);
  s_erased = true;
  return true;
}

bool log_store_write(const uint8_t *data, size_t len) {
  if (!s_writing || !s_erased || s_failed || s_pos + len > s_payload_len) {
    s_failed = true;
    return false;
  }
  s_crc = crc32_update(s_crc, data, len);
  while (len > 0) {
    const size_t room = kPageBytes - s_page_fill;
    const size_t n = len < room ? len : room;
    std::memcpy(s_page + s_page_fill, data, n);
    s_page_fill += static_cast<uint32_t>(n);
    s_pos += static_cast<uint32_t>(n);
    data += n;
    len -= n;
    if (s_page_fill == kPageBytes && !flush_page(false)) {
      s_failed = true;
      return false;
    }
  }
  return true;
}

bool log_store_commit() {
  if (!s_writing || !s_erased || s_failed || s_pos != s_payload_len) {
    s_failed = true;
    return false;
  }
  if (!flush_page(true)) {
    s_failed = true;
    return false;
  }
  Header h;
  h.seq = s_plan.seq;
  h.payload_len = s_payload_len;
  h.payload_crc = s_crc;
  std::memcpy(h.name, s_name, kNameBytes);
  uint8_t page[kPageBytes];
  std::memset(page, 0xFF, sizeof(page));
  encode_header(h, page);
  std::memset(page + kHeaderBytes, 0xFF, kPageBytes - kHeaderBytes);
  if (!program(flash_offset_of_sector(s_plan.first_sector), page, kPageBytes)) {
    s_failed = true;
    return false;
  }
  commit(s_index, s_plan, s_payload_len);
  debug_log_linef("[LogStore] saved %s: %u bytes, record %u, %u saved", s_name,
                  (unsigned)s_payload_len, (unsigned)s_plan.seq, (unsigned)s_index.count());
  reset_write_state();
  return true;
}

void log_store_abort() {
  if (!s_writing)
    return;
  reset_write_state();
  scan();  // the record never got a header; what the erases took is gone, the rest is as it was
}

bool log_store_busy() {
  return s_writing;
}

bool log_store_failed() {
  return s_failed;
}

size_t log_store_count() {
  return s_index.count();
}

uint32_t log_store_total_bytes() {
  return s_region * kSectorBytes;
}

uint32_t log_store_free_bytes() {
  const uint32_t used = s_index.used_sectors();
  return used >= s_region ? 0 : (s_region - used) * kSectorBytes;
}

const uint8_t *log_store_flash_base() {
  return xip_ptr(kRegionOffsetBytes);
}

const log_store::Index &log_store_index() {
  return s_index;
}

uint32_t log_store_region_sectors() {
  return s_region;
}

bool log_store_export_marker() {
  if (s_region == 0)
    return false;
  const uint8_t *p = xip_ptr(flash_offset_of_sector(s_marker_sector));
  const uint32_t magic = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
  return magic == kExportMarkerMagic;
}

bool log_store_set_export_marker(bool on) {
  if (s_region == 0 || s_writing)
    return false;
  if (log_store_export_marker() == on)
    return true;
  if (!erase_sector(s_marker_sector))
    return false;
  if (!on)
    return true;
  uint8_t page[kPageBytes];
  std::memset(page, 0xFF, sizeof(page));
  page[0] = static_cast<uint8_t>(kExportMarkerMagic);
  page[1] = static_cast<uint8_t>(kExportMarkerMagic >> 8);
  page[2] = static_cast<uint8_t>(kExportMarkerMagic >> 16);
  page[3] = static_cast<uint8_t>(kExportMarkerMagic >> 24);
  return program(flash_offset_of_sector(s_marker_sector), page, sizeof(page));
}

bool log_store_clear_all() {
  if (s_writing || s_region == 0)
    return false;
  bool ok = true;
  for (size_t i = 0; i < s_index.count(); ++i)
    ok = erase_sector(s_index.at(i).first_sector) && ok;
  scan();
  return ok;
}
