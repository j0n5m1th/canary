#pragma once

#include <cstddef>
#include <cstdint>

#include "log_store/log_store.h"

// The saved-logs store on a MicroSD card (FAT through FatFs, over drivers/sd/sd_spi). It has the same
// shape as the flash store (log_store.h) because log_fetch.cpp writes through whichever one is present:
// begin, prepare steps, write, commit, abort. When a card with a FAT file system is in the slot it holds ALL
// the saved bundles; with no card the flash store keeps doing it.
//
// Files go in the card's root folder as "<6-digit sequence>-<support bundle name>", written as "<same>.part" and
// renamed when the download is whole, so a card pulled mid-download never holds a half file under a real
// name. Space is managed like the flash ring (sd_log_names.h): oldest first, never the newest, at most
// kMaxFiles. The store touches only files it named itself, never formats a card, and never writes anything
// except bundles.
//
// Like the flash store this is flash-resident cold code, core 0 only. Card access blocks (a block
// write is up to ~100 ms on a slow card), which is why the card is written from the receive callback in
// whole-sector chunks (a 1 KB stage) and never on core 1.

// Probes the card, mounts it and counts what is on it. Cheap when the slot is empty (a couple of
// milliseconds). Returns whether a usable card (FAT, writable) is in. Called once at boot after
// log_store_init(), and again by sd_store_refresh().
bool sd_store_init();
// Looks again if no usable card was found before (a card inserted after boot). A no-op while a record is
// being written or a card is mounted.
void sd_store_refresh();
// A usable card is mounted: saved bundles go there.
bool sd_store_present();

LogStoreBegin sd_store_begin(const char *name, uint32_t payload_len);
bool sd_store_prepare_step();
bool sd_store_write(const uint8_t *data, size_t len);
bool sd_store_commit();
void sd_store_abort();
bool sd_store_busy();
bool sd_store_failed();

// Bundles the store has written that are on the card now.
size_t sd_store_count();
// The card's free space as it reported it, 0 if unknown.
uint64_t sd_store_free_bytes();
