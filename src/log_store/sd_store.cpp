#include "log_store/sd_store.h"

#include <cstdio>
#include <cstring>

#include "ff.h"

#include "debug_log.h"
#include "drivers/sd/sd_spi.h"
#include "log_store/sd_log_names.h"

namespace {

bool s_present = false;  // a card is mounted and its log directory exists
FATFS s_fs;
FIL s_file;
uint32_t s_count = 0;  // our files on the card

// The record being written.
bool s_writing = false;
bool s_failed = false;
bool s_opened = false;  // the .part file is open
uint32_t s_payload_len = 0;
uint32_t s_pos = 0;  // payload bytes accepted so far
uint32_t s_seq = 0;
char s_name[log_store::kNameBytes];
// Whole sectors go to the card in one call (a multi-block write), so bytes are gathered here first: a
// received segment is ~1.4 KB, and writing it straight through would read-modify-write the same sector
// again and again.
constexpr size_t kStageBytes = 1024;
uint8_t s_stage[kStageBytes];
size_t s_stage_fill = 0;

char s_path[sizeof(sd_log::kDir) + sd_log::kNameMax + 2];

void path_of(const char *file) {
  std::snprintf(s_path, sizeof(s_path), "%s", file);  // the bundles live in the card's root folder
}

void reset_write_state() {
  s_writing = false;
  s_opened = false;
  s_pos = 0;
  s_stage_fill = 0;
}

// An I/O error means the card is gone or failing: stop using it (the flash store takes over, and
// sd_store_refresh() looks again) rather than reporting every later write as a fresh failure.
void card_error(const char *what, FRESULT r) {
  debug_log_linef("[SdStore] %s failed: FatFs error %d", what, static_cast<int>(r));
  if (r == FR_DISK_ERR || r == FR_NOT_READY || r == FR_INT_ERR || r == FR_INVALID_DRIVE ||
      r == FR_NOT_ENABLED || r == FR_NO_FILESYSTEM) {
    s_present = false;
    sd_spi::deinit();
  }
}

// Walks the card's root folder: every file this store wrote, counted into `tally`. The path of the OLDEST
// of them is left in s_path (for the eviction), so one pass serves both the count and the eviction.
bool scan(sd_log::Tally *tally) {
  DIR dir;
  FILINFO info;
  if (f_opendir(&dir, sd_log::kDir) != FR_OK) {
    return false;
  }
  *tally = sd_log::Tally();
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
    uint32_t seq;
    if ((info.fattrib & AM_DIR) || !sd_log::parse_seq(info.fname, &seq)) {
      continue;  // not ours: left alone, never counted
    }
    if (tally->add(seq, static_cast<uint32_t>(info.fsize))) {
      path_of(info.fname);  // the oldest so far
    }
  }
  f_closedir(&dir);
  s_count = tally->count;
  return true;
}

// A download that never finished leaves "<name>.part": remove those (never a file we did not name).
void remove_leftovers() {
  for (int round = 0; round < 8; ++round) {
    DIR dir;
    FILINFO info;
    if (f_opendir(&dir, sd_log::kDir) != FR_OK) {
      return;
    }
    bool found = false;
    while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
      uint32_t seq;
      char base[sd_log::kNameMax];
      if (!(info.fattrib & AM_DIR) && sd_log::is_part(info.fname) &&
          std::strlen(info.fname) < sizeof(base)) {
        std::strcpy(base, info.fname);
        base[std::strlen(base) - (sizeof(sd_log::kPartSuffix) - 1)] = '\0';
        if (sd_log::parse_seq(base, &seq)) {  // one of ours, not a file the card's owner named
          path_of(info.fname);
          found = true;
          break;
        }
      }
    }
    f_closedir(&dir);
    if (!found) {
      return;
    }
    f_unlink(s_path);
  }
}

uint64_t free_bytes_if_known(bool *known) {
  const DWORD clusters = s_fs.free_clst;
  *known = clusters <= s_fs.n_fatent - 2;
  return *known ? static_cast<uint64_t>(clusters) * s_fs.csize * 512u : 0;
}

bool flush_stage() {
  if (s_stage_fill == 0) {
    return true;
  }
  UINT written = 0;
  const FRESULT r = f_write(&s_file, s_stage, static_cast<UINT>(s_stage_fill), &written);
  if (r != FR_OK || written != s_stage_fill) {
    card_error("write", r == FR_OK ? FR_DENIED : r);  // a short write is a full card
    return false;
  }
  s_stage_fill = 0;
  return true;
}

}  // namespace

bool sd_store_init() {
  s_present = false;
  s_count = 0;
  if (log_store_died_stage() != 0) {
    return false;  // a previous boot died in a store's init: leave the card alone until a power cycle
  }
  log_store_guard_stage(4);
  if (!sd_spi::init()) {
    log_store_guard_clear();
    return false;  // an empty slot (or a card that never became ready)
  }
  const FRESULT mount = f_mount(&s_fs, "", 1);
  if (mount != FR_OK) {
    debug_log_linef("[SdStore] card found (%u MB) but not usable: FatFs error %d",
                    static_cast<unsigned>(sd_spi::sector_count() / 2048u), static_cast<int>(mount));
    sd_spi::deinit();
    log_store_guard_clear();
    return false;
  }
  s_present = true;
  remove_leftovers();
  sd_log::Tally tally;
  scan(&tally);
  log_store_guard_clear();
  bool known;
  const uint64_t free_bytes = free_bytes_if_known(&known);
  debug_log_linef("[SdStore] card: %u MB, %u saved, %u MB free",
                  static_cast<unsigned>(sd_spi::sector_count() / 2048u),
                  static_cast<unsigned>(s_count),
                  known ? static_cast<unsigned>(free_bytes >> 20) : 0u);
  return true;
}

void sd_store_refresh() {
  if (s_present || s_writing) {
    return;
  }
  sd_store_init();
}

bool sd_store_present() {
  return s_present;
}

LogStoreBegin sd_store_begin(const char *name, uint32_t payload_len) {
  if (!s_present) {
    return LogStoreBegin::kDisabled;
  }
  if (s_writing) {
    return LogStoreBegin::kBusy;
  }
  switch (sd_log::check_size(payload_len)) {
    case sd_log::Reject::kEmpty:
      return LogStoreBegin::kEmpty;
    case sd_log::Reject::kTooLarge:
      return LogStoreBegin::kTooLarge;
    case sd_log::Reject::kNone:
      break;
  }
  reset_write_state();
  s_failed = false;
  s_payload_len = payload_len;
  log_store::sanitize_name(name, s_name);
  s_writing = true;
  return LogStoreBegin::kOk;
}

// One unit of work per call, so the main loop keeps running: evict one file, or open the file.
bool sd_store_prepare_step() {
  if (!s_writing || s_failed) {
    return false;
  }
  if (s_opened) {
    return true;
  }
  sd_log::Tally tally;
  if (!scan(&tally)) {
    s_failed = true;
    card_error("scan", FR_DISK_ERR);
    return false;
  }
  bool known;
  const uint64_t free_bytes = free_bytes_if_known(&known);
  if (sd_log::must_evict(tally, s_payload_len, known, free_bytes)) {
    if (!sd_log::fits_after_evictions(tally, s_payload_len, known, free_bytes)) {
      debug_log_linef("[SdStore] %u bytes cannot fit on the card: nothing evicted",
                      static_cast<unsigned>(s_payload_len));
      s_failed = true;
      return false;
    }
    const FRESULT r = f_unlink(s_path);  // the oldest file's path, left there by the scan above
    if (r != FR_OK) {
      s_failed = true;
      card_error("evict", r);
      return false;
    }
    debug_log_linef("[SdStore] evicted the oldest bundle");
    --s_count;
    return false;  // more may have to go: look again next call
  }
  if (known && free_bytes < static_cast<uint64_t>(s_payload_len)) {
    debug_log_linef("[SdStore] not enough room on the card for %u bytes",
                    static_cast<unsigned>(s_payload_len));
    s_failed = true;
    return false;
  }
  s_seq = sd_log::next_seq(tally);
  if (s_seq == 0) {
    debug_log_linef("[SdStore] file numbers have run out");
    s_failed = true;
    return false;
  }
  char file[sd_log::kNameMax];
  if (!sd_log::make_name(s_seq, s_name, true, file, sizeof(file))) {
    s_failed = true;
    return false;
  }
  path_of(file);
  const FRESULT r = f_open(&s_file, s_path, FA_CREATE_ALWAYS | FA_WRITE);
  if (r != FR_OK) {
    s_failed = true;
    card_error("open", r);
    return false;
  }
  s_opened = true;
  return true;
}

bool sd_store_write(const uint8_t *data, size_t len) {
  if (!s_writing || !s_opened || s_failed || s_pos + len > s_payload_len) {
    s_failed = true;
    return false;
  }
  s_pos += static_cast<uint32_t>(len);
  while (len > 0) {
    const size_t room = kStageBytes - s_stage_fill;
    const size_t n = len < room ? len : room;
    std::memcpy(s_stage + s_stage_fill, data, n);
    s_stage_fill += n;
    data += n;
    len -= n;
    if (s_stage_fill == kStageBytes && !flush_stage()) {
      s_failed = true;
      return false;
    }
  }
  return true;
}

bool sd_store_commit() {
  if (!s_writing || !s_opened || s_failed || s_pos != s_payload_len) {
    s_failed = true;
    return false;
  }
  if (!flush_stage()) {
    s_failed = true;
    return false;
  }
  FRESULT r = f_close(&s_file);
  if (r != FR_OK) {
    s_failed = true;
    card_error("close", r);
    return false;
  }
  s_opened = false;
  char part[sd_log::kNameMax];
  char final_name[sd_log::kNameMax];
  sd_log::make_name(s_seq, s_name, true, part, sizeof(part));
  sd_log::make_name(s_seq, s_name, false, final_name, sizeof(final_name));
  char from[sizeof(s_path)];
  path_of(part);
  std::strcpy(from, s_path);
  path_of(final_name);
  r = f_rename(from, s_path);
  if (r != FR_OK) {
    s_failed = true;
    card_error("rename", r);
    return false;
  }
  ++s_count;
  debug_log_linef("[SdStore] saved %s: %u bytes, %u on the card", final_name,
                  static_cast<unsigned>(s_payload_len), static_cast<unsigned>(s_count));
  reset_write_state();
  return true;
}

void sd_store_abort() {
  if (!s_writing) {
    return;
  }
  if (s_opened) {
    f_close(&s_file);
    char part[sd_log::kNameMax];
    if (sd_log::make_name(s_seq, s_name, true, part, sizeof(part))) {
      path_of(part);
      f_unlink(s_path);
    }
  }
  reset_write_state();
}

bool sd_store_busy() {
  return s_writing;
}

bool sd_store_failed() {
  return s_failed;
}

size_t sd_store_count() {
  return s_count;
}

uint64_t sd_store_free_bytes() {
  bool known = false;
  const uint64_t bytes = s_present ? free_bytes_if_known(&known) : 0;
  return known ? bytes : 0;
}
