# Tests and validation

How the host tests are organized, the golden-image check, and the steps to validate a build on
hardware.

## Unit tests

The NT4 client's protocol logic lives in platform-independent modules under `src/nt4/`, with no
dependency on lwIP, the Pico SDK or TinyUSB:

- MessagePack decoding and encoding
- WebSocket framing (`src/ws_session/ws_frame.c`)
- the HTTP upgrade handshake request
- JSON control-message parsing
- the topic table and subscription management
- the diagnostic logging sink

`src/nt4/networktables_ws.c` is a thin layer on top. It owns only the lwIP raw-TCP glue, the
connect/retry state machine, and the actual sending of the NT4 topics the Board publishes (see
[Topics Canary publishes](../nt4-api.md#topics-canary-publishes)).

The transport is written to survive unusual servers rather than drop into a reconnect loop:

- **Received data** is fed through the 8 KB `s_rx` buffer a piece at a time, processing complete
  frames in between, so no TCP segmentation can overflow it. That loop is the WebSocket session's
  (`src/ws_session/`), shared with the hub client and tested once, in
  `tests/netglue/test_ws_session.c`, against a scripted peer. It covers: upgrade at every
  segmentation, pbuf chains, skipping, 64-bit lengths, ping and pong with `ERR_MEM`, the owed-send
  rule (a refused send is retried after the delay, a hard error closes, the connection ending
  forgets it), close frames, and the 10 s and 90 s timeouts across the clock wrap. The NT4 and hub
  glue tests keep only what each client adds on top (its handlers, its send path, the wiring of
  its poll).
- **A binary frame larger than the buffer** is decoded record by record
  (`nt4_binary_frame_apply_prefix()`), so one oversize record costs only itself. See
  [gotchas.md](gotchas.md#one-bad-nt4-value-costs-only-itself).
- **The FIN bit is parsed.** A fragmented message isn't reassembled, but it's logged once per
  connection instead of being silently mishandled.
- **Transmit sizing:** `NT4_TX_BUF` is derived from `NT4_SUBSCRIBE_PAYLOAD_MAX` +
  `WS_CLIENT_FRAME_OVERHEAD_MAX`, so the largest subscribe always fits its frame.
- **Unknown-id values** are logged only on power-of-two counts. A full topic table (more live topics
  than slots; unannounced topics are evicted) is counted as `X` in the diagnostics string.

The hand-rolled JSON parser in `src/nt4/nt4_announce.c` decodes standard JSON string escapes
(`\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`) rather than copying them raw. This matters:
WPILib's own ntcore server escapes every forward slash in a topic name on the wire
(`"\/FMSInfo\/IsRedAlliance"`). A parser that did not decode that would register the topic under
a name containing literal backslashes, one that never matches the plain
`/FMSInfo/IsRedAlliance` lookup key used everywhere else in the firmware. The binary value-update
path is keyed by numeric topic id rather than name, so this class of bug does not break the NT4
connection or value counters. It only breaks name-based lookups, which is everything shown on the
screen.

That split makes the protocol logic unit-testable on the host instead of only on hardware. The
lwIP glue itself is also tested on the host. `tests/netglue/` compiles each glue source
(`networktables_ws.c`, the hub, hwmon, radio, Wi-Fi AP, package-version, Systemcore-control and
log-fetch clients) against a fake of the lwIP raw API, the Pico SDK time functions and the few
TinyUSB calls the glue makes (`tests/fakes/netglue/`). A scriptable peer fails the test when a
client breaks an lwIP contract.

Not covered that way: `src/main.cpp` and `src/network/usb_netif.cpp` (the main loop and the USB
callbacks) and the camera stream client. The camera's connection policy is the pure
`src/camera/camera_connection.h` (`tests/camera/test_camera_connection.cpp`), and its
core0-to-core1 frame handoff the pure `src/camera/frame_exchange.h`, tested in
`tests/camera/test_frame_exchange.cpp` with a fake lock. The pcb glue around them has no netglue
test because it would need multicore and JPEG fakes.

`tests/` is a separate, standalone CMake project (deliberately *not* a subdirectory of the
top-level `CMakeLists.txt`). Its folders mirror `src/` (`tests/nt4/` covers `src/nt4/`, and so on),
plus `tests/scripts/` for the Python tests, `tests/fakes/` for the host fakes and
`tests/boards/<id>/` for one Board's own tests. It compiles the relevant `src/` sources with the
host's own compiler and runs them against
[Unity](https://github.com/ThrowTheSwitch/Unity), fetched automatically via CMake `FetchContent`
the same way `lvgl` is.

`tests/debug_log/` covers `src/debug_log.c` directly (already compiled into the `nt4_core` test
library, since every `nt4/*` module logs through it): sequence numbering, the registered-clock
timestamp field (via a fake clock, since `debug_log_set_clock()` is how `to_ms_since_boot()` gets
wired in on-device; see [debug-log.md](debug-log.md)), and that all three logging channels carry
it.

`tests/pages/` covers the page parser `src/pages/page_def_json.{h,c}` (the pure, LVGL- and
NT4-client-free part of the [custom pages](../custom-pages.md) feature) against the shared corpus
in `tests/data/pages/`, following the same pure-logic/glue split as `src/nt4/`:

- `test_page_def_json`: one valid or invalid document per file, the invalid ones with the exact
  error path and code in a sibling `.expect`.
- `test_page_def_mutation`: deterministic mutations of every valid document, which must never
  crash or read past the end.
- `test_page_loader`: the stateful `src/pages/page_loader.cpp` (add, identical republish, modify
  on screen, invalid update, 30 Hz republish, removal, grace, reconnect sweep, limits, the status
  text). It uses `tests/pages/fake_nt4_topic_table.cpp`, a `networktables_ws.h` fake that
  delegates to the REAL `nt4_topics.c` table and the REAL refcounted `nt4_subscriptions.c` set
  (its page manager is a stub that counts replace calls).
- `test_custom_page_replacement`: links the same loader with the REAL page manager, Mounted page
  and widgets on a real LVGL display (`canary_pages_drive`). It covers a custom page replaced or
  removed while it is on screen: rebuilt from the new definition, old subscriptions released, the
  rebuild throttle, the reconnect sweep, and a slot freed only after the page manager is off it.

`tests/nt4/test_router.c` covers the topic router. `tests/scripts/test_page_schema.py` checks the
schema against the same corpus and against the C limits, and `test_publish_page.py` the
publisher's offline validation.

Run them with:

```
python ./scripts/run-tests.py
```

or directly:

```
cd tests
cmake --preset host-tests
cmake --build --preset host-tests
ctest --preset host-tests
```

To run the same tests under AddressSanitizer and UndefinedBehaviorSanitizer (Linux or macOS with
GCC or Clang; CI does it on every push with Clang), use `python ./scripts/run-tests.py --sanitize`,
or `cmake --preset host-tests-sanitize` from `tests/`. The option behind it is `CANARY_SANITIZE`
in `tests/CMakeLists.txt`. Unity and LVGL are built without instrumentation; the tests and the
firmware sources they compile are not. LeakSanitizer is on (the Linux default), so a test that
leaks fails.

JPEGDEC (not ours, compiled inside `camera_jpeg.c`) does misaligned loads and shifts by a negative
count, so UBSan's `alignment` and `shift` checks are off for that one file
(`tests/camera/tests.cmake`); every other check stays on there. The lwIP glue tests
(`tests/netglue/`) are ordinary host tests, so they run in that job too, with the fake's plain
`malloc` under ASan.

Run these before flashing after changes to host-tested protocol, scheduling, driver-helper, widget,
camera, page, or NT4 transport code; the focused paths are listed in `CLAUDE.md`.

Every test links to the [docs/internals/behavior.md](behavior.md) behavior(s) it proves with a
`// BEHAVIOR: ID` tag: whole-file for a single-behavior file (`test_camera_connection.cpp`),
per-case for a many-behavior file (`test_camera_pages.cpp`). `scripts/check-behavior-links.py`
audits the tags against docs/internals/behavior.md's Tests column and turns them into CTest
`LABELS`, so `ctest -L <ID>` runs exactly the tests proving a behavior. `run-tests.py` runs the
audit first, so the document and the tests can't drift apart silently. See
[docs/internals/behavior.md's "How tests link to behaviors"](behavior.md).

### When to run the host tests

Run `python ./scripts/run-tests.py` before every pull request. While you work, run it after
touching any of these, which the host tests cover:

- any file in these `src/` folders: `alerts`, `camera/mjpeg_stream`, `camera/camera_jpeg`,
  `camera/camera_connection`, `camera/frame_exchange`, `display_power`, `img`, `input`,
  `log_store`, `nt4`, `orientation`, `pages`, `pkg_version`, `radio`, `robot_contact`, `swerve`,
  `system_menu`, `systemcore_clients`, `systemcore_control`, `systemcore_diag`,
  `systemcore_status`, `widgets`, `wpilib`, `ws_session`;
- in `src/network/`: `http_get*`, `http_response_head*`, `systemcore_session*` and
  `usb_netif.cpp`;
- driver and board helpers: `src/drivers/*/*_ops.h`, `src/drivers/amoled164/*_rotation.h`,
  `src/drivers/common/*.h`, `src/boards/*/*_mappings.h`, `src/boards/*/board_config.h`,
  `src/board/board_info.h` and `src/board/board_display_power.*`;
- single files: `src/nt4_widgets/nt4_swerve_chassis.cpp`, `src/widgets/lv_hold_ring.*`,
  `src/widgets/lv_exit_button.*` and `src/nt4/networktables_ws.c`.

Add `--golden` after anything that changes how a page looks: the pages (including
`src/pages/builtin/*.json`), widgets, the theme, fonts and `tools/lv_preview/*`.

### Adding a test

Each `tests/<dir>/` has a `tests.cmake`, included by `tests/CMakeLists.txt`; one line declares a
test and registers it with CTest under the same name, running in its build directory:

```
canary_add_test(test_thing SOURCES test_thing.cpp ${SRC}/thing/thing.cpp LIBS nt4_core)
```

`SOURCES` paths are relative to that `tests.cmake`. Optional: `LIBS`, `INCLUDES` (searched before
`src/`, which every test has), `DEFINES`, `MSVC_DEFINES`, `MSVC_DISABLE` (warning numbers, e.g.
`4996 4244`), `TIMEOUT` (seconds) and `BENCH` (a runtime benchmark: built, not run by ctest).
Every test gets Unity, the warning level (`/W4`, or `-Wall -Wextra`) and, through `theme_canary`,
LVGL. On MSVC every test also links `tests/cmake/no_os_dialogs.c`, which turns a failed debug
run-time check, an assert, `abort()` or a crash into a message on stderr and a failing exit code,
so a failing test never stops ctest on a dialog box.

The helpers are in `tests/cmake/canary_test.cmake`. The libraries tests share are in
`tests/cmake/libs.cmake`: `nt4_core`, `alerts_core`, `nt4_topics_age_tracking_off`, and the real
page code (`canary_pages` on the fake NT4 transport, `canary_pages_drive` on the real topic table
with a hand-driven clock). Network-glue tests use `glue_add_test` in `tests/netglue/`.
`CANARY_SANITIZE` and `CANARY_WERROR` apply to every target through `tests/CMakeLists.txt`. CTest
labels are not set by hand: `behavior_labels.cmake`, generated from the `// BEHAVIOR:` tags, is
included last (a second one in `tests/netglue/` labels the tests defined there: CTest properties
are directory-scoped).

Two runtime benchmarks are built alongside the tests but aren't registered with ctest; build them
with `--config Release` for meaningful numbers. `bench_page_def_json` measures parsing an 8,000-byte
page document. `bench_nt4_announce` measures the announce-burst parse cost (`nt4_announce_apply_text()`
against the real topic table, 236 ntcore-shaped topics). Both run the real code on the host;
absolute numbers scale by roughly the host/RP2350 clock ratio, so compare before/after on the same
host.

```
cmake --build tests/build --config Release --target bench_nt4_announce
tests/build/Release/bench_nt4_announce
```

## Fuzzing

`tests/fuzz/` holds one libFuzzer harness per parser of bytes from the network, each a single
`LLVMFuzzerTestOneInput()` calling the entry point the unit tests call (no hardware headers):

| Harness | Code under test | Seed corpus |
| --- | --- | --- |
| `fuzz_nt4_ws_frame` | `ws_parse_header()`, `ws_peek_frame_len()`, `ws_unmask()` | a few hand-made frames |
| `fuzz_nt4_binary_frame` | `nt4_binary_frame_apply*()` over `nt4_msgpack.c` and the topic table, one topic of every type announced | one record per wire type |
| `fuzz_nt4_announce` | `nt4_announce_apply_text_len()` | an announce and an unannounce |
| `fuzz_page_def` | `page_def_parse()`, `page_def_check_key()` | every `tests/data/pages/{valid,invalid}/*.json` |
| `fuzz_mjpeg` | `mjpeg_stream_push()` in varied chunk sizes, `camera_jpeg_prevalidate()` | a small multipart stream |
| `fuzz_hub_radio` | the Systemcore hub text and binary frames, and `radio_status_parse()` (first byte picks which) | one of each |
| `fuzz_nt4_stream` | the whole receive path of `networktables_ws.c` and the WebSocket session under it on the fake lwIP (`tests/fakes/netglue`): a valid handshake, then the input delivered in the segment sizes it lists (`[u8 count][u8 sizes...][bytes]`); a contract violation, an unacknowledged byte or a leaked pcb/pbuf aborts | an announce in pieces, a binary frame, both split |

The hand-made seeds are written by `scripts/run-fuzz.py` itself (`seeds()`); only the page corpus is
existing test data. Run them with `python scripts/run-fuzz.py` (Clang only, `--seconds N` per harness,
default 60); CI runs 60 seconds each weekly and on a push to the default branch that touches a parser
(`.github/workflows/fuzz.yml`) and uploads the crash files on a failure. Harnesses build with
`-fsanitize=fuzzer,address,undefined`, so memory errors and undefined behavior count as crashes.

A crash input is a bug in the parser: add it as a regression case to the matching unit test first (the
bytes as a `const uint8_t[]`, or a file under `tests/data/`), see the test fail, then fix the parser.
Keep a harness free of hardware headers and of randomness, and do not add a corpus larger than a few
hundred kilobytes to git.

## Golden-image regression tests

`tools/lv_preview/golden_render.cpp` renders the **real** built-in pages headlessly into a buffer.
It links the real `page_manager.cpp`, `page_registry.cpp` and NT4-bound widgets against the same
host fakes that `test_page_activation_memory` uses (`tests/fakes/`). `scripts/golden-images.py`
compares each picture with a checked-in PNG under `tests/golden/`. The pages come from the registry,
not from a hand-copied scene. A changed widget label, grid cell, provider wiring, theme color or font
therefore changes the picture and fails the check, and a page added to `kBuiltinPages` fails until
its goldens exist.

**What the set holds (AMOLED164 only; `golden-images.py list` prints it).** Every `kBuiltinPages`
page in landscape
(456x280) and portrait (280x456): `Connecting` and its `reconnecting` and `nousb` variants,
`diagnostics`, `FMS`, `Swerve`, `Field`, `Alerts`, `Radio`, `Overview`, `System` and
`SafeAreaCalib`. Also `diagnostics` and `System` at the longest values the providers can produce
(`*_worst_*`), the FMS page with the page-change indicator showing (`fms_indicator_*`), the
discovered-camera page chrome (`camera_*`: caption only, no video), and the custom-page widget scenes
(`selectable_*`, `buttongroup_*`, `hub_*`, `factory*`, `systemmenu_*`, `holdring`, `can_*`, `size_*`
and others). The data is placeholder (value-less) NT4 data.

**Fixed inputs and determinism.** The renderer's inputs are fixed: CPU 20.9%, temperature 45.0 C, a
fixed OS image name, faults `none`, and a ControlWord with enabled and Driver Station attached.
Every other NT4 topic is in its documented "no value yet" state, so the Field map and the swerve
diagram show their placeholder looks. The clock is hand-driven and never the wall clock. No swipe
hint is given (so there is no slide animation), the page indicator is allowed to finish fading, and
the burn-in shift is at rest. A render is byte-identical every time (`golden-images.py determinism`
checks it). LVGL's software renderer and built-in bitmap fonts are integer code, so a render also
matches across compilers.

**Checking.** `python ./scripts/golden-images.py check` prints one line per failing image and exits
1. For each, it writes `<name>.actual.png` and `<name>.diff.png` (differing pixels in magenta over a
dimmed golden, bounding box outlined) to `tools/lv_preview/build/golden-diff/` (git-ignored; upload
it as a CI artifact). A pixel that differs by at most 8 levels (one RGB565 quantization step) is
rounding noise. It is tolerated only while at most 16 pixels in an image differ at all, so isolated
noise passes but a whole widget shifting by one color step does not. Adjust with `--tolerance`,
`--noise-pixels` and `--max-pixels`.

**Accepting an intended change.** When `check` fails after a change you meant to make, open each
`<name>.diff.png` and `.actual.png` and confirm that the magenta regions are exactly what you
changed. Then run `python ./scripts/golden-images.py update` (or `--only <name> ...`), which prints
which goldens were updated, new or removed. Review the new PNGs and commit `tests/golden/` in the
same commit as the change. A failure you did not expect is a regression: fix the code, not the
golden.

`.gitattributes` marks `tests/golden/*.png` binary, so line-ending conversion never touches them.
The check needs Pillow (`scripts/requirements.txt`). CI runs it on Linux ARM64 in every pull request that
touches native code (`ci.yml`); the build adds
`-ffp-contract=off` so AArch64 (which fuses multiply-adds by default) renders like x86-64 and MSVC.

### When the check fails on Linux or macOS

The goldens are made on Windows. CI checks them on Linux with GCC and they pass there, so a failure
on your own Linux or macOS machine is either your change or a difference in your compiler. If it
fails on pages your change cannot affect:

1. Open the `<name>.diff.png` pictures. A few scattered magenta pixels are compiler noise; a moved
   or recolored widget is a real change.
2. For noise, confirm with a looser check, for example
   `python ./scripts/golden-images.py check --max-pixels 50`. Do not run `update` on those pages:
   a golden regenerated on another platform can fail everywhere else.
3. Open the pull request. CI's `Host tests (C/C++ + golden images)` job is the deciding check: if it
   passes, the goldens are fine.

When your change is meant to alter a page, update only that page's goldens
(`python ./scripts/golden-images.py update --only <name> ...`) and review them as above.

## Scripted drive-regression test

`test_scripted_drive` (`tests/drive/`, a normal ctest case, about a quarter of a second) replays a
whole robot drive through the board's **real** NT4 receive path and **real** widgets and asserts
what the dashboard would show. It catches a regression in announce/value decoding, topic storage,
struct decoding (Pose2d, ChassisVelocities, SwerveModuleVelocity[]), generation-gated widget polling
and the poll-rate limiters, timestamps and clock sync, or the ControlWord/FMS handling, with no
hardware and no NT4 server.

- **Real:** `nt4_announce_apply_text_len()` and `nt4_binary_frame_apply()` (the two calls
  `networktables_ws.c` makes per WebSocket frame, plus its clock-sync pong handling), the topic
  table with generations, cached refs and `unannounce` eviction, the refcounted subscription set,
  `page_manager.cpp` + `page_registry.cpp`, `NT4Pose2d`, `NT4ChassisVelocities`, `NT4SwerveChassis`,
  `NT4Field`, the FMS boxes (`NT4BooleanBox`, `NT4ControlWordBoolBox`), the screen policy's
  ControlWord feed, all on a real LVGL display.
- **Fake:** only the lwIP transport (`tests/fakes/fake_nt4_real_table.cpp` serves all of
  `networktables_ws.h` from the real table; subscribes are recorded, not sent) and the clock, which
  the test sets by hand (`tests/fakes/drive_clock/pico/time.h`), so poll limiters see exactly the
  scripted time.
- **The script** is a text timeline, `tests/data/drive_scenario.txt`: one `<time_ms> <verb> <args>`
  event per line (`announce`, `unannounce`, `control ds enabled teleop`, `bool`, `streams`,
  `stream <dur_ms> <hz> drive <x0> <y0> <heading_deg> <speed> [omega]` for a constant-twist drive
  published as `/DriveState/{Pose,Speeds,ModuleStates}` every tick, `frame_order`, `batch`,
  `inject <damaged frame kind>`, `clock_sync`, `page`, `checkpoint <name>`; the full list is in the
  header of `tests/drive/nt4_server_sim.h`). `tests/drive/nt4_server_sim.h` plays the server: it
  encodes the msgpack frames exactly as a WPILib server does and records the truth (every pose and
  module state it sent) for the assertions.
- **The scenario:** connect and announce six topics (ControlWord, IsRedAlliance, Pose, ModuleStates,
  Speeds, a CameraServer `string[]`), clock sync, disabled at rest on the FMS page, enable teleop,
  switch to Swerve, a 2 s straight line at 2 m/s, a hiccup of damaged and unknown frames, a 90
  degree arc at 50 Hz (records reordered mid-way), the Pose topic unannounced, a late frame for its
  old id, and re-announced under a new id, the Field page, back to FMS, e-stop, the alliance flips,
  disabled.
- **The cases** (`test_scripted_drive.cpp`) run in timeline order and share one replay; each runs to
  a `checkpoint` and asserts the table, the Pose/Speeds widget text, the swerve diagram's layout cache
  (read by including `nt4_swerve_chassis.cpp`, like the geometry test), the FMS LEDs' colors, the
  Field widget's pose and pixel placement, the subscription set, the parser counters, and the update
  cadence (Pose widget at most every 200 ms, diagram at most every 33 ms, while the robot publishes
  every 20 ms). They are tagged DRIVE-001..007 in [docs/internals/behavior.md](behavior.md).

To extend it: add events to the script (a new `checkpoint` where you want to look), then a case that
calls `run_to("name")` and asserts. A new verb goes in `Server::run_event()` in `nt4_server_sim.h`.
Keep the cases in timeline order; a checkpoint is reached once per process. Golden-image checkpoints
(rendering the Swerve and Field pages mid-drive) are not part of it: the golden renderer links
the fake with no values on purpose, and the pixels of those pages are covered by the golden set and
`test_lv_field`.

## Behavioral (user-workflow) tests

`test_user_flows` (`tests/behavior/`, a normal ctest entry, about a second) runs multi-step user
workflows on a simulated board: swiping between pages and tiers, tapping the Alert Count widget to
land on the Alerts page, long-pressing to open the System menu, going to Diagnostics and back, the
robot changing pages under a swipe, the link dropping and returning. They sit above the unit tests:
each piece (gesture classification, page navigation, the menu state machine, the widgets) has its
own, and these prove the pieces are still wired into one product. They are tagged FLOW-001..009 in
[docs/internals/behavior.md](behavior.md).

- **What is real.** A finger (`sim::swipe()`, `sim::tap()`, `sim::press_and_hold()`) moves a
  simulated FT3168 register file behind the **real** touch driver (`ft3168_touch.cpp`: its LVGL
  pointer indev, gesture tracker and NACK tolerance), whose gestures go into the **real**
  `gesture_router_dispatch()` (`src/input/gesture_router.cpp`, the same function `src/main.cpp`'s main
  loop calls: swipe navigation, long press, modal suppression, the menu and diagnostics back-out).
  Behind it are the real System menu, page manager, built-in pages and widgets on a real LVGL
  display, the page loader, camera discovery, the NT4 announce/frame decoders and the topic table.
  Only the panel, the lwIP transport (`fake_nt4_real_table.cpp`), the Systemcore control client and
  the I2C bus are fake.
- **Time.** There is no wall clock. The only clock is `g_drive_clock_us`, which moves only inside
  `sim::run_ms()` (one millisecond per main-loop iteration, running `src/app_loop_ui.cpp`'s shared
  slice), so the LVGL tick, every poll-rate limiter, the touch tracker and the slide-in animation
  all see the same simulated time. A test is deterministic, takes no real time however long it
  pretends to wait, and a slow CI machine cannot stretch a 700 ms long press. Cases never sleep:
  they wait with a bounded `sim::run_until()` on something the user can see ("the page is
  Field"). Only a time that is itself a product requirement is asserted exactly (the menu opens at
  the 700 ms mark). It cannot show real-hardware timing (how long a main-loop iteration really
  takes, I2C jitter, a frame's render cost); those stay manual or in the profiling tools.
- **Cases.** Each is `FLOW_CASE(flow_what_the_user_does) { ... }` in `test_user_flows.cpp` and runs
  in its own process (the page manager and menu keep file-scope state, as in the firmware); the one
  CTest entry runs them through `tests/behavior/run_cases.cmake`. `test_user_flows --list` lists
  them, `test_user_flows <case>` runs one. Besides state, page changes are checked on the rendered
  framebuffer (`sim::screen_hash()`): a swipe must change what the panel shows, a revisited page
  must look the same, a swipe that goes nowhere must redraw nothing, and closing the System menu
  must restore the page exactly. Exact appearance stays the golden images' job.
- **Keep it in step.** There is nothing to keep in step: `sim::loop_iteration()`
  (`tests/behavior/sim_board.cpp`) drives `app_loop_ui_step()` (`src/app_loop_ui.cpp`), the same
  order-critical slice `src/main.cpp`'s loop calls, so the order is single-sourced code and a new
  step added there runs in the tests too. Anything new that decides what a gesture does belongs in
  `gesture_router.cpp`, so the firmware and the tests take the same route.

## Board abstraction guards

Two host-side profiles live under `tests/fakes/boards/` (not `src/boards/`, so no script or workflow ever
treats them as a board): `null_board/` and `compact_board/`. Each is a `board_config.h` (a
`BoardInfo`, see `src/board/board_info.h`); `null_board/` also has `board_null.cpp`.

- **`test_null_board_interface`** builds `board_null.cpp`, which implements every `canary_board_*`
  function of `src/board/board.h` with trivial behavior, and takes the address of each one with its
  declared signature. A function added to `board.h` without a line in `board_null.cpp` stops the host
  build linking: that is the cue that every real board needs it too. `tests/behavior/sim_board.cpp`
  is built on the same file and replaces only the touch and orientation readouts
  (`CANARY_NULL_BOARD_SKIP_TOUCH`, `CANARY_NULL_BOARD_SKIP_ORIENTATION`).
- **`test_board_info`** checks every board's and both profiles' `BoardInfo` for self-consistency.
- **The compact profile** (320x172, rectangular, no touch, no blit: a 1.47-inch panel's geometry) keeps
  the compact layouts (`lv_selectable::kCompactBelowPx`, `lv_polled_key_value::kMinCompactWrapPx`)
  under test. `test_page_activation_memory_compact` is `test_page_activation_memory.cpp` built
  against it (`canary_pages_compact`, `CANARY_TEST_COMPACT_PROFILE`): every built-in page activates
  and deactivates, subscriptions balance, the burn-in shift stays inside the safe area at every step,
  swipes settle. It stops after the last case that is about the pages rather than the shipped panel's
  pixels, and ignores by name the cases a compact page fails today (`COMPACT_*_LANDED` flags at the
  top of that file; flip one to 1 to see the failure, ROADMAP.md says what each needs). No goldens for it: assertions only.
  `test_camera_layout_compact` runs the camera layout cases on it, and
  `test_nt4_camera_stream_unsupported` covers the no-blit camera widget (the "not supported"
  caption, no buffers, no stream).
- A target is built against a profile with `PROFILE <dir>` on `canary_add_test` /
  `canary_add_library` (its `board_config.h` is found before the default board's); the default for
  everything else is `CANARY_HOST_BOARD` (`amoled164`).

- **`tests/scripts/test_board_leaks.py`** fails when a board or chip name (`amoled`, `lcd147`,
  `co5300`, `ft3168`, `qmi8658`, `st7789`, `waveshare`) appears in code under `src/` (not
  `src/drivers/`), `lv_conf.h`, the CMake files, `ld/`, `tools/` or `scripts/`, with file and line.
  Files whose job is to know boards (the board-aware scripts, the amoled164 touch tracing in
  `src/board/`) are in `ALLOWED_FILES` in the test, each with its reason. In comments it is a ratchet:
  `board_leak_comment_baseline.txt` holds the count per file, and a count that rises or a file that
  is not listed fails. Say "the panel" or "the OLED"; after lowering a count run
  `python tests/scripts/test_board_leaks.py --write-baseline`. `src/boards/`, `src/drivers/`, `tests/`,
  `site/`, the docs and the changelog are not scanned.

## CI

Four workflows (`.github/workflows/`); none touches hardware, and none uses a self-hosted runner.

| Workflow | When | What |
| --- | --- | --- |
| `ci.yml` | every pull request, every push to `master` | the checks below |
| `extended.yml` | every Monday, on demand (Actions > Extended checks > Run workflow), or label a pull request `ci:extended` | the sanitizers on every native change, the experimental boards |
| `fuzz.yml` | every Monday, on demand, on a push to `master` that touches a network parser | libFuzzer on the parsers, 60 s per harness |
| `release.yml` | a `v*` tag, or on demand (a dry run) | the signed release; see [releasing.md](../releasing.md) |

**What a pull request pays for.** `scripts/ci-changes.py` reads the changed files and tells `ci.yml` which
expensive jobs are needed, so work the change cannot affect is skipped (the path lists are at the top of the
script, tested by `tests/scripts/test_ci_changes.py`; when in doubt, or for a change to CI itself, everything runs):

| Job | Runs when | Notes |
| --- | --- | --- |
| `Format and lint` | always | seconds: clang-format, ruff, LF endings |
| `Python tests` | always | `run-tests.py --python-only`: every `tests/scripts/test_*.py` and the behavior-linkage audit. They also guard the docs (links, glossary, ADR index), so a docs-only change gets them and nothing more |
| `Host tests (C/C++ + golden images)` | native code, tests, build scripts or tooling changed | GCC, `--werror`, ctest and the golden gate |
| `Host tests (ASan + UBSan, Clang)` | on a pull request: network-facing code (parsers, clients, log store), the host tests (`tests/`, except the Python ones and the goldens) or the build configuration (`CMakeLists.txt`, `cmake/`, `lv_conf.h`, `versions.env`) changed; on master: any native change | `run-tests.py --sanitize` |
| `Site (typecheck + tests)` | the site, docs, examples, page code or packaging changed | typecheck, node tests, Systemcore package, Playwright |
| `Firmware (<board>, development)` and `(<board>, release)` | the firmware can differ (not tests, docs, the site, `tools/`) | per `supported` board: build, then the main-SRAM headroom floor. A pull request builds the development leg only; a push to `master` or a manual run builds both, and the release leg also runs the leftover-log-text check |
| `CI passed` | always | fails if any job failed or was cancelled; a skipped job passes |

**Why it is cheap.**

- Every job but the site's is on `ubuntu-24.04-arm`, GitHub's cheapest billed runner (Linux 2-core
  Arm64; check the current rates on GitHub's Actions pricing page). The site job runs on
  `ubuntu-24.04` because it builds the page builder in the emscripten image, which has no arm64
  build. Nothing runs on the Windows and macOS runners (about two and ten times the price): CI
  builds on Linux only, MSVC and AppleClang are not checked there, and a developer on that
  platform finds a Windows or macOS regression. `tests/scripts/test_workflows.py` fails if a
  workflow uses a runner outside its allowed set. The goldens render the same under GCC as under
  MSVC (tolerance in `golden-images.py`), which is why Linux is the per-PR gate.
- ccache (`.github/actions/setup-ccache`) makes a rebuild compile only what changed. These are
  cached the same way: the Arm toolchain, Pico SDK and picotool (`.github/actions/fetch-toolchain`,
  keyed by `versions.env` and the architecture); the page builder's WebAssembly module (keyed by
  the hash of what it is built from, so a docs or site change skips the Docker pull and the
  emscripten build); and the Playwright browser. Caches are written by `master` only and read by
  pull requests (a pull request's own cache would be unreadable by other branches and would
  crowd the 10 GB limit). The first run after a cache key changes is slow.
- The development and release firmware cannot share a compiler cache. The release build adds
  `-DCANARY_RELEASE=1`, `-DPICO_NO_BINARY_INFO=1` and `-ffile-prefix-map=` options (one of them
  names the build directory), so almost no compile has the same arguments or preprocessed text in
  both. Ignoring the path-map option would let a development object with absolute paths into the
  release image. Per flavor the cache is worth a lot, so a pull request builds only the
  development firmware, restoring the cache `master`'s development leg saved, and a push to
  `master` builds both.
- A new push to a pull request cancels its earlier run; a run on `master` always completes.
- A failing job uploads its log, and the pixel gate its diff images, for 7 days.
- `Format and lint` and `release.yml` install the formatter and linter from `scripts/requirements-dev.txt`, so the
  CI versions cannot drift from the ones `format.py` requires.

**The `CI passed` job.** Adding, renaming or splitting a job in
`ci.yml` changes nothing there (a test fails if that job stops waiting for another job). Do not require anything in
`extended.yml`. Pull requests from forks run the same jobs with a read-only token and no secrets (`pull_request`,
never `pull_request_target`).

**Reproducing a job.** Every step is a script from `scripts/`: `python scripts/format.py --check`,
`python scripts/run-tests.py --python-only`, `python scripts/run-tests.py --skip-python --golden --werror`,
`python scripts/run-tests.py --sanitize`, `python scripts/build.py --werror` (`--release`),
`python scripts/report-memory.py --board-floor`. `python scripts/ci-changes.py --base origin/master` prints what
CI would run for your branch.

**Before a release**, run the extended checks on the commit to be tagged ([releasing.md](../releasing.md)).

## Validation requirements

The project is not considered correct until all of the following are true.

### Required build validation

- The project configures cleanly with CMake.
- The project compiles without errors or fatal warnings.
- The generated binary is present in the build output directory.
- The firmware is flashable from BOOTSEL without manual SDK path edits.

### Required USB Ethernet validation

- The RP2350 enumerates as a network adapter on the host over USB.
- The host OS identifies the Board as an Ethernet-like interface rather than a serial port or unknown USB device.
- The host receives an IPv4 address on the network candidate that applies: a generic dev host
  gets an address in the Board's own `/29` (in 172.28.0.0/15) from the Board's DHCP server; a Systemcore takes `172.27.0.1` itself when the
  Board lands on its `usb0` name (`src/network/network_candidates.h`).
- The board can respond to traffic and maintain a valid link state while USB remains connected.

### Required NetworkTables validation

- The board reaches `Connected` in the `NT4 Status` display field (on the `diagnostics` page,
  reached from the System menu while the `Connecting` splash is up) against a running NT4 server.
- The `FMS` page's fields (`IsRedAlliance`, `ControlWord`-derived flags) update live on the display when
  published by the server. The Board shows `Pre-Match` first once connected, unless
  an `ActivePage` topic names another page.
- On a dropped connection, the board switches to the `Connecting` splash (reading `Reconnecting`),
  retries automatically, and recovers once the server or network path is restored.

### Required rendering validation

- `python ./scripts/golden-images.py check` passes (or the diff has been reviewed and accepted with
  `update`; see [Golden-image regression tests](#golden-image-regression-tests)) after any change to
  a page, widget or the theme.

## Test steps

Build, remote BOOTSEL and flashing are in [developing.md](../developing.md#build-test-flash)
(`python ./scripts/build.py`, `trigger-bootsel.py --host <ip>`, `flash-bootsel.py`). After flashing,
the board should enumerate as a USB network adapter instead of staying in mass-storage BOOTSEL
mode.

### Validate against a dev host

On Windows:

```
Get-NetAdapter | Format-Table Name, InterfaceDescription, Status, MacAddress
Get-NetIPConfiguration
ping <board-address>
```

`<board-address>` is the one on the Board's `diagnostics` page (`ID / USB IP`). Expected result: an
adapter named **"Remote NDIS based Internet Sharing Device"** appears with
`Status: Up`, gets an address in 172.28.0.0/15 via the board's onboard DHCP server, and responds to
ping. If it instead shows a warning icon in Device Manager with Code 28 ("The drivers for this
device are not installed"), see [gotchas.md](gotchas.md#usb-config-order).
`scripts/validate-usb-ethernet.py` and `scripts/host-check.py` automate these same checks.

The board has no HTTP server (only the NT4 WebSocket client, the onboard DHCP server and a DNS
server), so nothing listens on port 80 to `curl` against.

### Validate against Systemcore

- Plug the Board into a Systemcore USB-A port (before or after powering it on; both work).
- After boot, the screen shows the `Connecting` splash with the candidate being tried highlighted;
  once a Robot program publishing NetworkTables is running, it switches to `Pre-Match` by itself.
  A long press while still connecting opens the System menu, and its Diagnostics row shows the
  `diagnostics` page (`ID / USB IP`, `Network <candidate> locked`, `NT4 Status`).
- The candidate depends on what the Systemcore names the adapter: `systemcore-usb0` or
  `systemcore-usb1` when it stays `usb0` or `usb1`, otherwise `dev-host-dhcp` (the Board's own
  subnet). All work, and with several Boards it can differ from boot to boot; the
  `systemcore-remote` skill (`.claude/skills/systemcore-remote/SKILL.md`) explains how to tell.
- The `FMS` page's fields should update live as they change on the server.
