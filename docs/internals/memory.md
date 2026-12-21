# Main-SRAM memory map and savings plan

Where the AMOLED164 build's main SRAM goes, which costs could plausibly shrink, and how to measure
a change. The headroom is the free main SRAM that is left. No figure is copied here, because every
change moves it: run the scripts for the current one.

- `python scripts/report-memory.py` prints how much is left for the build you made.
- `scripts/memory-map.py` says where the rest went and, with `--compare`, what a change moved.

Both read the build's own ELF and linker map, so the numbers always match the image you built.

## Release builds have more headroom

`python ./scripts/build.py --release` (see [releasing.md](../releasing.md)) compiles every debug-log
string and the code that formats it out of the image. The release build therefore has more headroom
and a smaller flash image than the dev build of the same source.
`python ./scripts/report-memory.py --build-dir build-release` (and
`memory-map.py --build-dir build-release`) measures it. Budget new SRAM-resident code against the dev
number, which is the smaller one.

## Measuring a change (the loop)

```
python ./scripts/build.py
python ./scripts/memory-map.py --save build/before.json
# ... make one memory change ...
python ./scripts/build.py
python ./scripts/memory-map.py --compare build/before.json     # headroom delta, per-group and per-object deltas
```

- `python ./scripts/memory-map.py` alone prints the map (groups, kinds, the largest objects and
  symbols). `--top N` / `--symbols N` widen it, `--json` prints it as JSON, `--board lcd147`
  reports the other board (`build.py --board lcd147` first). `build/` is git-ignored, so keep
  scratch snapshots there.
- A SRAM change is not done when the number drops. Also run `python ./scripts/run-tests.py --golden`,
  flash, and read the runtime watermarks (see "Checking a change on the board" below).
- The groups come from `GROUP_RULES` at the top of `scripts/memory-map.py` (object-file patterns).
  When a new subsystem gets a noticeable buffer, add a rule; `tests/scripts/test_memory_map.py`
  covers the rules.

## The shape of the map

`memory-map.py` prints the current groups. The big ones, roughly in order of size, are:

- the display buffers (LVGL render strips, the software-rotation scratch buffers, the blit scratch);
- code that runs from SRAM instead of flash (LVGL's draw code, the firmware's hot paths, TinyUSB and
  lwIP, the JPEG decoder), chosen per object in `ld/default_text_excludes.incl.in`;
- the LVGL memory pool (`LV_MEM_SIZE`), which also holds the JPEG decoder state while a camera page is
  up;
- the NT4 topic table, string pool and client buffers;
- USB and lwIP networking (the transmit queue, packet pool and heap);
- the Alerts table, the custom-page and camera state, and a tail of small statics.

**The headroom is the C heap.** It is the space from the end of static data to the end of main SRAM,
minus a small reservation. Every `new` / `malloc` is paid out of it, and every byte freed in the
groups above becomes heap. (The RP2350's two scratch banks, which hold the core stacks, are separate
from the main SRAM and are not in the map.)

## Savings candidates

Each is one change, none measured yet. Before it, run the loop above; after it, the board checks
below.

| Candidate | Where | Risk and what to check |
|---|---|---|
| **Shrink the NT4 topic table** | `NT4_MAX_TOPICS`, `NT4_STRING_VALUE_MAX`, `NT4_TOPIC_NAME_MAX`, `NT4_TOPIC_TYPE_MAX` in `src/nt4/nt4_topics.h` | Medium. A slot costs name + type + value + metadata; normal operation uses a small fraction of the slots (the `K<used>/<max>` in the NT4 log line). Custom-page topics never enter the table. Measure the real need first; a too-small table shows as dropped announces. Tests: `tests/nt4/test_topics.c`, `test_option_list.c`, `test_page_activation_memory`. |
| **Smaller display strips** | `BUFFER_HEIGHT` in `src/drivers/amoled164/waveshare_rp2350_amoled_164.h` | Medium-high. The strip buffers scale with it; more, shorter flushes per frame, and the CO5300 column-256 workaround (`co5300::plan_windows()`, shared by `flush()` and `blit()`) runs per strip. Change `BUFFER_HEIGHT` alone first, in small steps. Needs an on-device frame-rate check (the Swerve page and the swipe slide) and a look for the old seam artifact. One driver strip buffer instead of two saves more but gives up the overlap of one strip's DMA with copying the next (`strip_buffers_`). See [drivers.md](drivers.md). |
| **Camera path** | the `CAMERA_JPEG_RAM(...)` markers and `s_jpeg` in `src/camera/camera_jpeg.c`; the core1 stack in `src/camera/camera_stream.cpp` | Medium-high. Much SRAM-resident code for one page. Moving the decoder to flash, or keeping only the per-MCU hot loop in SRAM, costs decode speed: profile first (`build.py --pc-sample`, `scripts/dev/pc-profile.py`), keep `CAMERA_JPEG_RAM` only on the functions that dominate, and compare decode ms per frame (`scripts/dev/mjpeg-test-server.py`; the page caption shows it). The decoder stays at `-O3` (see "What past savings settled" below). See [architecture.md](../architecture.md#camera-limits-and-measured-speed). |
| **Network buffers** | `TRANSMIT_FRAME_QUEUE_SIZE` in `src/network/usb_netif.cpp`; `PBUF_POOL_SIZE`, `MEM_SIZE` in `src/lwipopts.h` | Medium. The transmit queue exists to stop "occasional ping loss" (see [gotchas.md](gotchas.md)); host tests do not exercise real USB, so the board is the test: `scripts/host-check.py`, `scripts/validate-usb-ethernet.py`, a long ping run counting loss, NT4 under load (`scripts/dev/drive-bench-publisher.py`), and a Windows host (RNDIS must stay configuration #1). |
| **Small tables** | `ALERTS_MAX_ENTRIES` in `src/alerts/alerts_table.h`; `PAGE_LOADER_MAX_PAGES` in `src/pages/page_loader.h`; the alerts list widget | Low each. Each needs a "how many do we really need" decision from real data, tied to the size with a `static_assert`, with the overflow behavior kept and tested. `memory-map.py --top 40` lists what is in the "Other" group. |
| **Return code to flash** | `ld/default_text_excludes.incl.in` | Medium. A lot of code runs from SRAM, chosen by profiling; code layout alone swung the main loop by about 30% ([gotchas.md](gotchas.md)). Profile under the standard bench (the Swerve page driven by `scripts/dev/drive-bench-publisher.py`), rank the SRAM-resident objects by share of samples, and move ONE object per change, re-running the same bench (main-loop `iters/s`, `XIP misses/s`). Never judge by size alone. |

Ruled out: shrinking the LVGL pool. `test_page_activation_memory` runs the pool out on the
four-selectable custom page with an open picker (and requires spare pool beyond that), and the pool is
sized so the camera page can keep its largest frame buffers; do not shrink it without a smaller camera
need.

### General guidance

- **One candidate per change.** Stacked changes cannot be separated afterwards, for the savings or
  for any performance effect.
- **Host tests are necessary, not sufficient.** Run `python ./scripts/run-tests.py --golden`, then
  flash and run the board checks below, exercising the worst case for that candidate.
- **Make limits fail visibly.** Tie a size to what it must hold with a derived constant and a
  `static_assert` where you can, and keep (or add) a counter or log field that shows "capacity
  exceeded" (dropped announces, `lvmax=`, ...), so a too-small value is seen.
- **Update every place that states the number in the same change**: the constant's comment, the
  capacity text in docs/nt4-api.md, [gotchas.md](gotchas.md), and any test that asserts it (grep the
  old value).
- **The freed bytes are heap.** Do not spend them on something else in the same change, and keep a
  margin (profiling images need a little over 1 KiB, see [gotchas.md](gotchas.md)).
- **Be willing to revert.** If the board shows a regression you cannot explain (lower `iters/s`,
  more `XIP misses/s`, dropped announces, ping loss, a visual artifact), revert and write down what
  you saw rather than tuning blindly.

## Checking a change on the board

1. `python ./scripts/run-tests.py --golden` (host tests and the pixel gate), then build and flash.
2. Read the once-per-second `loop:` line (`python ./scripts/udp-log-listen.py --port 6810 --grep "loop:"`):
   `heapmin=` (lowest free C heap, the headroom at runtime), `lvmax=` (LVGL pool peak as % of `LV_MEM_SIZE`),
   `iters/s` and `XIP misses/s` (CPU health). Exercise the worst cases: every built-in page, four selectables with
   open pickers, the camera page, a page full of custom widgets.
3. If the change settles something a later change must keep, add it to the list below.

## What past savings settled

Each line is a rule a later change must keep, with the evidence behind it.

- **RGB565 only.** LVGL draw formats other than RGB565 (and RGB565A8, which a scaled RGB565 image
  needs) are off, ARGB8888 included. No style here sets what would ask for an ARGB8888 layer
  (`opa_layered`, a transform, a blend mode, a bitmap mask, `clip_corner`, a rounded `lv_bar`
  indicator). Unused LVGL widgets, themes and examples are off in `lv_conf.h`.
- **`-O2`, with `-O3` only for the hot files.** `CANARY_OPT_LEVEL` is `-O2`; the JPEG decoder, the
  display driver and LVGL's software-draw blend, fill and mask files stay at `-O3` (`CMakeLists.txt`).
  On the board `-O2` raised the swerve loop rate and cut XIP misses. Moving the JPEG decoder to `-O2`
  too would free about 15 KB but decodes about 11% slower. SRAM-resident code has no cycle-counted
  delays and no inline asm that depends on code generation; every wait loop is bounded by
  `time_us_64()`.
- **One LVGL render buffer.** Every flush is copied into one of the driver's two strip buffers and
  `lv_display_flush_ready()` is called right after the copy ([drivers.md](drivers.md)). Benched in
  all four orientations with no tearing or seam.
- **The LVGL pool is sized for the camera.** The decoder state and the frame buffers come from the
  pool while a camera page is up, and the page picks the largest frame-buffer size that fits. A
  smaller pool leaves only the smaller sizes (`test_nt4_camera_stream` picks the same size on the
  host).
- **No camera warning footer.** A footer or a resized video area never fixed the transition artifact
  on the board, and its hold, repaint and clip cost camera-page loop rate. The warning replaces the
  caption's name instead.
- **Release images drop the UDP log queue.** `CANARY_UDP_LOG` defaults to 0 under `CANARY_RELEASE`,
  so the queue, the boot-trace replay and the drain stub are not in a release image.
- **The XIP cache is the budget.** `systemcore_diag_client.cpp`, `http_poller.cpp` and `http_get.cpp`
  are on the SRAM list: without them the loop's flash footprint outgrew the cache and the loop ran
  far slower. Code layout moved the result more than instruction count did, so measure, do not
  reason from the source.
- **Cold code lives in its own flash-resident file.** Code that the resident loop calls only every
  100 ms, once per page change, or when work is owed sits in an unlisted file, which keeps it off the
  per-pass path. Where a helper would inline into two resident callers, `CANARY_NOINLINE` keeps one
  copy (`co5300::plan_windows()`).

To bench a change, hold the Swerve page, drive it with `scripts/dev/drive-bench-publisher.py`, and
compare `iters/s`, `XIP misses/s`, `lvmax` and `heapmin` before and after.
