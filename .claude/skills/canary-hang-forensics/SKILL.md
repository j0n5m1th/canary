---
name: canary-hang-forensics
description: Diagnosing a canary board that hangs, crashes, freezes, goes dark, or stops answering USB, using src/boot_trace.{h,c}'s watchdog post-mortem, which reports where the firmware died through the USB manufacturer string so it shows up in the host's own dmesg. Covers the boot timeline trace, USB-servicing gap measurement, assert/HardFault capture, mapping a fault PC back to source, and the Debug-vs-Release build hazard that turns library assertions into fatal traps. Use this whenever the display is frozen or dark, USB enumeration fails or times out (-110), the board is unreachable, RNDIS probing fails, or anything on the board "just stops".
---

# Diagnosing a board that hangs

## Start here: these symptoms are usually one bug

A frozen or dark display, a board that stops answering USB, and a host-side enumeration failure
are almost always **one fault**. When the firmware traps, the main loop stops: LVGL stops redrawing
(the display freezes on its last frame, or stays dark if the crash came before brightness was
raised) and `tud_task()` stops running (the device stack goes silent and every host control
transfer times out).

On a Linux host this shows as `rndis_host ... failed, -110` after about 5 s
(`RNDIS_CONTROL_TIMEOUT_MS`), and the probe is never retried. The error names RNDIS, but it is a
symptom. **Do not investigate the RNDIS path first.** Find out whether the board is alive at all.

## Is the board alive at all?

From a Linux host, issue a plain `GET_DESCRIPTOR`, a standard request that needs no class driver
and no protocol state:

- **It answers:** the device stack runs, and the problem is specific to what else you were doing.
  One known pattern: USB control answers but no Ethernet data flows. That is the RNDIS OUT
  endpoint never being re-armed; see CLAUDE.md's `tud_network_recv_cb()` rule.
- **It times out too:** the whole board is wedged. Stop looking at the protocol.

For usbfs-style probing, an `ioctl(USBDEVFS_CONTROL)` from Python needs no kernel modules (useful,
since a Systemcore image cannot install `usbmon`).

## The post-mortem channel

`src/boot_trace.{h,c}` exists because a hung board has **no network, no display and no UART** you
can safely attach in a robot. The one channel that still works is enumeration itself.

A 4-second hardware watchdog reboots a hung board. On the next boot, the firmware reports where
the previous one died **in its USB manufacturer string**, which lands in the host's `dmesg`:

```bash
dmesg | grep Manufacturer
```

```
usb 3-1.1: Manufacturer: canary                                 # clean boot
usb 3-1.1: Manufacturer: HUNG:amoled: co5300 SLPOUT                # last checkpoint reached
usb 3-1.1: Manufacturer: HUNG:FAULT pc=1001a184 lr=1001a235 cfsr=00000000 hfsr=80000000 ...
usb 3-1.1: Manufacturer: HUNG:A rp2040_usb.c:238 bs0 ab0 ... ip30 @loop: page_manager_poll
```

| Prefix | Means |
|---|---|
| `HUNG:A <file>:<line> …` | An `assert()` fired. File and line are captured directly: the most useful outcome. |
| `HUNG:FAULT pc=… lr=… cfsr=… hfsr=… bfar=… dmairq=…` | A HardFault. Decode below. |
| `HUNG:<checkpoint>` | Neither fired; this is the last `boot_trace_mark()` reached before the watchdog. I2C transfers time out and the bus is recovered, so a hang right after an I2C mark points at something new. |
| `canary` (plain) | The previous boot ended cleanly. |

The state survives the reset because it lives in `__uninitialized_ram` (not `.bss`, which startup
zeroes) plus two watchdog scratch registers.

## Adding checkpoints

Add `boot_trace_mark("short label")` calls around whatever you are narrowing down. Keep labels
under about 26 characters so `HUNG:` + label still fits a USB string descriptor, and pass string
literals (the label is stored by pointer). During boot each mark also feeds the watchdog, so the
code *between* two marks is what the watchdog blames; once the main loop starts
(`boot_trace_main_loop_started()`), marks no longer feed it and `canary_usb_task()` (every
iteration) does.

Bisect by adding marks until the gap that holds the hang is a single call.

## Decoding a fault report

```bash
TC=~/.pico-sdk/toolchain/*/bin
$TC/arm-none-eabi-addr2line -f -C -i -e build/canary.elf 0x1001a184
```

- **`hfsr=80000000`** is `DEBUGEVT`: a `BKPT` executed with no debugger attached. With `cfsr=0`
  (no bus, memory or usage fault) that means an assertion or `panic()`, **not** a bad memory
  access. If `addr2line` lands in `_exit` or `__assert_func`, it is an assert; the `HUNG:A` form
  gives file and line.
- **`cfsr` non-zero** is a genuine fault; `bfar` holds the offending address when `BFARVALID` is
  set.
- **`bfar=e000ed38`** is the register's own address read back: it means invalid, ignore it.
- **`ip30`** is the IPSR: exception 30, IRQ 14, `USBCTRL_IRQ` on the RP2350. The fault happened in
  interrupt context, which rules out most application-thread theories at once.
- **`dmairq=N`** counts display DMA interrupt entries, to confirm or rule out the DMA handler.

## The Debug-vs-Release hazard (check this first)

**A Debug build drops `-DNDEBUG`, which leaves every Pico SDK and TinyUSB `assert()` live, and on
a board with no debugger an `assert()` is a `BKPT` that escalates to a HardFault.** Conditions
those libraries tolerate in production become fatal. For example, TinyUSB's
`assert(buf_ctrl & USB_BUF_CTRL_FULL)` (`rp2040_usb.c`, in the USB IRQ) is compiled out of every
shipping RP2040/RP2350 USB device; live, it can fire, trap and kill the board, which then looks
like a permanent RNDIS enumeration failure.

A Debug build also makes the SDK define `CFG_TUSB_DEBUG=1`, and TinyUSB's `tu_printf` is plain
`printf`, a *blocking* UART at 115200 on this firmware, with log sites on every transfer.
`src/tusb_config.h` force-`#undef`s `CFG_TUSB_DEBUG`, but `NDEBUG` still follows the build type.

```bash
python scripts/build.py                            # Release by default, passed explicitly
```

`build.py` passes `CMAKE_BUILD_TYPE` on every run, but a `build/` directory configured by hand as
Debug stays Debug. Confirm rather than assume:

```bash
grep -E "^CMAKE_BUILD_TYPE" build/CMakeCache.txt
grep -c NDEBUG build/compile_commands.json          # 0 means asserts are live
```

## The boot timeline and the USB-servicing gap

Every 30 s or so a dev build replays its boot trace over the UDP debug log (trace channel, UDP
only), paced so it is not dropped:

```
[boot] usb_task calls=9021135 max_gap=446ms (ended at 31200ms) reentry=0 marks=48 prev_hang=none
[boot]  0       3ms (+3ms) tusb_init done
[boot]  5     483ms (+405ms) amoled: reset() done
[boot] 24     692ms (+26ms) board: FT3168 touch OK
[boot] 36     746ms (+0ms) main loop entered
```

- **`max_gap`**: the longest stretch with `tud_task()` unserviced. Anything near Linux's 5 s
  control-transfer timeout breaks enumeration; healthy is tens of milliseconds. **Measure it before
  believing a "USB starvation" theory.**
- **`reentry`**: blocked re-entrant `tud_task()` calls. Must be 0. `tud_task()` is not re-entrant,
  and calling it from lwIP's transmit path (as TinyUSB's own `net_lwip_webserver` example does)
  also re-enters lwIP, which is built `NO_SYS=1` with no locking.
- **`prev_hang`**: the same post-mortem string as above, for a board that is alive now.
- **Per-mark deltas**: where boot time goes.

Call `canary_usb_task()`, never `tud_task()` directly: it measures the gap, enforces the
re-entrancy guard and feeds the watchdog.

**A release build (`build.py --release`) has no UDP replay**: the `[boot]` lines are compiled out
with the rest of the debug log (`boot_trace_line_count()` returns 0). The marks, the watchdog
post-mortem and the manufacturer string still work, in **code form**: a release image has no label
text, so the string reads `mk<file>:<line>`, and the assert and fault reports print the same values
without field names (`F <pc> <lr> <cfsr> <hfsr> <bfar> <dmairq>`;
`A <file>:<line> <usb regs...> @<mark code>`). Decode a mark with
`python scripts/boot-trace-decode.py "<the dmesg line>" --rev <tag or commit the release was built from>`,
and map a fault PC with the matching release ELF (`build-release/canary.elf`, or the
`release-private` archive; never shipped). To see the whole timeline, reproduce on a dev build.

## Self-recovery, and its deliberate limit

The watchdog makes a hung board reboot itself instead of staying dark until a power cycle. It does
**not** drop into BOOTSEL after repeated crashes, on purpose: a board that turned itself into a USB
drive mid-match would be far worse than one that keeps retrying. If you add that for debugging,
take it out again.

A crash-looping board cannot be rebooted into BOOTSEL over NT4 (it never connects), so it needs a
physical BOOTSEL press; the `systemcore-remote` skill covers doing that without unplugging it from
the robot.

## Before trusting any hardware result

Check the flashed image's checksum against the one you built. `scripts/build.py` leaves the
previous `.uf2` in place when a build fails, so a compile error followed by a flash reflashes the
*old* firmware, which reads as "my fix did nothing" or as a passing check of code that never ran.
