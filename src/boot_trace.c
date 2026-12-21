#include "uptime_ms.h"
#include "boot_trace.h"
#include "boot_trace_policy.h"
#include "release_build.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "hardware/structs/usb.h"
#include "hardware/watchdog.h"
#include "pico/platform/sections.h"
#include "pico/time.h"

// Enough for every milestone on the longest boot path (main() + board
// bring-up + LVGL + page activation) with headroom; overflow drops the
// newest marks rather than overwriting the oldest, since the early ones
// are the whole point. Checkpoint reporting (the watchdog path below) is
// NOT bounded by this -- it only ever needs the most recent mark, so it
// keeps working after the timeline buffer is full, including for marks
// made from the main loop long after boot.
#define BOOT_TRACE_MAX_MARKS 48

// Watchdog scratch registers -- who owns each one:
//   scratch[0], [1]  the bootrom, for reset_usb_boot() (see src/bootsel/bootsel_trigger.h)
//   scratch[2]       this file: marks watchdog-trace boots (BOOT_TRACE_SCRATCH_MAGIC_REG)
//   scratch[3]       src/log_store/log_store.cpp: the init-crash guard (kGuardInit/kGuardDisabled)
//   scratch[4]..[7]  the SDK's watchdog_enable() / watchdog_reboot()
// A new user must claim a register here and in its own file. The last checkpoint
// itself lives in uninitialized SRAM to avoid a peripheral-bus write at every
// main-loop stage.
#define BOOT_TRACE_SCRATCH_MAGIC_REG 2
#define BOOT_TRACE_MAGIC 0x1173B007u
#define BOOT_TRACE_CHECKPOINT_MAGIC 0xC4ECB007u

// Generous relative to a measured 759ms boot and a main loop that runs
// tens of thousands of iterations per second, but short enough that a
// hung board recovers on its own rather than staying dark until someone
// power-cycles it.
#define BOOT_TRACE_WATCHDOG_MS 4000

// A label pointer is only meaningful to the next boot if it points into
// this same firmware image's flash. Anything else (a RAM address, a stale
// value from a different image, uninitialized noise) is rejected rather
// than dereferenced.
#define FLASH_BASE 0x10000000u
#define FLASH_LIMIT 0x11000000u

#define BOOT_TRACE_DETAIL_MAGIC 0xD37A11EDu

typedef struct {
  const char *label;
  uint32_t at_ms;
} boot_trace_mark_t;

static boot_trace_mark_t s_marks[BOOT_TRACE_MAX_MARKS];
static size_t s_mark_count = 0;

static uint32_t s_last_usb_task_ms = 0;
static bool s_usb_task_seen = false;
static uint32_t s_usb_task_calls = 0;
static uint32_t s_max_gap_ms = 0;
static uint32_t s_max_gap_end_ms = 0;
static uint32_t s_usb_task_reentries = 0;

static const char *s_last_hang = NULL;
#if CANARY_RELEASE
// "mk<file>:<line>" -- what a release image reports for the last mark (see boot_trace.h).
static char s_mark_text[24];
#endif
static uint32_t __uninitialized_ram(s_checkpoint_addr);
static uint32_t __uninitialized_ram(s_checkpoint_magic);

// Uninitialized RAM: deliberately NOT .bss, so the startup code does not
// wipe it on the reboot that follows a hang. This is what lets a hang
// describe itself in more detail than "the last checkpoint" -- captured
// state from the moment things went wrong (see boot_trace_detailf()),
// read back by the very next boot.
static char __uninitialized_ram(s_detail)[96];
static uint32_t __uninitialized_ram(s_detail_magic);

// Raw fault registers, captured by the fault handler and formatted on the
// NEXT boot rather than in fault context -- running vsnprintf() on a stack
// that may be exactly what went wrong is a good way to turn one fault into
// an escalated double fault and lose the evidence entirely.
#define BOOT_TRACE_FAULT_MAGIC 0xFA0170EDu
static uint32_t __uninitialized_ram(s_fault)[7];

// assert() failures come through here rather than through the fault
// handler, and carry far better information than a program counter: the
// file, line and failing expression. newlib's assert() calls
// __assert_func(), which this firmware overrides below so the arguments
// are recorded instead of being printed to a UART nobody is attached to.
#define BOOT_TRACE_ASSERT_MAGIC 0xA55E2700u
static uint32_t __uninitialized_ram(s_assert)[11];

// Entries into the display driver's DMA completion interrupt, kept here
// (rather than in the driver) so it survives a reset and can be reported
// alongside a fault: that handler runs before display_ is ever assigned,
// so a non-zero count early in boot is itself a finding.
static uint32_t __uninitialized_ram(s_dma_irq_entries);

void boot_trace_note_dma_irq(void) {
  ++s_dma_irq_entries;
}

void boot_trace_detailf(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vsnprintf(s_detail, sizeof(s_detail), fmt, args);
  va_end(args);
  s_detail[sizeof(s_detail) - 1] = 0;
  s_detail_magic = BOOT_TRACE_DETAIL_MAGIC;
}

// Recorded rather than left to the SDK default handler's silent spin: a
// fault and a stuck loop present identically from outside (dead USB, dark
// display), and telling them apart is most of the diagnosis.
//
// Stores raw register values only -- the exception frame's stacked PC and
// LR (which say where the fault happened and who called it), plus the
// Cortex-M33 fault status registers (which say what kind of access and at
// what address). Formatting is deferred to the next boot; see s_fault.
void __attribute__((used)) boot_trace_fault_capture(uint32_t *frame) {
  if (s_fault[0] != BOOT_TRACE_FAULT_MAGIC) {
    s_fault[1] = frame[6];                           // stacked PC
    s_fault[2] = frame[5];                           // stacked LR
    s_fault[3] = *(volatile uint32_t *)0xE000ED28u;  // CFSR
    s_fault[4] = *(volatile uint32_t *)0xE000ED2Cu;  // HFSR
    s_fault[5] = *(volatile uint32_t *)0xE000ED38u;  // BFAR
    s_fault[6] = s_dma_irq_entries;
    s_fault[0] = BOOT_TRACE_FAULT_MAGIC;
  }
  // Spin, and let the watchdog reboot us into the boot that reports this.
  for (;;) {
  }
}

__attribute__((naked)) void isr_hardfault(void) {
  // No prologue: the exception frame the CPU just pushed has to reach the
  // capture function unmodified, and MSP is where it lives (this firmware
  // never switches to PSP).
  __asm volatile(
      "mrs r0, msp\n\t"
      "b boot_trace_fault_capture\n\t");
}

// Overrides newlib's own __assert_func(), which prints to stdout (a UART
// nobody can attach to on a robot) and then traps. The SDK's hard_assert()
// resolves here too. Records the arguments and spins, leaving the watchdog
// to reboot us into the boot that reports them.
void __assert_func(const char *file, int line, const char *func, const char *failedexpr) {
  (void)func;
  (void)failedexpr;
  if (s_assert[0] != BOOT_TRACE_ASSERT_MAGIC) {
    s_assert[1] = (uint32_t)(uintptr_t)file;
    s_assert[2] = (uint32_t)line;
    // USB controller state, for the one assert this firmware actually
    // trips (TinyUSB's endpoint-buffer bookkeeping). Which endpoint, and
    // what the hardware thought its buffer was doing, is the whole
    // question; none of it is recoverable after the reboot otherwise.
    s_assert[3] = usb_hw->buf_status;
    s_assert[4] = usb_hw->abort;
    s_assert[5] = usb_hw->abort_done;
    s_assert[6] = usb_dpram->ep_buf_ctrl[0].out;
    s_assert[7] = usb_dpram->ep_buf_ctrl[1].out;
    s_assert[8] = usb_dpram->ep_buf_ctrl[2].out;
    uint32_t ipsr;
    __asm volatile("mrs %0, ipsr" : "=r"(ipsr));
    s_assert[9] = ipsr;
    s_assert[10] = s_checkpoint_addr;
    s_assert[0] = BOOT_TRACE_ASSERT_MAGIC;
  }
  for (;;) {
  }
}

// Keeps only the last path component: the full SDK source path is far
// longer than a USB string descriptor, and the basename identifies the
// file just as well.
static const char *basename_of(uint32_t addr) {
  if (addr < FLASH_BASE || addr >= FLASH_LIMIT) {
    return "?";
  }
  const char *path = (const char *)(uintptr_t)addr;
  const char *last = path;
  for (const char *cursor = path; *cursor != 0; ++cursor) {
    if (*cursor == '/' || *cursor == 0x5C) {
      last = cursor + 1;
    }
  }
  return last;
}

#if !CANARY_RELEASE  // only the development build prints the assert function name
static const char *flash_string_or(uint32_t addr, const char *fallback) {
  if (addr < FLASH_BASE || addr >= FLASH_LIMIT) {
    return fallback;
  }
  return (const char *)(uintptr_t)addr;
}
#endif

static uint32_t now_ms(void) {
  return uptime_ms();
}

void boot_trace_init(void) {
  // Read the previous boot's checkpoint BEFORE arming the watchdog --
  // watchdog_enable() rewrites scratch[4], and starting the timer here
  // would race the read for no reason.
  if (watchdog_caused_reboot() &&
      watchdog_hw->scratch[BOOT_TRACE_SCRATCH_MAGIC_REG] == BOOT_TRACE_MAGIC) {
    const uint32_t label_addr = s_checkpoint_addr;
    if (s_assert[0] == BOOT_TRACE_ASSERT_MAGIC) {
#if CANARY_RELEASE
      // The same values, without the field names (which describe what the USB-bug
      // investigation looks at) and with the last mark as a code. Order: file:line, then
      // the USB controller registers and endpoint buffers, the IPSR, the last mark code.
      snprintf(s_detail, sizeof(s_detail), "A %s:%lu %lx %lx %lx %lx %lx %lx %lu @%lx",
               basename_of(s_assert[1]), (unsigned long)s_assert[2], (unsigned long)s_assert[3],
               (unsigned long)s_assert[4], (unsigned long)s_assert[5], (unsigned long)s_assert[6],
               (unsigned long)s_assert[7], (unsigned long)s_assert[8], (unsigned long)s_assert[9],
               (unsigned long)s_assert[10]);
#else
// The detail string is a fixed-size diagnostic; a cut-off tail is acceptable.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
      snprintf(s_detail, sizeof(s_detail),
               "A %s:%lu bs%lx ab%lx ad%lx e0o%lx e1o%lx e2o%lx ip%lu @%s",
               basename_of(s_assert[1]), (unsigned long)s_assert[2], (unsigned long)s_assert[3],
               (unsigned long)s_assert[4], (unsigned long)s_assert[5], (unsigned long)s_assert[6],
               (unsigned long)s_assert[7], (unsigned long)s_assert[8], (unsigned long)s_assert[9],
               flash_string_or(s_assert[10], "?"));
#pragma GCC diagnostic pop
#endif
      s_last_hang = s_detail;
    } else if (s_fault[0] == BOOT_TRACE_FAULT_MAGIC) {
#if CANARY_RELEASE
      // Order: stacked PC, stacked LR, CFSR, HFSR, BFAR, display-DMA interrupt entries.
      snprintf(s_detail, sizeof(s_detail), "F %08lx %08lx %08lx %08lx %08lx %lu",
               (unsigned long)s_fault[1], (unsigned long)s_fault[2], (unsigned long)s_fault[3],
               (unsigned long)s_fault[4], (unsigned long)s_fault[5], (unsigned long)s_fault[6]);
#else
      snprintf(s_detail, sizeof(s_detail),
               "FAULT pc=%08lx lr=%08lx cfsr=%08lx hfsr=%08lx bfar=%08lx dmairq=%lu",
               (unsigned long)s_fault[1], (unsigned long)s_fault[2], (unsigned long)s_fault[3],
               (unsigned long)s_fault[4], (unsigned long)s_fault[5], (unsigned long)s_fault[6]);
#endif
      s_last_hang = s_detail;
    } else if (s_detail_magic == BOOT_TRACE_DETAIL_MAGIC) {
      // A captured detail outranks the bare checkpoint: it says what went
      // wrong, not just how far we got.
      s_last_hang = s_detail;
#if CANARY_RELEASE
    } else if (s_checkpoint_magic == BOOT_TRACE_CHECKPOINT_MAGIC && label_addr != 0) {
      snprintf(s_mark_text, sizeof(s_mark_text), "mk%lu:%lu", (unsigned long)(label_addr >> 16),
               (unsigned long)(label_addr & 0xFFFFu));
      s_last_hang = s_mark_text;
#else
    } else if (s_checkpoint_magic == BOOT_TRACE_CHECKPOINT_MAGIC && label_addr >= FLASH_BASE &&
               label_addr < FLASH_LIMIT) {
      s_last_hang = (const char *)(uintptr_t)label_addr;
#endif
    } else {
      s_last_hang = "<no checkpoint>";
    }
  }
  s_detail_magic = 0;
  s_fault[0] = 0;
  s_assert[0] = 0;
  s_dma_irq_entries = 0;
  s_checkpoint_addr = 0;
  s_checkpoint_magic = BOOT_TRACE_CHECKPOINT_MAGIC;

  watchdog_hw->scratch[BOOT_TRACE_SCRATCH_MAGIC_REG] = BOOT_TRACE_MAGIC;

  watchdog_enable(BOOT_TRACE_WATCHDOG_MS, true);
}

void boot_trace_expect_reboot(void) {
  watchdog_hw->scratch[BOOT_TRACE_SCRATCH_MAGIC_REG] = 0;
}

const char *boot_trace_last_hang(void) {
  return s_last_hang;
}

void boot_trace_note_usb_task(uint32_t now) {
  if (s_usb_task_seen) {
    const uint32_t gap = now - s_last_usb_task_ms;
    if (gap > s_max_gap_ms) {
      s_max_gap_ms = gap;
      s_max_gap_end_ms = now;
    }
  }

  s_usb_task_seen = true;
  s_last_usb_task_ms = now;
  ++s_usb_task_calls;

  // Fed here rather than only from the main loop: canary_usb_task() is called from
  // inside both of the boot-path spin loops too (the display driver's
  // sleep_ms_servicing_usb() and usb_netif.cpp's linkoutput_fn()), so
  // "USB is being serviced" and "the watchdog is satisfied" stay the same
  // condition. A hang anywhere that ISN'T servicing USB is exactly what
  // should trip the watchdog.
  watchdog_update();
}

void boot_trace_note_usb_task_reentry(void) {
  ++s_usb_task_reentries;
}

// Whether marks still feed the watchdog (boot) or not (main loop); see boot_trace_policy.h.
static boot_trace_feed_state_t s_feed_state = {false};

void boot_trace_main_loop_started(void) {
  boot_trace_note_main_loop_started(&s_feed_state);
}

// What a mark does, whatever it records: `checkpoint` is what the next boot reads back if this
// one hangs (the label's address in a dev image, a file/line code in a release image), `label`
// goes in the timeline (NULL in a release image, which has no timeline text).
static void record_mark(uint32_t checkpoint, const char *label) {
  s_checkpoint_addr = checkpoint;
  if (boot_trace_mark_should_feed(&s_feed_state)) {
    // Boot: only boot_trace_note_usb_task() would otherwise feed the watchdog, and the pre-loop stages do
    // not call it between them, so every stage would share one 4 s allowance. A mark per stage
    // keeps the per-stage allowance this had before the hot loop stopped feeding.
    watchdog_update();
  }

  if (s_mark_count >= BOOT_TRACE_MAX_MARKS) {
    return;
  }
  s_marks[s_mark_count].label = label;
  s_marks[s_mark_count].at_ms = now_ms();
  ++s_mark_count;
}

#if CANARY_RELEASE
void boot_trace_mark_code(uint32_t code) {
  record_mark(code, NULL);
}
#else
void boot_trace_mark(const char *label) {
  record_mark((uint32_t)(uintptr_t)label, label);
}
#endif

size_t boot_trace_line_count(void) {
  if (CANARY_RELEASE) {
    return 0;  // the "[boot] ..." replay is log text, which a release image does not carry
  }
  // One summary line, then one line per recorded mark.
  return s_mark_count + 1;
}

void boot_trace_line(size_t index, char *out, size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  if (CANARY_RELEASE) {
    out[0] = '\0';
    return;
  }

  if (index == 0) {
    snprintf(out, out_size,
             "[boot] usb_task calls=%lu max_gap=%lums (ended at %lums) reentry=%lu marks=%u "
             "prev_hang=%s",
             (unsigned long)s_usb_task_calls, (unsigned long)s_max_gap_ms,
             (unsigned long)s_max_gap_end_ms, (unsigned long)s_usb_task_reentries,
             (unsigned)s_mark_count, s_last_hang != NULL ? s_last_hang : "none");
    return;
  }

  const size_t mark_index = index - 1;
  if (mark_index >= s_mark_count) {
    out[0] = '\0';
    return;
  }

  const uint32_t since_previous_ms =
      mark_index == 0 ? s_marks[0].at_ms
                      : s_marks[mark_index].at_ms - s_marks[mark_index - 1].at_ms;

  snprintf(out, out_size, "[boot] %2u %7lums (+%lums) %s", (unsigned)mark_index,
           (unsigned long)s_marks[mark_index].at_ms, (unsigned long)since_previous_ms,
           s_marks[mark_index].label);
}
