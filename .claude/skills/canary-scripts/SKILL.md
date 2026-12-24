---
name: canary-scripts
description: Rules for running the canary repo's dev scripts (scripts/) on the firmware for the RP2350 NT4 dashboard board - building (and Release vs Debug, which changes behavior on hardware), host tests, the golden-image (pixel) check and accepting a visual change, the headless preview, remote BOOTSEL over NT4, flashing a board in BOOTSEL, checking the USB network adapter, debugging an NT4 WebSocket handshake, watching the live UDP debug log, and the Systemcore hot-plug fix. Use whenever the user asks to build, compile, flash, test, run tests, preview the display or a page, run or update the goldens / screenshots / visual regression check, check the USB adapter or ping the board, debug NT4 connectivity, watch or tail the debug log, or fix Systemcore hot-plug, even if they do not name a script.
---

# canary dev scripts

Which script does what, with every option: [docs/internals/scripts-reference.md](../../../docs/internals/scripts-reference.md)
and the command table in CLAUDE.md; workflows (build, test, flash, goldens, release images) are in
[docs/developing.md](../../../docs/developing.md). Do not hand-roll `cmake`, `ctest` or WebSocket
logic these scripts already do. Run from the repo root as `python scripts/<name>.py`. This skill
holds only the rules an agent must follow.

## Rules

**Pick the board explicitly.** Each board builds in its own directory (`build/` for the default,
`build-<id>/` for the others); pass `--board <id>` to both `build.py` and `flash-bootsel.py`.
Without it, `flash-bootsel.py` refuses to guess when several boards have a `.uf2`, and it refuses a
build directory whose own board record names another board. A clean log with a dark display often
means the wrong `.uf2` was flashed.

**Never build Debug for hardware.** Debug drops `-DNDEBUG`, so a Pico SDK or TinyUSB `assert()`
becomes a BKPT and then a HardFault with no debugger attached. `build.py` passes
`CMAKE_BUILD_TYPE` on every run, but a hand-run `cmake` keeps what an old cache holds, so verify:

```bash
grep -E "^CMAKE_BUILD_TYPE" build/CMakeCache.txt
grep -c NDEBUG build/compile_commands.json          # 0 means asserts are live
```

See `canary-hang-forensics` for what a trapped board leaves behind.

**Always checksum what you flash** (`md5sum build/canary.uf2`). A failed build leaves the old
`.uf2`, so flashing it silently reflashes old firmware and reads as "my change had no effect". Never
hand-copy a `.uf2` from `build/` to publish it (it contains log text); releases come from
`release.py`.

**Board on a Systemcore, not this machine:** `host-check`, `validate-usb-ethernet`,
`udp-log-listen` and `flash-bootsel` look at the wrong computer. Use the `systemcore-remote` skill
(SSH flashing, remote log, which interface name and address the board got).

**Quiet by default.** `build.py` and `run-tests.py` print one summary line per step (the tail of
the output on failure) and write everything to `build/build.log` / `tests/build/run-tests.log`:
`Grep` those instead of re-running with `--verbose`. `udp-log-listen.py` always writes the full
stream to its log file (`--grep` only narrows stdout); read that file with `Grep`. Logs are
gitignored and pruned (`--keep-logs`, default 20): do not clean them.

**Release boards are silent** (every `debug_log_*` is compiled out): reproduce on a dev build. The
USB manufacturer-string post-mortem still works; decode `mk<file>:<line>` with
`boot-trace-decode.py "<dmesg line>" --rev <git revision>` (`canary-hang-forensics`).

**Golden failures:** `golden-images.py check` writes `<name>.actual.png` and `<name>.diff.png`
(magenta = changed) to `tools/lv_preview/build/golden-diff/`: `Read` the diff. Run `update` only if
the change is intended, and review before committing `tests/golden/`.

## Build, flash, validate

1. `python scripts/build.py --board <id>` (`--clean` after switching branches or changing
   `CMakeLists.txt`).
2. BOOTSEL: if the board is running and NT4-connected, `trigger-bootsel.py --host <nt4-server-ip>`
   (the NT4 *server* the board connects to, or `127.0.0.1` for a local sim, not the board's
   address). Otherwise ask the user to hold BOOTSEL and reconnect USB, and wait for confirmation.
   Never run `flash-bootsel.py` without one of those.
   - Dev builds only (a release build ignores the topic). If the drive does not appear within the
     15 s `--drive-timeout`, fall back to the physical button; do not retry blind. A crash-looping
     board needs a physical press.
   - Plugged into a Systemcore, the script always reports `BOOTSEL drive never appeared` (it
     watches this computer) though the board did reboot; ignore it and flash over SSH
     (`systemcore-remote`).
3. `python scripts/flash-bootsel.py --board <id>`: copies the `.uf2` to the BOOTSEL drive (label
   `RP2350` on this hardware, not `RPI-RP2`), else falls back to `picotool load ... -f -x`.
4. `host-check.py` and/or `validate-usb-ethernet.py`. Exit codes: validate 1 = no adapters,
   2 = none USB-like; host-check 1 = no USB-like adapter, 2 = adapter found but the board (guessed
   as the first address of the adapter's /29) never answered a ping.
5. Stuck on the `Connecting` splash (long press, Diagnostics, `NT4 Status`):
   `nt4-handshake-check.py --host <ip> --port 5810` stands in for a server.

## Several boards

`trigger-bootsel.py --host <ip> --device <ID>` reboots one board; without `--device` it refuses when
more than one is on the server (`--all` reboots them all). `publish-page.py` takes `--device` too.

## Systemcore hot-plug fix

Only for a board plugged into a Systemcore after boot whose interface never gets a static IP
(`scripts/systemcore/systemcore_hotplug_fix_apply.py`, rollback beside it). **Check it applies
first:** the image normally renames the board's adapter `ethadaptN`, which takes its address from the
board's own DHCP server (in `172.28/15`); the udev rule never fires for it and nothing is broken. Run
`ip -br addr`: the fix only concerns a board still named `usb0` or `usb1` (the `systemcore-remote`
skill, "Network layout").

## Live debug log (UDP)

Dev builds only. Use `udp-log-listen.py` for freezes, reconnect loops, NT4 traffic or page
transitions instead of asking for a UART capture: a bounded `timeout` for a repro window, or
`run_in_background` for a longer watch.

- The listener must run on the host at the far end of the link; **with a Systemcore it hears
  nothing** (use the listener from `systemcore-remote`). If it goes silent, check the host NIC's
  receive counters before blaming the firmware.
- Lines are prefixed with the listener's receive time and the firmware sequence number
  (`#0000000042`): a gap is a dropped datagram. The firmware's UDP queue is small and drops lines
  on a big announce burst: count bursts with the NT4 diagnostics `A`/`K` counters, not
  `announced:` lines.
- The boot replay (`[boot]` lines) is UDP-only, so NT4 `watch` never shows it (see
  `canary-hang-forensics`). Only the `DEBUG_LOG_TRACE(...)` sites (every binary frame and value
  update) need `-DDEBUG_LOG_VERBOSE=1`.
- Nothing arriving: check the `Connecting` splash (the server being tried) and the `diagnostics`
  page (`Network`, `RP USB IP`), or capture on the host's USB-Ethernet interface (UDP port 6810).

On Windows, `ninja` and the arm-none-eabi toolchain must be on `PATH`. VS Code's terminal adds them
(`.vscode/settings.json`); a plain shell may need them set (docs/developing.md, "How the build
finds the SDK").
