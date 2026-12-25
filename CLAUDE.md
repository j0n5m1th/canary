# CLAUDE.md

## Project

Canary is RP2350 firmware (Pico SDK + TinyUSB + lwIP + LVGL): presents as a USB Ethernet adapter, connects to a NetworkTables 4 server (robot / WPILib sim / FRC Systemcore), renders live telemetry on an onboard display as switchable pages.

Read the relevant doc before working in an area; don't rediscover it from source.

| Doc | Contents |
| --- | --- |
| [docs/README.md](docs/README.md) | The docs map by reader, and the rules for writing a doc (structure, one home per fact). |
| [docs/architecture.md](docs/architecture.md) | How the firmware is put together, with a file-level map at the end (hand-maintained, can lag; `Glob`/`Grep` before concluding something is missing). Detail: [docs/internals/](docs/internals/) `pages.md`, `widgets.md`, `drivers.md`, `debug-log.md`, `saved-logs.md`. |
| [docs/developing.md](docs/developing.md) | Setup, build, test, flash, add a page, add a widget kind, debugging, pull-request checklist. |
| [docker/README.md](docker/README.md) | Building and testing in a container: `docker compose` services for the firmware, release image, host tests and site, what a container cannot do (flash over USB). |
| [CONTEXT.md](CONTEXT.md), [docs/adr/](docs/adr/) | The domain glossary (Board, Page, Swipe tier, Widget kind, Provider, Exchange, Wanted, Subscription, Saved log, ...) and the architecture decision records: choices a design review should not re-propose. Read both before proposing a refactor. |
| [README.md](README.md) | Landing page for people: what Canary is, quick start, where the docs are. |
| [docs/user-guide.md](docs/user-guide.md) | What the screen, gestures, pages and System menu do, and troubleshooting; the glossary. |
| [docs/internals/adding-a-board.md](docs/internals/adding-a-board.md) | Adding a board: the ordered checklist, from `src/boards/_template/` to hardware bring-up. |
| [docs/internals/gotchas.md](docs/internals/gotchas.md) | Full rationale for each rule under "Things that bite" below. |
| [docs/internals/scripts-reference.md](docs/internals/scripts-reference.md) | Per-script usage and options for everything in `scripts/`. |
| [docs/custom-pages.md](docs/custom-pages.md) | Tutorial: a first custom page, robot-code recipes (Java, C++, Python), choosing widgets and sizes. |
| [docs/nt4-api.md](docs/nt4-api.md) | Wire-level reference: topics, the custom-page schema, widget kinds, limits, development-only controls (remote BOOTSEL, saved-log triggers). |
| [examples/pages/](examples/pages/README.md) | Complete example pages. |
| [ROADMAP.md](ROADMAP.md) | Open work and items not yet verified on hardware. |
| [docs/releasing.md](docs/releasing.md) | Release procedure. |
| [site/README.md](site/README.md), [docs/architecture.md](docs/architecture.md#builds-releases-and-the-web-site) | The web site (`site/`: the WebUSB flasher and the page builder) and its WASM engine (`tools/pagebuilder/`). |
| [tools/promo/README.md](tools/promo/README.md) | The promo video (`python tools/promo/promo.py build`). |
| [docs/internals/what-gets-polled.md](docs/internals/what-gets-polled.md) | How a widget read becomes traffic to the Systemcore (hub demand groups, the HTTP poller, the Robot-contact lock), and where each piece is tested. |
| [docs/internals/](docs/internals/) | `behavior.md` (row IDs tests cite), `testing.md`, `memory.md`, `style-guide.md`, `gesture-tuning.md`. |
| [CONTRIBUTING.md](CONTRIBUTING.md), [SECURITY.md](SECURITY.md) | Contribution rules and the security model for people. |

Skills encode common workflows; use them: `canary-format`, `canary-scripts`, `canary-custom-pages`, `nt4-client`, `systemcore-remote`, `canary-hang-forensics`, `canary-release`, `canary-promo`.

## Commands

| Task | Command |
| --- | --- |
| Build | `python ./scripts/build.py` (default board; `--clean`; `--board lcd147` for the Reference board, in its own build-lcd147 directory; `--board all` for every board) |
| Build the distributed firmware | `python ./scripts/build.py --release` (own `build-release/`, UF2s in `dist/release/`; signed release: `python scripts/release.py build`, see docs/releasing.md) |
| One-time dev setup / what is missing | `python scripts/setup-dev.py` / `python scripts/setup-dev.py --doctor` |
| Format / lint (run before committing) | `python ./scripts/format.py` (`--check` only reports) |
| Run all host tests | `python ./scripts/run-tests.py` (`--clean`, `--golden`) |
| Run one test | `ctest --test-dir tests/build -C Debug -R <test_file_stem>` |
| Host tests under ASan + UBSan / fuzz the network parsers | `python ./scripts/run-tests.py --sanitize` / `python ./scripts/run-fuzz.py` (Linux/macOS: GCC or Clang for the sanitizers, Clang for fuzzing; CI runs both, see docs/internals/testing.md) |
| Golden-image check / accept | `python ./scripts/golden-images.py check` / `update [--only <name>]` |
| Headless UI preview | `python ./scripts/render-preview.py` → `tools/lv_preview/build/preview.bmp` |
| Widget contact sheet | `python ./scripts/widget-sizes.py <kind...>` (`--all`) |
| SRAM usage / map | `python ./scripts/report-memory.py` (`--board <id>`, `--build-dir build-release`), `python ./scripts/memory-map.py` |
| Flash (BOOTSEL) / remote BOOTSEL | `python ./scripts/flash-bootsel.py` / `python ./scripts/trigger-bootsel.py --host <ip>` |
| NT4 client / publish page | `python ./scripts/nt4-client.py --host <ip> {list,get,set,watch}` / `python ./scripts/publish-page.py --host <ip> page.json --activate` (`--check` offline) |
| Regenerate built-in pages | `python ./scripts/gen-builtin-pages.py` (from `src/pages/builtin/*.json`) |
| Page builder WASM / e2e | `python ./scripts/build-pagebuilder-wasm.py` / `cd site && npm run test:e2e` |
| Live debug log | `python ./scripts/udp-log-listen.py --port 6810` |
| Fast syntax check | `python scripts/syntax-check.py` (needs `build/compile_commands.json` from one build) |

Everything else (release checks, release-image check, profiling, other options): [docs/internals/scripts-reference.md](docs/internals/scripts-reference.md). Layout: contributor scripts at the top of `scripts/` ([scripts/README.md](scripts/README.md)), bench and profiling tools in `scripts/dev/`, Systemcore-over-SSH tools in `scripts/systemcore/`.

Style is `.clang-format` / `ruff.toml` (2-space and 100 columns for C/C++, 120 columns for Python, LF); the pre-commit hook and CI run `format.py --check`.

**Run the test suite** after touching `src/{identity,swerve,camera/mjpeg_stream,camera/camera_jpeg,camera/camera_connection,camera/frame_exchange,nt4,canary_nt4,wpilib,alerts,systemcore_diag,systemcore_status,systemcore_clients,orientation,input,pages,widgets,img,radio,pkg_version,system_menu,systemcore_control,display_power,robot_contact,log_store,ws_session}/*`, `src/network/{http_get,http_response_head,systemcore_session}*`, `src/drivers/*/*_ops.h`, `src/drivers/amoled164/*_rotation.h`, `src/drivers/common/*.h`, `src/boards/*/*_mappings.h`, `src/boards/*/board_config.h`, `src/board/board_info.h`, `src/board/board_display_power.*`, `src/nt4_widgets/nt4_swerve_chassis.cpp`, `src/widgets/lv_{hold_ring,exit_button}.*`, `src/network/usb_netif.cpp`, or `src/nt4/networktables_ws.c`. **Also run `--golden`** after anything that changes how a page looks (pages incl. `builtin/*.json`, widgets, theme, fonts, `tools/lv_preview/*`).

## Architecture

- **One directory per Board, one source tree, one Board per build** ([ADR 0005](docs/adr/0005-one-board-per-build-behind-one-interface.md)): `src/boards/<id>/` holds `board.cmake`, `board_config.h` (the constexpr `BoardInfo`), the `canary_board_*` implementation, `text_excludes.incl` and `boot_trace_files.txt`. `-DCANARY_BOARD=<id>` or `build.py --board <id>` picks it (default in `src/boards/default_board.txt`: `amoled164`, the only supported Board; `lcd147` is a Reference board, built by CI only, no goldens; `src/boards/_template/` is never built). Each Board builds in its own directory (`build/` for the default, `build-<id>/` for others). Hardware is reached only via `src/board/board.h`, and shared code asks `canary_board_info()` instead of testing a Board or hardcoding a size. **Board and chip names appear only in `src/boards/` and `src/drivers/`** (`tests/scripts/test_board_leaks.py`). Test fakes live in `tests/fakes/boards/`, one Board's own tests in `tests/boards/<id>/`. Adding a Board: [docs/internals/adding-a-board.md](docs/internals/adding-a-board.md).
- **Stateless: no persisted settings, ever** ([ADR 0003](docs/adr/0003-the-board-is-stateless.md)). Configuration arrives over NT4 from the Robot program; do not add a stored setting. The one exception is the Log store: written only by `src/log_store/` through its single flash entry point (a test fails if any other source calls `flash_range_*`), and a MicroSD card takes over all log storage when present. See [docs/internals/saved-logs.md](docs/internals/saved-logs.md).
- **NT4 layers**: `src/ws_session` and `src/nt4` are a general client; put topic names and rules specific to Canary in `src/canary_nt4` (`test_module_boundaries.py` lists the files not yet separated).
- **Network clients** (`src/nt4`, `alerts`, `systemcore_diag`, `radio`, `pkg_version`, `systemcore_control`, `log_store`) keep portable protocol/parse/schedule logic (host-tested) apart from lwIP glue. The glue (`networktables_ws.c`, `nt4_publishers.c` and `src/canary_nt4/nt4_canary_publishers.c`, the `*_client.cpp` files, `log_fetch.cpp`, `log_triggers.cpp`) is tested against a fake lwIP in `tests/netglue/`: a fix there needs a glue test that fails before it and passes after. The rest of `src/main.cpp` (boot, USB/lwIP service, the client polls outside `src/app_loop_ui.cpp`) has no host tests; the camera stream's two-core frame handoff (`src/camera/frame_exchange.h`) is host-tested, its connection policy (`src/camera/camera_connection.h`) too; its lwIP pcb glue is not; `src/network/usb_netif.cpp` is covered in `tests/netglue/` against a fake lwIP and a fake TinyUSB.
- **Pages**: `page_manager.cpp` runs one page at a time. Built-ins are JSON in `src/pages/builtin/*.json`, generated into `page_registry.cpp` (never edit it; run `gen-builtin-pages.py`; goldens are the gate). `Connecting` splash shows at boot and after every NT4 disconnect; `diagnostics` is hidden, reached from the System menu (long press). Robots publish custom pages over NT4 as strict JSON (`/Canary/Pages/<key>`, or `/Canary/Devices/<id>/Pages/<key>` for one board; see docs/nt4-api.md, `docs/nt4-pages.schema.json`), parsed by `page_def_json.c`, wired by `page_loader.cpp`; status on `/Canary/Devices/<id>/Status/Pages`. Swipe tiers: built-in, custom (by `order`), cameras.
- **Widgets**: `src/widgets/` plain LVGL (host-testable); `src/nt4_widgets/` NT4-bound wrappers. A new widget kind is one line in `src/pages/widget_types.def` plus a `create_<enumerator>()` function in `widget_factory.cpp` (flash; a line without one does not compile); the poll and destroy tables are generated from the list (`widget_thunks.h`), the poll one lives in the SRAM-resident `page_manager.cpp` and its poll column must stay in RAM (`CANARY_IN_RAM`). Any other `switch` over `WidgetType` has no `default:` (a miss fails the firmware and host builds: `-Werror=switch`, `/we4062`).
- **Drivers** (`src/drivers/`): one per chip; pure logic in header-only helpers for host tests.
- **Debug log** (`src/debug_log.*`, compiled out of release images): `debug_log_linef()` is blocking (UART + UDP + NT4), low-frequency only; `debug_log_trace_linef()` is UDP-queue only, for anything frequent.

## Things that bite here

One-line rules; the reasoning and numbers for each are in [docs/internals/gotchas.md](docs/internals/gotchas.md) (same order).

- **USB config order** (`usb_descriptors.c`): RNDIS must be configuration #1 or Windows shows Code 28 (Linux is unaffected).
- **Never name a C++ function `board_init()`** (TinyUSB's extern "C" one silently wins); use the `canary_board_` prefix.
- **Every published NT4 value needs a clock-synced timestamp** (`nt4_clock_sync_to_server_time()`), never `0`.
- **Only a lone board publishes a common `/Canary/` topic** (`src/canary_nt4/nt4_solo.c` decides; several share one server): everything else it publishes goes under `device_topic()` (`src/identity/`); a new input gets a common and a device name, the board's own overriding.
- **`NT4_TOPIC_TYPE_MAX` must fit `"struct:<TypeName>"`** or the announce parse silently fails.
- **NT4 subscriptions are refcounted** (23 slots): balance every *granted* `nt4_subscribe()` with one `nt4_unsubscribe()`; never release a rejected one; the page holds every widget's subscriptions (`widget_factory_topics()` is the rule, widgets hold none); permanent ones use `nt4_subscribe_permanent()`; never route per-page changes through the permanent set.
- **One bad NT4 value costs only itself**: records are sized with `nt4_msgpack_skip()`, `NT4_RX_BUF` (8 KB) holds one record, not one message; pointers into `s_rx` are valid only during the call.
- **`tud_network_recv_cb()` returns `true` only for a frame it actually queued**, or USB receive dies permanently.
- **Never use `i2c_*_blocking()`**: use `i2c_*_timeout_us()`. A single FT3168 NACK is normal.
- **Outgoing frames go through `s_transmit_frames`** in `src/network/usb_netif.cpp`, never straight to `tud_network_xmit()`.
- **TCP port 1740 on the Systemcore is the Driver Station's, with ONE slot: never poll or probe it.** Every connection replaces the Driver Station's; alerts come from the hub's `/Netcomm/Alerts/` topics (`alerts_hub`), and only the System menu's confirmed restart/reboot connects, and not while a DS is attached.
- **CO5300 drops the first column of a window crossing column 256**: every window goes through `co5300::plan_windows()` (both `flush()` and the camera `blit()`).
- **LVGL draw callbacks run once per render strip**: queue only draws intersecting `_clip_area`; compute geometry once per redraw.
- **Hot code runs from SRAM** per object file in `ld/default_text_excludes.incl.in` plus the board's `src/boards/<id>/text_excludes.incl`; the rest runs from flash via a 16 KB XIP cache. Profile (`CANARY_PC_SAMPLE`, `scripts/dev/pc-profile.py`) before adding to the list.
- **SRAM is nearly full** (`python scripts/report-memory.py` prints the headroom; `--build-dir build-release` for the release build; the lessons from past savings work are in [docs/internals/memory.md](docs/internals/memory.md)): every byte added to an SRAM-resident object costs it. Put cold code in its own, unlisted translation unit; check `report-memory.py`.
- **A page is never touch-scrolled; its container's `translate` is set only in `page_apply_pixel_shift()`** (burn-in shift + swipe offset).
- **Dimming/off rules live only in `src/display_power/display_power_policy.h`** (timings in `display_power_config.h`; the motion detector's thresholds in `src/drivers/common/imu_motion.h`); runtime panel commands must take the bus via `acquire_bus()`.
- **LVGL display rotation turns the picture counterclockwise**; verify any rotation-dependent sign against a real `lv_display_t`.
- **Field map asset is pre-converted to the page's exact draw size** (and three pre-turned copies); resizing the page means regenerating (`convert-field-image.py`); `test_page_activation_memory` fails if stale.
- **A widget `poll()` runs ~30k times/s**: gate reads on `nt4_value_generation_ref()`; use `nt4_is_connected()`, not `strcmp(nt4_status(), ...)`.
- **Core1 runs the camera decoder**: nothing it calls may use lwIP, `debug_log_*` or LVGL beyond pure helpers; panel writes take the driver's cross-core bus lock; every flash write goes through the log store's `flash_safe_execute()` entry point.
- **`CANARY_SYS_CLK_KHZ` changes clk_sys for everything**: don't hardcode 150 MHz in PIO dividers or cycle delays.
- **Release builds (`CANARY_RELEASE`) don't evaluate log arguments**: no side effects in them; code that formats a log line first starts with `if (CANARY_RELEASE) return;`; use `debug_log_uart_printf()`, not bare `printf("[...")`. `check-release-image.py` fails the build on leaked log text.
- **`debug_log_linef()` is ~8 ms/line**: never per item in a hot path (use the trace variant).
- **Golden images (`tests/golden/*.png`) gate every built-in page**: a visual change updates them in the same commit (`golden-images.py update`, review the diff PNGs); never hand-edit; Windows-made, so loosen tolerance rather than regenerate on Linux.
- **`test_user_flows`** is the test that moves when swipe/tap/long-press/System menu changes; gesture handling lives in `src/input/gesture_router.cpp`; the order-critical main-loop slice is shared, not mirrored: `sim::loop_iteration()` drives `app_loop_ui_step()` (`src/app_loop_ui.cpp`), the same function the main loop calls, and `tests/scripts/test_sim_loop_order.py` enforces the wiring.
- **`test_scripted_drive`** replays `tests/data/drive_scenario.txt` through the real NT4 decode and widgets; extend the timeline rather than loosening assertions; cases run in timeline order.
- **Widgets attach shared theme styles, never copy a theme color onto an object**; `lv_theme_canary::apply_accent()` is the whole accent change; `test_theme_usage.py` enforces it.
- **The C heap and reported SRAM headroom are one pool**: allocate large per-widget objects from LVGL's pool (`LVPoolAllocated`); watch `heapmin=`/`lvmax=` on the `loop:` log line.
- **Never flash a profiling image with under ~1.1 KB headroom** (`report-memory.py --build-dir <dir>`); it may not enumerate and needs a physical BOOTSEL press.
