#include "uptime_ms.h"
#include "log_store/log_export.h"

#include <cstdio>
#include <cstring>
#include <new>

#include "hardware/watchdog.h"
#include "pico/stdlib.h"
#include "pico/time.h"

#include "bsp/board_api.h"
#include "tusb.h"

#include "board/board.h"
#include "boot_trace.h"
#if defined(CANARY_HAS_SD) && CANARY_HAS_SD
#include "drivers/sd/sd_spi.h"
#include "log_store/sd_log_names.h"
#define EXPORT_SD 1
#else
#define EXPORT_SD 0
#endif
#include "debug_log.h"
#include "robot_contact/robot_contact.h"
#include "log_store/log_fat_view.h"
#include "log_store/log_store.h"
#include "lvgl.h"
// This file is log_store's UI piece: it builds the completion screen the export mode shows, so the
// theme include is the module talking to LVGL, not a layering breach.
#include "widgets/lv_theme_canary.h"

extern "C" void usb_set_export_mode(bool on);

namespace {

namespace theme = lv_theme_canary;
using log_store::FatView;

// Built once the mode starts; the index does not change while the drive is up.
FatView *s_view = nullptr;
alignas(FatView) uint8_t s_view_storage[sizeof(FatView)];
// With a MicroSD card in the slot the drive IS the card (a read-only pass-through of its sectors, so the
// host sees the card's own FAT with the bundles in its root); without one it is the synthesized flash
// volume. Decided as the mode starts.
bool s_sd_drive = false;
uint32_t s_last_io_ms = 0;
volatile uint32_t s_eject_ms = 0;  // when the host ejected the drive (0: it has not)

[[noreturn]] void reset_now() {
  boot_trace_expect_reboot();  // a deliberate reset is not a hang
  watchdog_reboot(0, 0, 10);
  for (;;) {
    tight_loop_contents();
  }
}

void build_screen() {
  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);

  lv_obj_t *column = lv_obj_create(screen);
  lv_obj_remove_style_all(column);
  lv_obj_set_size(column, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_pad_all(column, 24, 0);
  lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(column, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(column, 14, 0);

  auto add = [&](const char *text, const lv_font_t *font, lv_color_t color) {
    lv_obj_t *label = lv_label_create(column);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, text);
  };

  add("Saved logs", theme::font_prominent(), theme::text_primary());
  if (s_sd_drive) {
    add("SD card", theme::font_normal(), theme::text_primary());
    add("Connect to a computer or phone and copy the .zip files from the card's top folder.",
        theme::font_small(), theme::text_secondary());
  } else {
    static char summary[48];
    const size_t files = log_store_index().count();
    const unsigned used_kb =
        static_cast<unsigned>((log_store_total_bytes() - log_store_free_bytes()) / 1024u);
    std::snprintf(summary, sizeof(summary), "%u saved, %u KB", static_cast<unsigned>(files),
                  used_kb);
    add(summary, theme::font_normal(), theme::text_primary());
    add("Connect to a computer or phone and copy the .zip files.", theme::font_small(),
        theme::text_secondary());
  }
  add("Tap to go back", theme::font_small(), theme::text_secondary());
}

}  // namespace

// ---- the USB drive ----------------------------------------------------------------------------------

extern "C" {

void tud_msc_inquiry_cb(uint8_t, uint8_t vendor_id[8], uint8_t product_id[16],
                        uint8_t product_rev[4]) {
  std::memcpy(vendor_id, "Canary  ", 8);
  std::memcpy(product_id, "Saved logs      ", 16);
  std::memcpy(product_rev, "1.0 ", 4);
}

bool tud_msc_test_unit_ready_cb(uint8_t) {
  return s_sd_drive || s_view != nullptr;
}

void tud_msc_capacity_cb(uint8_t, uint32_t *block_count, uint16_t *block_size) {
  if (s_sd_drive) {
#if EXPORT_SD
    *block_count = sd_spi::sector_count();
#else
    *block_count = 0;
#endif
  } else {
    *block_count = s_view != nullptr ? s_view->sector_count() : 0;
  }
  *block_size = FatView::kBytesPerSector;
}

// The host ejected the drive ("Eject" on a computer or phone): the board goes back to normal, a moment later
// so the reply to the eject command still gets out.
bool tud_msc_start_stop_cb(uint8_t, uint8_t, bool start, bool load_eject) {
  if (load_eject && !start && s_eject_ms == 0) {
    s_eject_ms = uptime_ms();
  }
  return true;
}

bool tud_msc_is_writable_cb(uint8_t) {
  return false;
}

int32_t tud_msc_read10_cb(uint8_t, uint32_t lba, uint32_t offset, void *buffer, uint32_t bufsize) {
  if (s_sd_drive) {
    s_last_io_ms = uptime_ms();
    // The card is read a sector at a time through a bounce buffer on the SPI side: offset is always a
    // multiple of 512 here (the class driver hands over whole sectors), bufsize a multiple of 512.
#if EXPORT_SD
    if ((offset % 512u) != 0 || (bufsize % 512u) != 0 ||
        !sd_spi::read_sectors(lba + offset / 512u, static_cast<uint8_t *>(buffer),
                              bufsize / 512u)) {
      return -1;
    }
    return static_cast<int32_t>(bufsize);
#else
    return -1;
#endif
  }
  if (s_view == nullptr) {
    return -1;
  }
  s_last_io_ms = uptime_ms();
  uint8_t *out = static_cast<uint8_t *>(buffer);
  uint32_t done = 0;
  while (done < bufsize) {
    const uint32_t pos = offset + done;
    const uint32_t sector = lba + pos / FatView::kBytesPerSector;
    const uint32_t within = pos % FatView::kBytesPerSector;
    uint8_t block[FatView::kBytesPerSector];
    s_view->read(sector, block);
    uint32_t n = FatView::kBytesPerSector - within;
    if (n > bufsize - done) {
      n = bufsize - done;
    }
    std::memcpy(out + done, block + within, n);
    done += n;
  }
  return static_cast<int32_t>(bufsize);
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t, uint32_t, uint8_t *, uint32_t) {
  tud_msc_set_sense(lun, SCSI_SENSE_DATA_PROTECT, 0x27, 0x00);  // write protected
  return -1;
}

int32_t tud_msc_scsi_cb(uint8_t lun, const uint8_t scsi_cmd[16], void *, uint16_t) {
  (void)scsi_cmd;
  // Anything the class driver does not answer itself: "invalid command operation code".
  tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);
  return -1;
}

}  // extern "C"

// ---- entering and running the mode --------------------------------------------------------------------

bool log_export_take_boot_request() {
  if (!log_store_export_marker()) {
    return false;
  }
  // Consumed up front, so a power cycle while in the export mode comes back as the functional board.
  // If the erase fails the marker stays and the mode still runs: losing the bundle is the worse outcome.
  log_store_set_export_marker(false);
  return true;
}

bool log_export_enter() {
  // The choke point: the export mode drops the board off the network under the robot, so no entry
  // path may start it while the robot is enabled. The System menu's row (src/system_menu/
  // system_menu.cpp) relies on this check alone; the /Canary/LogExport trigger in log_triggers.cpp
  // checks first as well, so a refusal here after its check means the state changed in between.
  if (!robot_contact::may_contact_robot()) {
    return false;
  }
  if (!log_store_set_export_marker(true)) {
    return false;
  }
  reset_now();
}

void log_export_run(uint32_t (*lv_tick)(void)) {
  usb_set_export_mode(true);
  tusb_rhport_init_t dev_init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_AUTO};
  tusb_init(BOARD_TUD_RHPORT, &dev_init);
  if (board_init_after_tusb) {
    board_init_after_tusb();
  }
  // A card that answers takes over the drive; one that was pulled since the menu row was pressed leaves the
  // flash volume as before.
#if EXPORT_SD
  // The card only if it holds a FAT volume (for any other card the menu's saved count was the flash
  // store's, and that is what the drive must show).
  if (sd_spi::init()) {
    uint8_t boot_sector[512];
    s_sd_drive =
        sd_spi::read_sectors(0, boot_sector, 1) && sd_log::boot_sector_looks_fat(boot_sector);
  }
#endif
  s_view = new (s_view_storage)
      FatView(log_store_index(), log_store_flash_base(), log_store_region_sectors());

  canary_board_init();
  lv_init();
  lv_tick_set_cb(lv_tick);
  lv_display_t *lcd = canary_board_init_lvgl();
  if (lcd != nullptr) {
    build_screen();
  }
  debug_log_uart_printf("[export] saved-logs drive up: %u files\n",
                        static_cast<unsigned>(log_store_index().count()));

  s_last_io_ms = uptime_ms();
  for (;;) {
    watchdog_update();
    tud_task();
    const BoardGesture gesture = canary_board_poll();
    const uint32_t now = uptime_ms();
    if (gesture != BoardGesture::kNone) {
      s_last_io_ms = now;
    }
    const uint32_t ejected = s_eject_ms;
    if (gesture == BoardGesture::kTap || now - s_last_io_ms >= kLogExportIdleExitMs ||
        (ejected != 0 && now - ejected >= 400)) {
      reset_now();
    }
    lv_timer_handler();
  }
}
