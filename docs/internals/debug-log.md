# Debug log and the diagnostics page

Detail behind the Debug log section of
[architecture.md](../architecture.md#debug-log-and-diagnostics). Read the log with
`python scripts/udp-log-listen.py --port 6810`; its options are in
[scripts-reference.md](scripts-reference.md).

## Live debug log (UDP)

Dev builds only. A release build (`CANARY_RELEASE`) compiles the log out: it sends no UDP lines and
publishes nothing on `/Canary/Devices/<id>/Status/DebugLog`.

`src/debug_log.{h,c}` formats lines and `src/debug_log_udp.cpp` sends them as UDP datagrams. The log
is live from early in boot, right after the USB network interface comes up, and works whether NT4 is
connected or not.

UDP replaced UART as the main transport for two reasons:

- A UART write blocks, and with no operating system a stalled write freezes the whole device. A
  250 Hz topic logged over a 115200-baud link needed nearly twice the bytes per second the link
  carries, and the board hung. `udp_sendto()` never blocks: with no listener, the packet is dropped.
- UART needs a wired TTL adapter.

UART (TX on GP0, RX on GP1) is still the only option before the network interface is up.

- **Wire format.** One newline-terminated line per datagram, with a sequence number and a
  millisecond-since-boot timestamp: `#0000010647 [0000123456] [NT4] binary frame len=21`. A gap in
  the sequence numbers means a lost datagram. The timestamp, not arrival order, orders events. The
  field is dashes (`[----------]`) on a line logged before the boot sequence installed the clock --
  it should not appear past the first boot lines.
- **Destination.** Unicast to the interface's gateway, which is the current network candidate's
  server (the PC or Systemcore at the far end of the USB link), port 6810. Lines are dropped until a
  candidate is applied, so the capture host must be that host. Unicast, not broadcast: a bridged or
  forwarding host cannot pass it on.
- **Two channels.** `debug_log_line()` and `debug_log_linef()` are always on, go to UART, UDP and
  the `/Canary/Devices/<id>/Status/DebugLog` topic, and carry low-frequency events (connect, close, retry, page
  changes, custom-page results, parse failures). `debug_log_trace_linef()` goes to the UDP queue
  only and never touches UART, so it is safe for high-rate data. The `DEBUG_LOG_TRACE(...)` macro
  also gates the chatty per-frame protocol trace behind `-DDEBUG_LOG_VERBOSE=1`, off by default. The
  UDP queue holds 20 lines and drops the newest when it overflows, so count topics from the `A` and
  `K` counters on the diagnostics page, not from `announced:` lines.
- **Raw value dumps.** Hex dumps of `raw` or struct topics (`ControlWord`, `Pose2d`) go to the trace
  channel only: once on a topic's first value, then at most once per `NT4_RAW_DUMP_INTERVAL_MS`
  (1000 ms) with a count of the updates in between. The rate-limit state is a small table keyed by
  topic id (`NT4_RAW_DUMP_TRACKED`).
- **Never log per item through the primary channel in a hot path.** `debug_log_linef()` blocks for
  about 8 ms a line and republishes the line over the NT4 connection. Once per topic across a large
  announce burst, it stalled the loop long enough for the server's keepalive to drop the connection.
  Use the trace variant.
- **Disabling.** `-DCANARY_UDP_LOG=0` skips bringing up the socket, for a build that should add no
  traffic to the field-facing USB link.

### The `loop:` line and profiling

Once a second the main loop logs one line, for example
`loop: 19500 iters/s, 5000 XIP misses/s heapmin=NNNN lvmax=NN%`.

- `iters/s` is the main-loop rate.
- `XIP misses/s` counts flash-cache misses. Hot code runs from SRAM (the object files in
  `ld/default_text_excludes.incl.in`) and the rest runs from flash through a 16 KB cache. A jump means
  new hot code is running from flash.
- `heapmin` is the lowest free C heap in bytes seen so far. It is the same headroom
  `scripts/report-memory.py` reports, at runtime. 0 means the next `new` fails. `lvmax` is the
  highest LVGL pool use as a percentage of `LV_MEM_SIZE`. Both are sampled once a second by
  `src/diagnostics/memory_watermarks.cpp`, so a shorter spike can be missed.
- **Stall diagnostic.** When one pass, or just `lv_timer_handler()`, takes at least
  `MAIN_LOOP_STALL_THRESHOLD_MS` (50 ms), a trace line such as
  `loop stall: total=71ms lvgl=42ms other=29ms` says whether rendering or everything else was slow.
- **Per-stage profiler.** Build with `CANARY_LOOP_PROFILE=1` (a `#define` in
  `src/diagnostics/loop_profile.h`, off by default) to get a `[prof] cus/iter ...` line with each
  stage's average cost in hundredths of a microsecond. The timer reads cost a few microseconds themselves, so confirm a final loop rate with
  profiling off.
- **PC-sampling profiler.** Build with `CANARY_PC_SAMPLE=1` (off by default, big in RAM). A top
  priority timer interrupt records the interrupted program counter 2000 times a second and sends
  rounds of 8192 samples as `[pcs] ...` trace lines. Capture them with `udp-log-listen.py --out`,
  then run `python scripts/dev/pc-profile.py <log>` to see the hot functions and whether each runs from
  flash or SRAM. This is how the SRAM list was chosen. Never flash a profiling image with under
  about 1.1 KB of headroom: it may not enumerate, and then only a physical BOOTSEL press recovers
  the board.
- **Stack watermark.** `CANARY_STACK_WATERMARK` (CMake option) reports peak stack use for both
  cores.

## The diagnostics page

The hidden `diagnostics` page (open it from the System menu) shows these rows, updated live:

| Row | Meaning |
| --- | --- |
| Firmware | The version line, for example `v0.7.3 (a1b2c3d)`, with a `-dev` suffix on a dev build. |
| Uptime | Time since boot: `41s`, `7m 12s`, `2h 05m`, `3d 4h`. |
| ID / USB IP | Device ID, then the board's current address, which follows the active network candidate. |
| NT4 Status | `Idle`, `Connecting`, `Waiting HTTP`, `Connected` or `Retrying`. |
| NT4 Diagnostics | The counter string, below. |
| Network | The active candidate, whether it is locked (connected, or only just dropped: `network_rotation.h`) or still probing, how many have been tried, and, while probing, a countdown to the next one. |
| Alerts Status | The Systemcore alerts feed's state. |

**NT4 Diagnostics counters:** `F<frames> T<text> B<binary> A<announcements> V<values applied>
U<unknown topic ids> E<parser errors> O<values too long to keep> N<values of an unsupported type>
R<binary frames decoded record by record> K<known topics>/<capacity> X<announces dropped, table
full> S<subscriptions>/<capacity>`.

- `O` counts string values of 128 bytes or more, or raw values over 128. `N` counts values of a type
  the board cannot decode (float, numeric arrays). Each is dropped alone; the rest of the same frame
  still applies.
- `R` counts binary frames too big for the 8 KB receive buffer (`NT4_RX_BUF`). They are decoded
  record by record instead of being skipped.
- `X` should be 0. A server `unannounce` frees its topic's slot, so a nonzero `X` with `K` at
  capacity means more topics were live than the table holds, and some topic can never update.
- `S` counts distinct subscribed names. The set is refcounted, so FMS's four `ControlWord` boxes are
  one entry. The permanent ones are always counted
  (`src/nt4/nt4_subscriptions.h` lists them), and the page on screen adds its distinct topics. Custom-page
  topic probes are separate and do not count.
- If `U` keeps climbing while a topic you expect does not update, check the raw-value dumps in the
  UDP log and `/Canary/Devices/<id>/Status/DebugLog` for what is arriving.
- The same string is mirrored to `/Canary/Devices/<id>/Status/DebugLog` every 5 s while connected.

`src/board/board.h` also declares `canary_board_diagnostics_orientation()` and
`canary_board_diagnostics_touch_status()`. They are implemented per board and wired through
`diagnostics_provide_orientation()` and `diagnostics_provide_touch_status()` in
`src/diagnostics/diagnostics_device.cpp`, but no page uses them. Adding them to a page once broke boot on the AMOLED board, and the cause was never
confirmed. Treat re-adding them as reopening that problem, not as a heap check.

Dropped USB network frames (the 8-slot receive ring was full in `tud_network_recv_cb()`) are logged
to the UDP log as `[main] USB frame dropped (total=N)`.
