#pragma once

#include <cstdint>

// MicroSD card in SPI mode on the AMOLED164 board's TF slot (SPI0: SCK GPIO18, MOSI/CMD GPIO19,
// MISO/D0 GPIO20, CS/D3 GPIO23; D1/D2 on GPIO21/22 stay inputs). There is no card-detect line, so a card is
// "present" exactly when it answers the SPI-mode init sequence.
//
// Blocking, core 0 only, and bounded: an empty slot answers in a couple of milliseconds, a card that
// is there but never becomes ready gives up after about a second (see kInitTimeoutMs), and every
// block transfer has its own timeout. The FatFs disk layer (diskio.h) sits on top of it.
//
// Cold code: not in ld/default_text_excludes.incl.
namespace sd_spi {

// Powers up the interface and runs the init sequence. True when a card is ready for blocks. Safe to call
// again (a card inserted after boot, or one that was removed).
bool init();
// Stops using the pins (idle, pulled up). After this ready() is false.
void deinit();
bool ready();
// 512-byte sectors on the card (0 if unknown).
uint32_t sector_count();
// Raw 512-byte sectors, for the export mode's pass-through (the FAT on the card is the host's to read).
bool read_sectors(uint32_t lba, uint8_t *buf, uint32_t count);

}  // namespace sd_spi
