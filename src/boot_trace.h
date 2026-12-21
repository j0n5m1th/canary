#pragma once

#include <stddef.h>
#include <stdint.h>

#include "release_build.h"

// -----------------------------------------------------------------------
// Early-boot observability, and post-mortem reporting for a hang.
//
// Everything logged through debug_log.h before the USB-Ethernet link is
// actually carrying traffic is lost: UART needs a physically attached TTL
// adapter (a ground-loop hazard while the board is powered from a robot's
// 12V system), and the UDP transport broadcasts onto
// whichever network candidate is currently selected, which at boot is
// almost never the one the listening host is on. That blind spot covers
// exactly the window this board's USB/RNDIS problems live in.
//
// Two mechanisms, for the two cases:
//
//   1. The board is alive: the early timeline is kept in RAM and dumped
//      verbatim later, once a transport exists -- plus the one measurement
//      that can't be reconstructed from timestamps after the fact, the
//      longest stretch during which nothing serviced the USB device stack.
//
//   2. The board hangs: a hardware watchdog reboots it, and the last
//      checkpoint reached before the hang is reported through the USB
//      *manufacturer string* (see src/usb_descriptors.c) -- deliberately,
//      because enumeration is the one channel confirmed to still work when
//      a hung board offers no network, no display, and no UART. It shows
//      up in the host's own `dmesg`.
// -----------------------------------------------------------------------

#ifdef __cplusplus
extern "C" {
#endif

// Call once, first thing in main(), before tusb_init(). Recovers the
// previous boot's hang location (if the previous boot was killed by the
// watchdog) and then arms the watchdog.
void boot_trace_init(void);

// Called by canary_usb_task() (src/network/usb_netif.h, the one place tud_task() runs) each time
// it runs: records the interval since the previous call (the longest such
// interval is the worst-case window in which the host's control transfers
// go unanswered -- Linux's rndis_host gives up after 5s and never retries
// the probe) and feeds the watchdog.
void boot_trace_note_usb_task(uint32_t now_ms);

// Called by canary_usb_task() when it refuses a re-entrant call; counted in the summary line.
void boot_trace_note_usb_task_reentry(void);

// Records `label` against the current ms-since-boot, and stores it as the
// checkpoint the watchdog will report if the board hangs before the next
// mark. `label` is stored by pointer, not copied -- pass string literals
// only. During boot (until boot_trace_main_loop_started()) a mark also feeds
// the watchdog, so each boot stage gets its own 4 s allowance; once the main
// loop runs it does not -- the USB service path (canary_usb_task(), every
// iteration) owns feeding, so the many hot-loop checkpoints cost no peripheral
// write.
// The post-mortem checkpoint is kept in uninitialized SRAM, avoiding a
// peripheral-register write on each hot-loop mark.
void boot_trace_mark(const char *label);

// ---- Release builds -----------------------------------------------------------------
// The labels ("amoled: co5300 0xC4", "board: FT3168 touch OK") describe the display
// bring-up and the boot order, so a release image does not carry them. There,
// boot_trace_mark(label) records a CODE instead -- the id of the file the mark is in and its
// line number -- and the post-mortem manufacturer string reads "mk<file>:<line>" instead of
// the label. scripts/boot-trace-decode.py turns that back into the source line (give it the
// release's git revision, since the line numbers belong to that revision). The label argument
// is not evaluated and costs nothing.
//
// Every file that calls boot_trace_mark() must #define BOOT_TRACE_FILE_ID to its own number
// (a release build fails to compile without it) and be listed in src/boards/<id>/boot_trace_files.txt:
//   1 = the board file, 2 = the display driver (both per board, see that file; the numbers
//   are what boot-trace-decode.py --board <id> maps back to a source file)
//   3 = src/main.cpp
//   4 = src/boot_sequence.cpp
//   5 = src/app_loop_ui.cpp
#if CANARY_RELEASE
void boot_trace_mark_code(uint32_t code);
#define BOOT_TRACE_CODE() (((uint32_t)(BOOT_TRACE_FILE_ID) << 16) | ((uint32_t)__LINE__ & 0xFFFFu))
#define boot_trace_mark(label)               \
  do {                                       \
    (void)sizeof(label);                     \
    boot_trace_mark_code(BOOT_TRACE_CODE()); \
  } while (0)
#endif

// Call once, just before the main loop starts. From then on boot_trace_mark() no longer feeds the
// watchdog (canary_usb_task() does, every iteration).
void boot_trace_main_loop_started(void);

// Records a formatted detail string that outranks the plain checkpoint in
// the post-mortem report. Lives in uninitialized RAM (not .bss), so unlike
// an ordinary global it is NOT wiped by the startup code on the reboot
// that follows -- which is the only reason a hang can describe itself.
void boot_trace_detailf(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

// Counts entries into the display driver's DMA completion interrupt, in
// storage that survives a reset, so the count can be reported alongside a
// fault.
void boot_trace_note_dma_irq(void);

// The checkpoint (or detail, when one was recorded) the previous boot last
// reached before hanging, or NULL if the previous boot ended cleanly -- a
// normal power-on, or a deliberate BOOTSEL reboot -- rather than being
// killed by the watchdog.
const char *boot_trace_last_hang(void);

// Call right before a DELIBERATE watchdog reset (leaving or entering the log export mode): the next boot
// then does not mistake it for a hang and report "HUNG:" in the USB manufacturer string.
void boot_trace_expect_reboot(void);

// Formats the trace as `count` lines, one per boot_trace_line() call --
// bounded by the internal capacity, so this is safe to call at any time,
// including before any mark has been recorded.
size_t boot_trace_line_count(void);

void boot_trace_line(size_t index, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
