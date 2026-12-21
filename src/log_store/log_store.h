#pragma once

#include <cstddef>
#include <cstdint>

#include "log_store/log_store_layout.h"

// The saved-logs flash store: the ONLY code in the firmware that writes flash at runtime (the owner's
// exception to "nothing writes flash", CLAUDE.md; tests/scripts/test_flash_writes.py enforces it). What is
// stored and how space is managed is the pure, host-tested log_store_layout.h; this file runs its plans
// against the real flash.
//
// Writing one record, in order: log_store_begin() (plans the placement and which old records go),
// log_store_prepare_step() every poll until it returns true (each call erases at most one flash sector,
// so the main loop keeps running between the ~50 ms erases), log_store_write() with the payload as it
// arrives, log_store_commit() (writes the header last). log_store_abort() drops a record in progress.
//
// Cold code: not in ld/default_text_excludes.incl.

enum class LogStoreBegin : uint8_t { kOk, kDisabled, kEmpty, kTooLarge, kBusy };

// Reads the flash size, scans the region and builds the index. Cheap enough to call at boot. Returns
// whether the store is usable (a flash of 4 MiB or less has no region).
bool log_store_init();
bool log_store_enabled();
// Non-zero if the previous boot died inside log_store_init() (the stage it reached: 1 flash size, 2 sizing
// done, 3 scanning); the store then stays off until the board is power-cycled.
uint8_t log_store_died_stage();

// The boot-loop guard (see log_store.cpp) also covers the SD card's init, which runs right after the flash
// store's: guard_stage(4) before it, clear() after it, so a hang in the card code cannot leave the board
// off the USB bus.
void log_store_guard_stage(uint8_t stage);
void log_store_guard_clear();

LogStoreBegin log_store_begin(const char *name, uint32_t payload_len);
// True once every sector the record needs is erased. False while more steps are needed or the erase
// failed (log_store_failed() says which).
bool log_store_prepare_step();
bool log_store_write(const uint8_t *data, size_t len);
bool log_store_commit();
void log_store_abort();
bool log_store_busy();
bool log_store_failed();

// What is saved.
size_t log_store_count();
uint32_t log_store_free_bytes();
uint32_t log_store_total_bytes();

// For the export mode: the first byte of the region as the XIP mapping sees it, and the index.
const uint8_t *log_store_flash_base();
const log_store::Index &log_store_index();
uint32_t log_store_region_sectors();

// Erases every saved record (a header sector each). Not reachable from the UI yet.
bool log_store_clear_all();

// The "export on next boot" marker: set by the System menu's Export logs row, which then resets the board
// into the mass-storage mode (log_export.h), cleared as that mode starts (one-shot: the boot after it
// is the normal mode). Held in the region's last sector so it survives the reset.
bool log_store_export_marker();
bool log_store_set_export_marker(bool on);
