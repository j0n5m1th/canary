#include "drivers/sd/sd_spi.h"

#include <cstring>
#include <initializer_list>

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#include "ff.h"
#include "diskio.h"

namespace {

constexpr uint kPinSck = 18;
constexpr uint kPinMosi = 19;
constexpr uint kPinMiso = 20;
constexpr uint kPinD1 = 21;
constexpr uint kPinD2 = 22;
constexpr uint kPinCs = 23;
#define SD_SPI_INST spi0

constexpr uint32_t kInitBaud = 400000;  // the SD spec's identification-mode ceiling
constexpr uint32_t kRunBaud = 12000000;
constexpr uint32_t kInitTimeoutMs = 1000;  // ACMD41 until the card leaves idle
constexpr uint32_t kReadTokenTimeoutMs = 200;
constexpr uint32_t kBusyTimeoutMs =
    250;  // a write's internal programming (the SD spec's 250 ms ceiling)

constexpr uint8_t kCmd0 = 0;
constexpr uint8_t kCmd8 = 8;
constexpr uint8_t kCmd9 = 9;
constexpr uint8_t kCmd12 = 12;
constexpr uint8_t kCmd16 = 16;
constexpr uint8_t kCmd17 = 17;
constexpr uint8_t kCmd18 = 18;
constexpr uint8_t kCmd24 = 24;
constexpr uint8_t kCmd25 = 25;
constexpr uint8_t kCmd55 = 55;
constexpr uint8_t kCmd58 = 58;
constexpr uint8_t kAcmd41 = 41 | 0x80;  // bit 7 marks "send CMD55 first"

// A command argument for a sector: the block number on SDHC/SDXC, the byte address on older cards.
uint32_t block_arg(uint32_t sector);

bool s_ready = false;
bool s_block_addressed = false;  // SDHC/SDXC: the command argument is a block number
uint32_t s_sectors = 0;

inline void select() {
  gpio_put(kPinCs, false);
}
inline void deselect() {
  gpio_put(kPinCs, true);
  uint8_t ff = 0xFF;
  spi_write_blocking(SD_SPI_INST, &ff, 1);  // one more clock so the card releases MISO
}

inline uint8_t xfer(uint8_t out = 0xFF) {
  uint8_t in = 0xFF;
  spi_write_read_blocking(SD_SPI_INST, &out, &in, 1);
  return in;
}

bool wait_ready(uint32_t timeout_ms) {
  const uint32_t start = to_ms_since_boot(get_absolute_time());
  do {
    if (xfer() == 0xFF)
      return true;
  } while (to_ms_since_boot(get_absolute_time()) - start < timeout_ms);
  return false;
}

// Sends a command and returns its R1 (0xFF = no answer). CS stays low for the data phase.
uint8_t command(uint8_t cmd, uint32_t arg) {
  if (cmd & 0x80) {
    cmd &= 0x7F;
    const uint8_t r = command(kCmd55, 0);
    if (r > 1) {
      deselect();
      return r;
    }
    deselect();
  }
  select();
  // CMD12 stops a multi-block read, during which the card is sending data, not sitting idle at 0xFF: it
  // must go out without waiting for the card to be ready (as must CMD0).
  if (cmd != kCmd0 && cmd != kCmd12 && !wait_ready(kBusyTimeoutMs)) {
    deselect();
    return 0xFF;
  }
  uint8_t crc = 0x01;  // the CRC is only checked for CMD0 and CMD8 in SPI mode
  if (cmd == kCmd0)
    crc = 0x95;
  else if (cmd == kCmd8)
    crc = 0x87;
  const uint8_t frame[6] = {static_cast<uint8_t>(0x40 | cmd), static_cast<uint8_t>(arg >> 24),
                            static_cast<uint8_t>(arg >> 16),  static_cast<uint8_t>(arg >> 8),
                            static_cast<uint8_t>(arg),        crc};
  spi_write_blocking(SD_SPI_INST, frame, sizeof(frame));
  if (cmd == kCmd12)
    xfer();  // the byte after CMD12 is a stuff byte
  uint8_t r = 0xFF;
  for (int i = 0; i < 10; ++i) {
    r = xfer();
    if ((r & 0x80) == 0)
      break;
  }
  return r;
}

bool read_data(uint8_t *buf, size_t len) {
  const uint32_t start = to_ms_since_boot(get_absolute_time());
  uint8_t token;
  do {
    token = xfer();
  } while (token == 0xFF && to_ms_since_boot(get_absolute_time()) - start < kReadTokenTimeoutMs);
  if (token != 0xFE)
    return false;
  spi_read_blocking(SD_SPI_INST, 0xFF, buf, len);
  xfer();  // CRC, ignored
  xfer();
  return true;
}

bool write_data(const uint8_t *buf, uint8_t token) {
  if (!wait_ready(kBusyTimeoutMs))
    return false;
  xfer(token);
  if (token != 0xFD) {
    spi_write_blocking(SD_SPI_INST, buf, 512);
    xfer();  // CRC, ignored
    xfer();
    if ((xfer() & 0x1F) != 0x05)
      return false;
  }
  return true;
}

uint32_t block_arg(uint32_t sector) {
  return s_block_addressed ? sector : sector * 512u;
}

uint32_t read_sector_count() {
  if (command(kCmd9, 0) != 0) {
    deselect();
    return 0;
  }
  uint8_t csd[16];
  const bool ok = read_data(csd, sizeof(csd));
  deselect();
  if (!ok)
    return 0;
  if ((csd[0] >> 6) == 1) {  // CSD v2: C_SIZE in bits 69..48, capacity (C_SIZE + 1) * 512 KiB
    const uint32_t c_size = (static_cast<uint32_t>(csd[7] & 0x3F) << 16) |
                            (static_cast<uint32_t>(csd[8]) << 8) | csd[9];
    return (c_size + 1) << 10;
  }
  // CSD v1: capacity = (C_SIZE + 1) * 2^(C_SIZE_MULT + 2) * 2^READ_BL_LEN bytes
  const uint32_t read_bl = csd[5] & 0x0F;
  const uint32_t c_size = (static_cast<uint32_t>(csd[6] & 0x03) << 10) |
                          (static_cast<uint32_t>(csd[7]) << 2) | (csd[8] >> 6);
  const uint32_t mult = ((csd[9] & 0x03) << 1) | (csd[10] >> 7);
  const uint32_t shift = mult + 2 + read_bl;
  return shift >= 9 ? (c_size + 1) << (shift - 9) : 0;
}

}  // namespace

namespace sd_spi {

bool init() {
  s_ready = false;
  s_sectors = 0;
  spi_init(SD_SPI_INST, kInitBaud);
  spi_set_format(SD_SPI_INST, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
  gpio_set_function(kPinSck, GPIO_FUNC_SPI);
  gpio_set_function(kPinMosi, GPIO_FUNC_SPI);
  gpio_set_function(kPinMiso, GPIO_FUNC_SPI);
  gpio_pull_up(kPinMiso);  // an empty slot reads 0xFF, never noise
  gpio_init(kPinCs);
  gpio_set_dir(kPinCs, GPIO_OUT);
  gpio_put(kPinCs, true);
  for (uint pin :
       {kPinD1, kPinD2}) {  // unused in SPI mode: inputs with a pull-up, as the card expects
    gpio_init(pin);
    gpio_set_dir(pin, GPIO_IN);
    gpio_pull_up(pin);
  }
  // 80 clocks with CS high wake the card into SPI mode.
  uint8_t ff[10];
  std::memset(ff, 0xFF, sizeof(ff));
  spi_write_blocking(SD_SPI_INST, ff, sizeof(ff));

  uint8_t r = 0xFF;
  for (int i = 0; i < 5 && r != 0x01; ++i) {
    r = command(kCmd0, 0);
    deselect();
  }
  if (r != 0x01) {
    deinit();  // nothing answered: an empty slot
    return false;
  }
  bool v2 = false;
  r = command(kCmd8, 0x1AA);
  if (r == 0x01) {
    uint8_t r7[4];
    spi_read_blocking(SD_SPI_INST, 0xFF, r7, sizeof(r7));
    deselect();
    if (r7[2] != 0x01 || r7[3] != 0xAA) {
      deinit();
      return false;  // the voltage range was not accepted
    }
    v2 = true;
  } else {
    deselect();
  }
  const uint32_t start = to_ms_since_boot(get_absolute_time());
  do {
    r = command(kAcmd41, v2 ? 0x40000000u : 0);
    deselect();
    if (r == 0)
      break;
    sleep_ms(5);
  } while (to_ms_since_boot(get_absolute_time()) - start < kInitTimeoutMs);
  if (r != 0) {
    deinit();
    return false;
  }
  s_block_addressed = false;
  if (v2) {
    if (command(kCmd58, 0) == 0) {
      uint8_t ocr[4];
      spi_read_blocking(SD_SPI_INST, 0xFF, ocr, sizeof(ocr));
      s_block_addressed = (ocr[0] & 0x40) != 0;
    }
    deselect();
  }
  if (!s_block_addressed) {
    const uint8_t r16 = command(kCmd16, 512);
    deselect();
    if (r16 != 0) {
      deinit();
      return false;
    }
  }
  spi_set_baudrate(SD_SPI_INST, kRunBaud);
  s_sectors = read_sector_count();
  s_ready = true;
  return true;
}

void deinit() {
  s_ready = false;
  s_sectors = 0;
  spi_deinit(SD_SPI_INST);
  for (uint pin : {kPinSck, kPinMosi, kPinMiso, kPinCs}) {
    gpio_init(pin);
    gpio_set_dir(pin, GPIO_IN);
    gpio_pull_up(pin);
  }
}

bool ready() {
  return s_ready;
}

uint32_t sector_count() {
  return s_sectors;
}

bool read_sectors(uint32_t lba, uint8_t *buf, uint32_t count) {
  return disk_read(0, buf, lba, count) == RES_OK;
}

}  // namespace sd_spi

// ---- the FatFs disk layer --------------------------------------------------------------------------

extern "C" {

DSTATUS disk_status(BYTE) {
  return sd_spi::ready() ? 0 : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE) {
  // The card was brought up by sd_spi::init(); FatFs never re-initialises it on its own.
  return sd_spi::ready() ? 0 : STA_NOINIT;
}

DRESULT disk_read(BYTE, BYTE *buff, LBA_t sector, UINT count) {
  if (!sd_spi::ready())
    return RES_NOTRDY;
  const uint32_t addr = block_arg(static_cast<uint32_t>(sector));
  DRESULT result = RES_OK;
  if (count == 1) {
    if (command(kCmd17, addr) != 0 || !read_data(buff, 512))
      result = RES_ERROR;
  } else {
    if (command(kCmd18, addr) != 0) {
      result = RES_ERROR;
    } else {
      for (UINT i = 0; i < count && result == RES_OK; ++i) {
        if (!read_data(buff + i * 512u, 512))
          result = RES_ERROR;
      }
      command(kCmd12, 0);
    }
  }
  deselect();
  return result;
}

DRESULT disk_write(BYTE, const BYTE *buff, LBA_t sector, UINT count) {
  if (!sd_spi::ready())
    return RES_NOTRDY;
  const uint32_t addr = block_arg(static_cast<uint32_t>(sector));
  DRESULT result = RES_OK;
  if (count == 1) {
    if (command(kCmd24, addr) != 0 || !write_data(buff, 0xFE))
      result = RES_ERROR;
  } else {
    if (command(kCmd25, addr) != 0) {
      result = RES_ERROR;
    } else {
      for (UINT i = 0; i < count && result == RES_OK; ++i) {
        if (!write_data(buff + i * 512u, 0xFC))
          result = RES_ERROR;
      }
      if (!write_data(nullptr, 0xFD))  // stop-transfer token
        result = RES_ERROR;
    }
  }
  deselect();
  return result;
}

DRESULT disk_ioctl(BYTE, BYTE cmd, void *buff) {
  if (!sd_spi::ready())
    return RES_NOTRDY;
  switch (cmd) {
    case CTRL_SYNC: {
      select();
      const bool ok = wait_ready(kBusyTimeoutMs);
      deselect();
      return ok ? RES_OK : RES_ERROR;
    }
    case GET_SECTOR_COUNT:
      *static_cast<LBA_t *>(buff) = sd_spi::sector_count();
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

}  // extern "C"
