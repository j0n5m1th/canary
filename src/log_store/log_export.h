#pragma once

#include <cstdint>

// The log export mode: the board, reset into a different personality, is a read-only USB drive (mass
// storage, nothing else) holding the saved support bundles as ordinary .zip files for a computer or phone
// to copy off (Ghost CSA takes them from the file picker). No web server and no network: the drive's
// FAT12 volume is synthesized from the log store (log_fat_view.h) and the files are read straight from
// flash. Entered from the System menu's Export logs row and left with a tap (or after kIdleExitMs without
// any host read or touch). The mode is one-shot: the "export on next boot" marker in the log store is
// consumed as the mode starts, so the next power cycle (or any other exit) is the normal functional mode;
// the board has to be put back into the export mode deliberately each time.
//
// Flash-resident cold code.

// Sets the export marker and resets the board into the export mode. Does not return on success.
// Returns false for two reasons: the Robot-contact lock (robot_contact/robot_contact.h) refuses at
// this choke point, or the marker could not be written. Callers that check the gate themselves first
// (the System menu's row does, on the same main-loop iteration) only ever see the marker failure.
// Every caller reports the refusal: ignoring it would leave the trigger silently dead.
[[nodiscard]] bool log_export_enter();

// True if the board should start in the export mode (the marker is set), and clears the marker so the boot
// after this one is the normal mode again. Call once, after log_store_init().
bool log_export_take_boot_request();

// The export mode itself: USB, display and touch, forever (it resets the board to leave). Called from
// main() before the network stack starts. `lv_tick` is LVGL's millisecond clock.
[[noreturn]] void log_export_run(uint32_t (*lv_tick)(void));

// Time with no host read and no touch after which the export mode resets back to normal, so a board
// left in it is not stuck on a robot.
constexpr uint32_t kLogExportIdleExitMs = 10u * 60u * 1000u;
