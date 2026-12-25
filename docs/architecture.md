# Architecture

How the Canary firmware is put together: what each part does, where it lives, and which document
has the detail. Read this before changing the firmware. To build and test it, read
[developing.md](developing.md).

Canary is firmware for a small touch-screen board built on the RP2350 microcontroller. The board
plugs into a robot controller (or a computer running the WPILib simulator) with one USB cable. It
looks like a USB network adapter, connects to the controller's NetworkTables server, and draws live
robot values on its screen as a set of pages you swipe between.

Terms used below:

- **NT4**: NetworkTables 4, the protocol FRC robot programs use to share named values (topics) over
  the network. The robot is the server. The board is a client.
- **Systemcore**: the FRC robot controller that replaces the roboRIO. It runs the NT4 server.
- **BOOTSEL**: the RP2350's built-in firmware-loading mode. The board shows up as a USB drive and
  accepts a `.uf2` firmware file.
- **lwIP**: a small TCP/IP network stack. **TinyUSB**: a USB device stack. **LVGL**: a graphics
  library that draws the screen. All three are third-party code (see
  [Third-party code](#third-party-code)).
- **RNDIS** and **CDC-ECM**: the two USB network-adapter protocols the board offers. Windows
  understands RNDIS. Linux and macOS understand CDC-ECM.
- **Host test**: a test that runs on your computer, not on the board.

## How it fits together

```
        robot controller (Systemcore) or a PC running the WPILib simulator
        NT4 server | diagnostics hub | camera streams | radio status | support bundle
                                      ^
                                      |  USB cable: the board looks like a network adapter
 +----------------------------------------------------------------------------------------+
 | RP2350 board                                                                           |
 |                                                                                        |
 |  core0: the main loop (src/main.cpp)                             core1: camera decoder  |
 |  +-------------------------------------------------------+     (src/camera/)          |
 |  | TinyUSB (USB device) <-> lwIP (TCP/IP)                |                             |
 |  |   NT4 client (src/nt4/)        -> topic table          |                             |
 |  |   Systemcore clients (src/systemcore_diag, radio, ...) |                             |
 |  |                    |                                   |                             |
 |  |   page manager (src/pages/) -> widgets (src/nt4_widgets, src/widgets)               |
 |  |                    |                                   |                             |
 |  |   LVGL -> board interface (src/board/board.h) -> display, touch, motion drivers     |
 |  |   log store (src/log_store/)  -> flash or MicroSD card                              |
 |  +-------------------------------------------------------+                             |
 +----------------------------------------------------------------------------------------+
```

The firmware has no operating system. One loop on core0 does everything, and core1 is used only to
decode camera video. Because nothing preempts the loop, any code that blocks for long freezes the
screen, the USB link and the NT4 connection at the same time.

## Design rules

The reasons behind these rules are recorded as decisions in [docs/adr/](adr/). The glossary is
[CONTEXT.md](../CONTEXT.md). The main ones: [0003](adr/0003-the-board-is-stateless.md) stateless,
[0005](adr/0005-one-board-per-build-behind-one-interface.md) one Board per build,
[0008](adr/0008-only-one-page-is-alive-at-a-time.md) one page alive,
[0009](adr/0009-the-src-root-is-a-shared-kernel.md) the shared kernel.

- **The Board is stateless.** It stores no settings. Everything it shows or does comes from the
  robot program over NT4 (the active page, custom pages, excluded built-in pages, the accent color,
  the render orientation)
  and is gone when the board reboots or the connection drops. A new setting is a new NT4 topic,
  never a stored value. The one exception is the Log store (see [Saved logs](#saved-logs)).
- **Portable logic is separate from hardware glue.** Parsing, scheduling, layout and policy are
  plain C or header-only C++ with no hardware calls, so host tests cover them. The thin layer that
  touches lwIP is driven through a fake lwIP in `tests/netglue/` (the NT4 transport, the Systemcore
  clients, the log fetch and `src/network/usb_netif.cpp`, which also runs against a fake TinyUSB).
  `src/main.cpp`, the camera's lwIP pcb handling and the chip drivers have no host tests (the
  camera's connection policy and its frame handoff between cores do). New code follows the same
  split.
- **Only one page is alive at a time.** Switching pages deletes the old page's widgets and
  unsubscribes their topics before building the new page. This is what keeps memory and the
  subscription list small.
- **Memory is tight.** See [Memory and code placement](#memory-and-code-placement).
- **Hardware is reached only through `src/board/board.h`.** `src/main.cpp` never includes a driver
  header.
- **The `src/` root is a shared kernel, not a package.** Its shared headers (the status types
  `can_status.h`, `canivore_status.h`, `channel_status.h` and `readout.h`, `page_keys.h`, the small
  utilities) include only the standard library and each other, so any module may use them. Only the
  three composition files (`main.cpp`, `boot_sequence.cpp`, `app_loop_ui.cpp`) include module
  headers, plus `debug_log_udp.cpp`, which reaches `network/usb_netif.h` to send only while the link
  is idle. Modules that drive pages (camera, input, display_power, system_menu) include `pages/`;
  `pages/` never includes them. The reasons are in
  [ADR 0009](adr/0009-the-src-root-is-a-shared-kernel.md).

The traps that follow from these rules are listed in [internals/gotchas.md](internals/gotchas.md).

## The main loop

`src/main.cpp` runs the boot sequence (`src/boot_sequence.cpp`: USB, lwIP, the board and LVGL),
then runs one loop. Each pass does these steps in order:

1. Service USB, send queued frames, drain the debug log queue.
2. `service_traffic()`: move received frames from the receive queue into lwIP.
3. Poll the network clients: the NT4 client and the Systemcore clients (diagnostics hub, radio,
   package version).
4. `app_loop_ui_step()` (`src/app_loop_ui.cpp`, the order-critical slice shared with the
   behavior sim): poll the custom-page loader, camera discovery, remote BOOTSEL, the accent
   color, the render orientation and the excluded pages; poll the board for a touch gesture and
   route it ([Input](#touch-gestures-rotation-and-display-power)); poll the saved-logs fetch, the
   System menu and the network-candidate rotation; `page_manager_poll()`: switch pages if needed,
   then poll the active page's widgets; update display power; and call `lv_timer_handler()` to draw.

The loop also prints a once-per-second status line and flags any pass that takes 50 ms or more (see
[internals/debug-log.md](internals/debug-log.md)).

## Boards

One source tree builds one firmware image per board, chosen by `-DCANARY_BOARD=<id>` (or
`python scripts/build.py --board <id>`) from the directories under `src/boards/`; see
[developing.md](developing.md#boards). Each board builds in its own directory:

- `amoled164` (`build/`, `canary.uf2`): Waveshare RP2350-Touch-AMOLED-1.64. CO5300 display
  (456 x 280 landscape, QSPI driven by a PIO state machine and DMA), FT3168 capacitive touch,
  QMI8658 motion sensor, optional MicroSD card. This is the only supported board. Product page:
  <https://www.waveshare.com/rp2350-touch-amoled-1.64.htm>. Wiki:
  <https://www.waveshare.com/wiki/RP2350-Touch-AMOLED-1.64>.
- `lcd147` (`build-lcd147/`, `canary-lcd147.uf2`): Waveshare RP2350-LCD-1.47-A, a Reference board
  (built, not supported). CI builds it (build only, allowed to fail) and the release tooling does
  not; it has no golden images and no hardware verification. Build it with
  `python scripts/build.py --board lcd147`. Product page:
  <https://www.waveshare.com/rp2350-lcd-1.47-a.htm>. Wiki:
  <https://www.waveshare.com/wiki/RP2350-LCD-1.47-A>.

For the debug UART (TX on GP0, RX on GP1), a TTL-to-USB serial cable such as the Adafruit product
<https://www.adafruit.com/product/954> works. See [debug-log.md](internals/debug-log.md) for when to
use it instead of the UDP log.

All protocol code, the page system and the widgets are shared. Board glue lives in one directory per
board, `src/boards/<id>/` (`board_amoled164.cpp`, `board_lcd147.cpp`), behind one interface in
`src/board/board.h`: `canary_board_init()`, `canary_board_init_lvgl()`, `canary_board_poll()` and a
few more, all prefixed `canary_board_` because TinyUSB's own `extern "C" board_init()` would
silently replace a C++ function of that name. What shared code may know about the board (panel
size, bezel clearance, whether it can blit, the board id) is constexpr data from
`canary_board_info()` in `board_info.h`, one `board_config.h` per board; shared code never tests a
board macro or hardcodes a panel size. Display driver details:
[internals/drivers.md](internals/drivers.md). Adding a board:
[internals/adding-a-board.md](internals/adding-a-board.md).

## USB and networking

`src/usb_descriptors.c` presents two USB configurations, RNDIS and CDC-ECM. RNDIS must be
configuration #1. Windows activates configuration #1 and has no driver for plain CDC-ECM, so with
the order swapped it shows the Board with Code 28 (drivers not installed) and NT4 can never
connect. Linux, including Systemcore, picks CDC-ECM by itself either way.

Frames move between TinyUSB and lwIP through two queues in `src/network/usb_netif.cpp`, both
serviced from the main loop and never from a USB callback. The receive queue has 8 slots; `tud_network_recv_cb()` must
return `true` only for a frame it actually queued. The transmit queue (`s_transmit_frames`) holds 8
frames because TinyUSB's RNDIS driver has one transmit buffer.

Different hosts need different addresses, so at boot the firmware tries these candidates in order
(`src/network/network_candidates.cpp`):

| Candidate | Board address | NT4 server address | Meant for |
| --- | --- | --- | --- |
| `systemcore-usb0` | 172.27.0.2 | 172.27.0.1 | Systemcore's first USB slot |
| `systemcore-usb1` | 172.26.0.2 | 172.26.0.1 | Systemcore's second USB slot |
| `dev-host-dhcp` | `.1` of the board's subnet | `.2` of it | A PC or a current Systemcore: the board runs a DHCP server |

So that several boards can be on one host ([ADR 0020](adr/0020-several-boards-on-one-robot.md)),
`src/identity/device_identity.c` derives from the chip's unique id a Device ID, a MAC address and a
`/29` subnet in 172.28.0.0/15, the board's own. Every candidate uses a `/29` netmask, so the mask the
DHCP server hands out does not depend on which candidate is up.

Each candidate gets 8 seconds to reach an open NT4 session before the rotation
(`src/network/network_rotation.h`) moves to the next. The first one that connects is locked in, and
the NT4 client keeps retrying that same server if the link drops. After 30 seconds without it the
rotation resumes, because a host can give the Board's adapter another name, and so another address,
while the Board stays powered ([ADR 0020](adr/0020-several-boards-on-one-robot.md)). On a Systemcore the adapter is
normally renamed `ethadaptN`, takes its address from the board's DHCP server, and so uses the third
candidate. When two boards enumerate at once the image can fail to rename one, which keeps `usb0` or
`usb1`, gets the Systemcore's static address there, and uses the matching candidate.

Plugging the board in before or after the Systemcore powers on both work.

## NT4 client

`src/nt4/` is a hand-written NT4 client: a WebSocket and MessagePack implementation on lwIP's raw
TCP API, with no external WebSocket library. Everything except the socket layer is portable and
host-tested, and the socket layer runs against a fake lwIP in `tests/netglue/`.

- `networktables_ws.{h,c}`: the lwIP transport and connect/retry state machine, SRAM-resident.
- `nt4_publishers.{h,c}`: the publishing half, in flash: the pool behind `nt4_publish_*_start()`, and
  when a declaration or value may go out (connection open, send queue has room). An application
  publishes its own topics through one registered client (`nt4_publisher_client.h`: callbacks for a
  session opening and closing, declarations, polls and log lines). It reaches the transport only
  through the few `nt4_transport_*()` functions in its header.
- `nt4_msgpack`, `nt4_handshake`: MessagePack and the NT4 side of the HTTP upgrade (the request and
  the response check).
- `src/ws_session/`, shared with the Hub client
  ([ADR 0017](adr/0017-one-websocket-session-under-both-nt4-clients.md)): `ws_frame` builds and
  parses single frames, and `ws_session`, one instance per connection, runs the connection once TCP
  is open: the receive path, the HTTP head, the frame loop, ping and pong, the close frame, and the
  read (90 s) and upgrade (10 s) timeouts. It also owns the **owed-send rule**: a send the TCP send
  buffer refuses (`ERR_MEM`) is retried after `WS_SESSION_SEND_RETRY_MS` through the client's
  `resend` op, and only a hard error closes. The opt-in `on_binary_stream` (this client only)
  decodes a frame larger than the buffer record by record. `ws_session.c` is SRAM-resident; the
  retry and refusal handling are in the flash-resident `ws_session_owed.c`. Tested in
  `tests/netglue/test_ws_session.c` against a scripted peer, so the clients' own tests pin only
  their wiring.
- `nt4_announce` and `nt4_binary_frame`: the JSON topic announcements and the value frames.
- `nt4_topics`: the topic table (known topics and latest values, hash lookup, `nt4_topic_ref_t`).
- `nt4_subscriptions`: the refcounted set of topic names. `nt4_clock_sync`: the clock offset.
- `nt4_router`: lets the page loader claim the page definition topics.

What is specific to this product sits beside it in `src/canary_nt4/`, which includes `src/nt4/` and
is not included by it (NT4-LAYER-001):

- `nt4_canary_publishers`: the board's publisher client: the debug log, its `Status/*` topics, a lone
  board's plain topics and the watch for other boards.
- `nt4_solo`: whether this is the only board on the server, which decides whether the plain
  `/Canary/Status/*` topics and `/Canary/ActivePage` are served too.
- `nt4_peers`: whether another board's topic is announced (by name only, from
  `nt4_watch_devices()`), shared by `nt4_solo` and `log_store/log_turn`. `device_setting.h` is the
  override rule: a board's own non-empty value beats the common one.
- `nt4_topic_names.h`: the `/Canary/` topic names. `nt4_status_topics.h`: the board's own
  `Status/{Info,CurrentPage,PageKeys,Pages}` topics and the two hooks the publishers use; the values
  are produced by `src/pages/nt4_status_topics.cpp`, which lives with the pages because it reads
  their state.

Rules that shape the code:

- **Subscriptions are refcounted** and capped at `NT4_MAX_SUBSCRIPTIONS` (23 distinct names). Every
  granted `nt4_subscribe()` needs exactly one `nt4_unsubscribe()`. A rejected one must never be
  released. The budget is 12 permanent subscriptions (the common `/Canary/` inputs one by one, the
  board's own `/Canary/Devices/<id>/` prefix, the `/CameraPublisher` prefix and
  `/DriverStation/ControlWord`), up to `PAGE_MAX_WIDGETS` (9) for the
  page on screen, and 2 spare. The set is sent as two NT4 subscriptions, one for the permanent names
  and one for the page, so a page change does not make the server resend every page definition.
  The page owns every widget's subscriptions: `widget_factory_topics()` says what each kind reads,
  the Mounted page records the names it was granted and gives back exactly those, and the widgets
  hold none. `nt4_subscribe_defer_begin()` and `_end()` batch one page switch into
  a single subscription update.
- **Every published value carries a clock-synced timestamp** (`nt4_clock_sync_to_server_time()`,
  never 0), **one bad value costs only itself** (each record is sized with `nt4_msgpack_skip()`
  before it is read, and a frame larger than the 8 KB receive buffer is decoded record by record),
  and `NT4_TOPIC_TYPE_MAX` must fit `"struct:<TypeName>"`. The reasons are in
  [internals/gotchas.md](internals/gotchas.md).
- **Publishers.** The fixed ones are the board's own `Status/*` and debug-log topics, plus, for a
  lone board, the plain `/Canary/Status/*` and `/Canary/ActivePage`. Write-back
  widgets (command button, selectable, button group, toggle, slider) draw from a pool of
  `NT4_DYNAMIC_PUBLISHER_MAX` (11) dynamic publishers, one per publishing widget, two for a log
  save's turn
  (`nt4_publish_bool_*`, `_string_*`, `_double_*`). The topics the board writes and reads are in
  [nt4-api.md](nt4-api.md).
- **Structs.** WPILib struct values (`Pose2d`, `ChassisVelocities`, `SwerveModuleVelocity[]`) arrive
  as raw bytes and are decoded by the widgets. `src/wpilib/control_word.{h,c}` ports the bit layout
  of WPILib's packed `ControlWord` (enabled, e-stop, FMS attached, DS attached, robot mode) as pure
  functions.

Transport tolerance rules and the test catalog: [internals/testing.md](internals/testing.md).

## Pages

`src/pages/page_manager.cpp` shows one page at a time. A page is a `PageDescriptor`
(`src/pages/page.h`): a key, a grid size, and a list of `WidgetDescriptor`s, each naming a
`WidgetType`, an NT4 topic and a grid cell. A page may carry a second grid for portrait; when the
display rotates, the existing widgets move to the other grid without being rebuilt.

The page on screen as built (container, widgets, their subscriptions and layout) is the **Mounted
page**, `src/pages/mounted_page.{h,cpp}` (flash): `mount()`, `unmount()`, `relayout()` and the
batched `swap()`. `page_manager.cpp` decides which page is up and asks the Mounted page to carry the
change out; it reads the widget inventory (`mounted_page::g_page`, a plain aggregate) in its
per-poll loop.

The widget kinds are one list, `src/pages/widget_types.def`. Each line also says whether the kind
owns a long press (acts on a touch, so a hold on it never opens the System menu). `page.h` turns
the list into `enum class WidgetType`, `widget_factory.cpp` into its create and destroy table, and
`page_manager.cpp` into its poll table, which lives in RAM because it is read about 30,000 times a
second. A kind with no `create_` function does not compile. Adding one:
[developing.md](developing.md#add-a-widget-kind).

Built-in pages are JSON files in `src/pages/builtin/` that `scripts/gen-builtin-pages.py` turns
into `src/pages/page_registry.cpp`, a `const` table in flash. Never edit that file by hand. How to add a
page: [developing.md](developing.md#add-a-page).

| Page | Shows |
| --- | --- |
| `Connecting` | Splash at boot and after every NT4 disconnect: spinner, the server being tried, attempt count. Hidden. |
| `diagnostics` | Device and link state (firmware, uptime, IP, NT4 counters, network, alerts). Hidden; opened from the System menu. |
| `Pre-Match` | What a drive team checks before a match. The page shown first once NT4 connects. |
| `FMS` | Alliance color and the ControlWord flags (enabled, e-stopped, FMS and DS attached). |
| `Swerve` | Swerve telemetry (CTRE, YAGSL or AdvantageKit, detected): pose, speeds and a live swerve diagram. |
| `Field` | Top-down field map with the robot at the swerve library's pose. |
| `Alerts` | The Systemcore's active alerts. |
| `Radio` | FRC radio WiFi link statistics. |
| `Overview` | Team number, battery, Systemcore IP addresses, CAN buses. |
| `System` | Systemcore CPU, temperature, disk, RAM, OS image, I/O faults. |
| `Factory` | A bench check on one screen: IPs, battery, CAN, I/O, USB and I2C status. |
| `SafeAreaCalib` | Corner brackets for tuning the bezel margin. Hidden; a bench tool. |

Page switching (`page_manager_poll()`): on connect it shows whatever the `ActivePage` request names, or
`Pre-Match` if that names nothing known. While connected it follows later changes. On disconnect it
returns to `Connecting`, whatever the request last said. The three **Swipe tiers** are the
built-in pages, then custom pages (ordered by each page's `order`), then cameras. Left and right
swipes move within a tier, up and down move between tiers. The robot program can exclude built-in
pages (`/Canary/ExcludedPages`, [internals/pages.md](internals/pages.md#excluded-built-in-pages)).
`src/pages/swipe_tiers.{h,cpp}` owns the
tier table and every rule about it (lookup by key, key collisions, where a page sits, what a swipe
lands on, the page last shown in each tier); the gesture router, the page indicator and the status
topics ask it.

Which page is on screen is one decision, `src/pages/active_page_decision.{h,cpp}` (pure,
host-tested): what a disconnect, a connect and a later `ActivePage` request mean, how a
request that names no page is retried when the page set changes, where leaving the Held page goes,
and which page replaces one that vanished. `page_manager_poll()` carries it out through the Mounted
page and asks only when something changed: a connection edge, a new request or a new page set. The
**Held page** is `diagnostics` opened from the System menu: no connect, disconnect or request moves
it until the user leaves it. The page manager also exposes the navigation position (the page a
swipe has requested, else the page on screen), so the gesture router keeps no copy of it.

Whether a hold may open the System menu is also one decision, `hold_opens_menu()` in
`src/input/hold_decision.h` (pure, host-tested): not while a modal is open, not over a widget kind
that owns a long press, and not over a live camera page. The router and the System menu's hold ring
both ask it, so the ring never fills for a menu that will not open.

Subscription budgets, the camera page and the loader's rules:
[internals/pages.md](internals/pages.md).

### Custom pages

A robot program publishes one string topic per page, `/Canary/Pages/<key>`, holding a strict JSON
document (schema version 1, at most 8,000 bytes). `src/pages/page_def_json.c` parses it with no
defaults, so every widget names its type, label and cells. `src/pages/page_loader.cpp` stores up to
8 pages, builds the page on demand, replaces a page in place when its value changes, and reports the
result for each key on its `Status/Pages` topic. A topic under the board's own
`/Canary/Devices/<id>/Pages/` overrides the common one. An invalid update keeps the previous good version.
The format is in [nt4-api.md](nt4-api.md) and `nt4-pages.schema.json`; the loader's rules are in
[internals/pages.md](internals/pages.md).

The custom-page kinds (the `type` strings) are one list too, `src/pages/page_kinds.def`, from which
the enum, the parser's tables and the loader's kind-to-widget table are generated. The JSON schema,
`scripts/publish-page.py` and the page builder's palette keep copies, which
`tests/scripts/test_page_kinds.py` checks against the list.

## Widgets

Two layers, so the drawing code can be tested without a network:

- `src/widgets/`: plain LVGL widgets (`lv_<kind>.{h,cpp}`) with pure `_format.h`, `_layout.h` and
  `_state.h` helpers. No NT4 or lwIP dependency, so `tests/widgets/` and `tools/lv_preview/` build
  them standalone. Every widget uses the shared styles from `lv_theme_canary.{h,cpp}`. Widgets attach
  a shared style and never copy a theme color onto their own object, so
  `lv_theme_canary::apply_accent()` is the whole accent-color change.
- `src/nt4_widgets/`: wrappers (`nt4_<kind>.{h,cpp}`) that own the NT4 side: read the value when its
  generation number changes, decode it, and call the plain widget. The page manager calls each
  wrapper's `poll()` once per loop. A `poll()` runs about 30,000 times a second, so gate reads on
  `nt4_value_generation_ref()` and never look a topic up by name in `poll()`.

Widget kinds fall into three groups: readouts (boolean box, key-value rows, number bar, voltage
view, radial gauge, match time, color view, pose, chassis velocities, swerve diagram, field map),
writers (command button, selectable and button group, toggle switch, number slider), and local
widgets that read board-side data with no topic (diagnostics rows, CAN and channel status, readouts,
alerts list, connection splash). The catalog and the write-back details are in
[internals/widgets.md](internals/widgets.md). The widget kinds a robot can use are listed in
[nt4-api.md](nt4-api.md).

Values the board gets from its own sources (the Hub's battery voltage, for example) use a Provider
function on the descriptor (`double_provider`, `bool_provider`, or a text provider), never a
mirrored NT4 topic. Such a widget costs no subscription slot, and the source is not a name anyone
can type into a page.

## Cameras and core1

The camera tier has one page per camera found under `/CameraPublisher`. Discovery
(`src/camera/camera_discovery_parser.{h,c}`, `camera_pages.{h,cpp}`) reads each camera's `streams`
array and keeps the first `mjpg:` URL. The stream is fetched and decoded in two halves:

- **core0** (`camera_stream.cpp`): an lwIP HTTP client. `camera_connection.h` (pure) is its
  connection policy: from events (connect attempted, bytes arrived, connection lost, HTTP error) and
  a millisecond clock it answers what to do next (connect, wait, or close a connection quiet for
  `kCameraStallMs`, 3 s) and what state to report; every failure retries after `kCameraRetryMs`
  (1 s). The same header holds the widget's `StreamFreshnessTracker`, which calls a picture stalled
  after the same 3 s. `mjpeg_stream` (pure) splits the response into JPEG frames, into one of two
  buffers borrowed from LVGL's pool. A complete frame goes to core1 through `frame_exchange.h`, a
  four-state slot protocol (Free, Filling, Ready, Decoding) under one spin lock. When core1 is busy
  the newest frame wins: a Ready frame superseded before core1 starts on it counts as dropped.
- **core1**: decodes with JPEGDEC (`camera_jpeg`), scales the frame to fit the page
  (`camera_layout.h`, `camera_scale.h`), and writes each block straight to the panel with
  `canary_board_blit()`. There is no frame buffer: the CO5300 keeps the image in its own memory.

`camera_stream.cpp` also owns the memory core1 works in: `camera_stream_reserve()` takes the
decoder's state and then the largest frame pair that fits from LVGL's pool, and
`camera_stream_release()` frees both only when core1 is idle. A release that times out with core1
possibly still decoding keeps the memory and marks the module stranded, so every later
reservation answers "restart needed". The camera widget (`NT4CameraStream`) only reserves, opens,
releases and maps the answer to a caption; it holds no buffer and no rule about when freeing is safe.

`FrameExchange` is a header-only template over a lock port (acquire, release, wake), so the
per-frame calls on both cores inline with no indirection: `camera_stream.cpp` supplies the Pico
spin lock and `__sev`, `tests/camera/test_frame_exchange.cpp` a fake.

Core1 is used for nothing else. Anything it calls must be safe off core0: no lwIP, no `debug_log_*`,
and no LVGL beyond pure helpers. The panel is shared with core0's LVGL flush through a cross-core
bus lock in the display driver. Only one stream decodes at a time. `CANARY_SYS_CLK_KHZ` (a CMake
variable, default 150000) raises the system clock for the whole firmware; a 250 MHz build raises
camera frame rates.

### Camera limits and measured speed

- **What is supported.** Baseline JPEG frames up to the per-frame buffer size, from a private IPv4
  stream URL, one stream at a time. The buffer is the largest of `kCameraFrameCapacities` (16, 12
  or 8 KiB) that fits in the free LVGL pool after the decoder state; the camera `open` log line
  shows the choice. Larger frames are skipped and counted, and for 5 s after the last one the page
  says so: in the caption while pictures draw, or in a label of its own when none is showing. Core1
  blits the video outside LVGL, so no label sits over it and no warning changes the video area (see
  [internals/memory.md](internals/memory.md#what-past-savings-settled)). A camera page rotates with
  the board like any other page.
- **Where the time goes.** On a Systemcore, core1's decoding limits the frame rate; on a Windows
  host, the USB link does. Core0 keeps its loop rate and NT4 stays connected while a stream plays.
  A higher `CANARY_SYS_CLK_KHZ` raises the frame rate, and the default clock clears 10 fps at the
  sizes tried. Measure with `scripts/dev/mjpeg-test-server.py` and the page caption.
- **Why it works.** Core1 has no other job, the decoder's hot code runs from SRAM, and each decoded
  block goes straight to the panel. The frame buffers and the decoder's state come from LVGL's pool
  and exist only while a camera page is up.
- **Not done:** see [ROADMAP.md](../ROADMAP.md#cameras).

To try a stream without a camera, run `python scripts/dev/mjpeg-test-server.py` on the dev host (it
serves port 1181, WPILib's `CameraServer` default; `--dir <folder of .jpg> --fps 30` loops saved
frames) and publish `/CameraPublisher/<name>/streams` from a simulator or script. Watch the
once-a-second stream statistics with `python scripts/udp-log-listen.py`.

## Touch gestures, rotation and display power

- **Touch** (`src/drivers/amoled164/ft3168_touch.{h,cpp}`, `src/drivers/common/touch_gesture.h`): the
  driver polls the FT3168 over I2C and classifies gestures in software. A swipe is at least 80 px or
  a fast flick, under 24 px of movement is a tap, and 700 ms is a long press. Use the SDK's
  `i2c_*_timeout_us()` calls, never `i2c_*_blocking()`, which can hang the loop forever.
- **Routing** (`src/input/gesture_router.cpp`): swipes change pages through `page_request_swipe()`,
  a long press opens the System menu, and a modal overlay (the selectable picker, a slider drag)
  suppresses navigation (`src/widgets/page_modal.{h,cpp}`).
- **The touchscreen lock** (`src/input/robot_contact_touch.cpp`): while the Robot-contact lock holds
  (the robot is enabled or unknown) it disables the LVGL input devices, `app_loop_ui_step()` drops
  the board's gestures, and a pulsing accent border (`src/widgets/lv_robot_enabled_border.h`) frames
  the panel. See [ADR 0007](adr/0007-the-robot-contact-lock-is-a-safety-rule.md).
- **Rotation** (`src/drivers/common/imu_orientation.h`, `src/orientation/`): the QMI8658 motion
  sensor keeps the screen upright (`ImuOrientationSettler` debounces readings; the Board maps a
  settled Orientation to a Panel rotation), and `/Canary/RenderOrientation` can pin it. LVGL's
  rotation turns the picture counterclockwise; verify any sign against a real `lv_display_t`. A page
  is never touch-scrolled, and its container moves only in `page_apply_pixel_shift()` (burn-in
  shift and swipe offset).
- **Display power** (`src/display_power/`): when the screen dims or turns off is one table in
  `display_power_policy.h`, with every timing in `display_power_config.h`. Add a situation to the
  table and its tests; do not add dimming conditions elsewhere. A runtime panel command must take
  the bus with `acquire_bus()`.
- **Robot-contact lock** (`src/robot_contact/`,
  [ADR 0007](adr/0007-the-robot-contact-lock-is-a-safety-rule.md)): the one module that owns whether
  the board may touch the robot. `robot_contact_poll()` decodes
  `/DriverStation/ControlWord` (`robot_state.h`) and runs the pure `RobotContactLock`
  (`robot_contact_lock.h`) once per main-loop iteration, just before the display-power feed;
  `robot_contact.h` is the interface everything else reads (inline loads of plain variables:
  `locked()`, `may_contact_robot()`, `state()`, and the port-1740 answer `may_use_port_1740()`).
  The NT4 client and `display_power` only read it.
- **Accent color** (`src/accent/`): `/Canary/AccentColor` sets the theme's accent.

Thresholds, the full gesture list and tuning:
[internals/gesture-tuning.md](internals/gesture-tuning.md).

## System menu

A long press opens the System menu (`src/system_menu/`, drawn by
`src/system_menu/lv_system_menu.{h,cpp}`).
Rows: Diagnostics, Restart Robot Code, Reboot Systemcore, Save logs, Export logs and Update
firmware. Every action except Diagnostics is confirmed by holding its row. Restart and reboot send a
request to the Systemcore (`src/systemcore_control/`); the menu refuses them while a Driver Station
is attached. Update firmware reboots the board into BOOTSEL.

What happens after a row commits is one pure, host-tested module, `PendingAction` in
`system_menu_state.h`. The glue (`system_menu.cpp`) starts it with what the client's start call
returned and feeds `tick()` what the two clients (control, log fetch) report every 100 ms. The
action owns its phase, its failure text and its expiry, and says when a client's result has been
taken and when a reset is due; the glue then calls the choke point (`bootsel_trigger_enter()`,
`log_export_enter()`), which applies the Robot-contact lock itself.

## Systemcore clients

The Systemcore runs services besides the NT4 server. The board talks to them with separate clients,
each split into a pure protocol file and lwIP glue:

- **The Hub client** (`src/systemcore_diag/`): a second, independent NT4 connection to the
  Systemcore's internal Hub on port 6810. It uses the same `src/ws_session/` session as the NT4
  client, with a 1536-byte buffer of its own and no streaming of oversized frames. It feeds the
  `Overview`, `System` and `Factory` pages and the readout presets. Its parts:
  - The once-per-connection upgrade request and core subscribes, in the flash-resident
    `systemcore_diag_hub_open.cpp`.
  - A UDP query on port 5808 (the phone-home, in the flash-resident
    `systemcore_diag_phonehome.cpp`) that returns the Systemcore's IP addresses.
  - `systemcore_diag_client.cpp`, the Hub link (interface `hub_link.h`: send, close, state,
    Wanted/subscribed Demand groups). It is the only SRAM-resident file and holds the receive path,
    the core subscriptions and the keepalive.
  - The alerts subscription and snapshot sweep (`systemcore_diag_alerts.cpp`), the package alert
    (`systemcore_diag_pkg_alert.cpp`), the phone-home and the diagnostics logging. All are
    flash-resident, each with a small header, and run from one 100 ms cold poll of the link, so the
    loop makes no flash call in between.
  - `hub_demand.h`, the pure module for readout presets, which subscribe on demand only while their
    page is up. It decides which Demand group is wanted and steps one group at a time (the topic
    cursor, the 110 ms subscribe gap, let-go, retry of an owed topic, abort when the link closes). It
    asks the client to send one topic's subscribe or unsubscribe at a time.

  Subscribe one topic per request, never a combined or prefix subscription for core topics: the hub
  is a shared, undocumented server, so the Board asks it for exactly the topics it shows.
- **Systemcore session** (`src/network/systemcore_session.h`, `nt4_session_id()`,
  [ADR 0018](adr/0018-systemcore-readings-belong-to-one-session.md)): every reading a client takes
  from the Systemcore (the phone-home addresses, the radio, hwmon and Wi-Fi AP readings) is held in
  a `systemcore_session::Stamp` and shown only while the session it was taken in is open, so the
  forget rule is written once. The alerts table (with the Package alert in it) is the one thing that
  outlives a session, on purpose: what was last known stays on screen until the next Hub snapshot
  replaces it. Tested across the real clients in `tests/netglue/test_systemcore_session.cpp`.
- **HTTP status clients** (`src/systemcore_status/`): `hwmon_client` reads the USB hub's ports and
  the I2C buses, and `wifi_ap_client` the access point's SSID suffix and password, from the
  Systemcore's own HTTP services (ports 4802 and 4800), only while a widget asks. They, the radio
  and the package-version client run on the HTTP poller and are initialised and polled through the
  one list in `src/systemcore_clients/systemcore_clients.def` (`systemcore_clients::init()` at boot,
  `systemcore_clients::poll()` in the main loop). Each client owns the Providers of its own readings
  (`hwmon_provide_usb_status`, `wifi_ap_provide_summary`, `radio_provide_*`); the Hub's are in
  `systemcore_diag_providers.cpp`.
- **Alerts** (`src/alerts/`): the Hub publishes alerts as plain topics under `/Netcomm/Alerts/`.
  `alerts_hub` turns them into the table the `Alerts` page draws. Once per connection, 3 s after the
  subscription goes out, any entry the Hub's snapshot did not mention is dropped.
- **Radio** (`src/radio/`): while a `Radio` widget is on screen the board fetches
  `http://10.TE.AM.1/status` from the FRC radio about once a second (`radio_client`; the JSON parser
  `radio_status_parser` is pure). The radio's address is derived from the Systemcore's. A stock
  Systemcore does not forward the board's subnet to the radio's, so the page needs the forwarding
  rules the Systemcore package installs ([ADR 0021](adr/0021-the-systemcore-package-opens-the-firewall.md)).
- **Restart and reboot** (`src/systemcore_control/`): see [System menu](#system-menu).
- **Package version** (`src/pkg_version/`): fetches `http://<systemcore>:5804/version.json` every
  15 s and raises a low or medium alert when the page-builder package's version differs from the
  firmware's.

While the Robot-contact lock holds, the request clients above start no new Exchange: each asks
`robot_contact::may_contact_robot()` first (the HTTP poller asks once for all four of its clients),
and an Exchange already running finishes. Read-side traffic keeps flowing (the main NT4 connection,
and the Hub's subscribes, pongs and time pings), because receiving telemetry asks the robot nothing.
`tests/scripts/test_robot_contact_gate.py` fails when a file opens a connection and neither asks the
gate nor is on its exempt list.

**TCP port 1740 on the Systemcore belongs to the Driver Station and has one slot.** Every new
connection replaces the previous one, so a connection from the board can knock a real Driver Station
offline. Never poll or probe it. Only the System menu's confirmed restart or reboot opens it, and
not while a Driver Station is attached. Alerts come from the hub instead.

## Saved logs

The board can fetch the Systemcore's Support bundle (an archive of its logs, served over HTTP on
port 4808), keep the last 32 as Saved logs on flash or a MicroSD card, and later show them to a
computer as a read-only USB drive. `src/log_store/` implements this, and `log_store.cpp` is the only
code that writes flash at runtime: a test fails if any other source calls `flash_range_*`, and every
flash write goes through its `flash_safe_execute()` entry point. Fetch rules, the ring layout,
eviction, the automatic triggers and the export mode:
[internals/saved-logs.md](internals/saved-logs.md).

## Debug log and diagnostics

Dev builds only. `src/debug_log.{h,c}` formats log lines and sends them over UART, as UDP datagrams
(`debug_log_udp.cpp`, port 6810) and to the `Status/DebugLog` NT4 topic. There are two
channels. `debug_log_linef()` is blocking (about 8 ms a line), so use it only for rare events.
`debug_log_trace_linef()` goes to UDP only, so use it for anything frequent. Listen with
`python scripts/udp-log-listen.py --port 6810`.

A release build (`CANARY_RELEASE`) compiles the log out and does not evaluate log arguments (rules
in [internals/gotchas.md](internals/gotchas.md)); `scripts/check-release-image.py` fails the build
on leaked log text.

`src/boot_trace.{h,c}` records a boot timeline and, after a watchdog reset, reports where the
firmware stopped through the USB manufacturer string (the `canary-hang-forensics` skill). The
`diagnostics` page and the `loop:` status line are described in
[internals/debug-log.md](internals/debug-log.md).

## Memory and code placement

The C heap and the reported main-SRAM headroom are one pool, and a failed `new` returns null. Hot
code runs from SRAM, chosen per object file in `ld/default_text_excludes.incl.in` and the board's
`text_excludes.incl`; the rest runs from flash through a 16 KB cache. Put cold code in its own
unlisted source file, allocate large per-widget objects from LVGL's pool (`LVPoolAllocated`), and
measure with `python scripts/report-memory.py`. The rules and their reasons:
[internals/gotchas.md](internals/gotchas.md); the memory map and what past savings settled:
[internals/memory.md](internals/memory.md).

## Builds, releases and the web site

- `python scripts/build.py` builds the development firmware. `--release` builds the distributed one
  in its own `build-release/`: debug log off, paths stripped, leftover-log check. `VERSION` is the
  single source of the firmware version, and `RELEASE_EPOCH` is a release number that only
  increases.
- `scripts/release.py` stages the signed release files and `.github/workflows/release.yml` runs on
  a `v<VERSION>` tag. CI (`.github/workflows/`) runs on every pull request and push to `master`:
  format check, Python and host tests with golden images, the site's tests, and a firmware build
  that fails if main-SRAM headroom drops below the board's floor (`CANARY_BOARD_MIN_HEADROOM`). It
  runs only the jobs the changed files need; slower checks (sanitizers, other boards) run in a
  separate workflow ([testing.md](internals/testing.md#ci)). It never touches hardware. Procedure:
  [releasing.md](releasing.md).
- `site/` is a static site (Astro, Svelte 5, TypeScript) with a home page, docs, the firmware
  flasher and the **Builder** (page map: [site/README.md](../site/README.md)). The flasher is a
  WebUSB page (Chrome or Edge, over HTTPS or localhost): it erases exactly the image's sectors on a
  board in BOOTSEL, writes, reads back and compares SHA-256, then reboots. A release's signed manifest may declare an erasable `saved-logs` range, which the page
  clears only if the user opts in. Only the `canary` image is offered. A separate Worker counts flashes
  and page downloads ([releasing.md](releasing.md#telemetry)).
- The Builder lays out a custom page by dragging widgets onto a simulated board and exports the
  JSON. The firmware's own parser and page code run in the browser as WebAssembly
  (`tools/pagebuilder/`, `scripts/build-pagebuilder-wasm.py`). `ipk/` and `scripts/build-ipk.py`
  package it to be served from the Systemcore on port 5804.
- **Why port 5804.** The package's port is fixed (the tile's link comes from the control file's
  `X-Port`). It was chosen because it was free on a Systemcore running the stock services:
  `visionserver` holds 5800, 5802 and 5805 to 5807, Elastic holds 5803 and `httpd` holds 5801. If
  a later image claims 5804, change it in `ipk/control/control` and in `serve.py`; a test checks
  that they match. The package serves the Builder as its root page and the docs under `/docs/` (with
  their search, so the references work with no internet). It leaves the
  flasher out, because WebUSB needs HTTPS or localhost and the robot's plain-HTTP address is
  neither. The package is `Architecture: all`, and a systemd unit runs `serve.py` (Python's
  standard server plus the `application/wasm` type).
- **The package opens the firewall.** A second unit, `canary-radio-forward`, forwards USB and WiFi
  traffic to the robot network, so a Board on a Systemcore's USB port can reach the radio
  ([ADR 0021](adr/0021-the-systemcore-package-opens-the-firewall.md), which also says how to remove
  it).

Site commands, signing and hosting: [site/README.md](../site/README.md) and
[releasing.md](releasing.md).

## Tests and tools

`tests/` is a separate CMake project of host tests (Unity) that mirrors `src/`. Golden images pin
how every built-in page looks. `tools/lv_preview/` renders pages headlessly with the real widget
code. Test catalog and rules: [internals/testing.md](internals/testing.md); row IDs that tests cite:
[internals/behavior.md](internals/behavior.md).

## Third-party code

The Pico SDK (RP2350 hardware, TinyUSB, lwIP), LVGL (graphics, fetched by CMake), JPEGDEC (camera
decoding), FatFs (MicroSD, in `vendor/fatfs/`) and Unity (host tests only, fetched by
`tests/CMakeLists.txt`). LVGL, Unity and JPEGDEC are pinned by commit in `cmake/pins.cmake`; the
tool versions are in `versions.env`. The licenses and notices of everything that ships in a release
are in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md); Canary's own code is under the
[GNU GPL, version 3](../LICENSE).

The NT4 client is original code written against the [NT4
specification](https://raw.githubusercontent.com/wpilibsuite/allwpilib/refs/heads/main/ntcore/doc/networktables4.adoc).
`src/wpilib/control_word.c` ports the bit layout of WPILib's `ControlWord` class and was
cross-checked against the Elastic dashboard.

The USB network design follows TinyUSB's `net_lwip_webserver` example and the
[usbnet](https://github.com/mattmyne/usbnet) project.

## File map

Paths are relative to the repository root. A `.c` or `.cpp` file with a same-named `.h` is the
implementation. A bare `*_format.h`, `*_layout.h`, `*_state.h` or `*_ops.h` header is pure,
header-only logic split out so a host test can cover it. Portable protocol and parse code is C and
is built into the host test libraries; lwIP glue written since the NT4 transport is C++.

### `src/`

The files sitting directly in `src/` have no module to belong to: SDK-mandated files (`tusb_config.h`,
`lwipopts.h`), the leaf logging and tracing subsystem, the shared value types and status headers that cross
module boundaries by design (see the last Design rule), and build-wide primitives. New cross-cutting code joins
them; anything with a single owning module gets a directory.

| Path | Contents |
| --- | --- |
| `src/main.cpp`, `src/boot_sequence.*`, `src/app_loop_ui.*` | The main loop; the boot sequence (flash-resident, runs once); the shared main-loop UI slice (`app_loop_ui_step()`, which the host sim drives too) |
| `src/` (root files) | `usb_descriptors.c`, `tusb_config.h`, `lwipopts.h`, `debug_log.*`, `debug_log_udp.*`, `boot_trace.*`, `boot_trace_policy.h`, `firmware_version.*`, `release_build.h`, `uptime_ms.h`, `poll_rate_limiter.h`, `compiler_attrs.h`, `cstr_copy.h`, `lwip_tcp_close.h`, `page_keys.h`, `stack_watermark.h`, shared status types (`can_status.h`, `canivore_status.h`, `channel_status.h`, `readout.h`) |
| `src/accent/` | `/Canary/AccentColor` feed and the call that applies it |
| `src/alerts/` | Alerts table, hub-topic parser, TCP 1740 greeting (used only by restart and reboot) |
| `src/arch/` | lwIP platform shims |
| `src/auto_selectable/` | Finds the robot's autonomous selectable for `Pre-Match` |
| `src/boards/<id>/` | One directory per board: `board.cmake` (the build's variables), `board_config.h` (the constexpr `BoardInfo` data), its `canary_board_*` implementation, `text_excludes.incl` (its SRAM-resident objects), `boot_trace_files.txt` and the board-only pure helpers and diagnostics (`board_amoled164_mappings.h`, the AMOLED touch/I2C trace `board_touch_trace.*`) |
| `src/boards/_template/`, `src/boards/default_board.txt` | The skeleton to copy for a new board ([adding-a-board.md](internals/adding-a-board.md)); never built or listed. The one place the default board id is written |
| `src/board/` | `board.h` interface, `board_info.h` (reads the board's `board_config.h`), display-power output, `sys_clock` (the `CANARY_SYS_CLK_KHZ` overclock) |
| `src/bootsel/` | Remote BOOTSEL over `/Canary/BootselMode`, or one board's own |
| `src/camera/` | Discovery, MJPEG splitter, stream transport, `camera_connection.h` (connect/retry/stall policy and the widget's staleness tracker), `frame_exchange.h` (core0 to core1 frame handoff), core1 decode, scaling, layout, `camera_url_check.h` (checks the untrusted stream URL twice, at discovery and before connecting), `camera_bench.*` (benchmark build only) |
| `src/diagnostics/` | Diagnostics-page providers, the connection-splash model fetch (`connection_status.cpp`), memory watermarks, the PC-sampling and main-loop profilers (`pc_sample`, `loop_profile`) |
| `src/display_power/` | Dim and off policy, configuration, `display_power_feed` (hands the robot state and the page inputs to the board) |
| `src/robot_contact/` | The Robot-contact lock: `robot_state.h` (ControlWord decode), `robot_contact_lock.h` (the pure rules), `robot_contact.{h,cpp}` (the poll, the gate, the port-1740 answer) |
| `src/drivers/amoled164/` | CO5300 display, FT3168 touch, QMI8658 motion sensor, QSPI PIO program |
| `src/drivers/lcd147/` | ST7789 display driver of the `lcd147` Reference board |
| `src/drivers/sd/` | SPI driver for the MicroSD slot (SPI0, GPIO 18-20, chip select 23) |
| `src/drivers/common/` | Portable helpers: gesture classifier, orientation, motion, pixel shift |
| `src/identity/` | Device ID and what is derived from it: a board's own topic names, MAC and subnet |
| `src/img/` | Field map image, pre-turned for each orientation (`scripts/convert-field-image.py`) |
| `src/input/` | `gesture_router`: where a gesture goes; `hold_decision`: may a hold open the System menu; `robot_contact_touch`: touch off and the border while the Robot-contact lock holds |
| `src/log_store/` | Saved logs: layout, fetch (`log_fetch`, `log_fetch_session.h`), turns between boards (`log_turn`), what starts one on its own (`log_triggers`: the after-match save and the development topics), flash and SD stores, FAT export view, export mode |
| `src/network/` | Network candidates and the rotation through them, the USB link, and the shared HTTP and TCP helpers (listed under the table) |
| `src/canary_nt4/` | This product's use of NT4: topic names, per-board settings, the lone-board rule, status topic ids |
| `src/nt4/` | NT4 client (see [NT4 client](#nt4-client)) |
| `src/ws_session/` | WebSocket frames and the per-connection session shared by the NT4 and hub clients |
| `src/nt4_widgets/` | NT4-bound widget wrappers, `NT4BoundTopic`, numeric lookup |
| `src/orientation/` | `/Canary/RenderOrientation` feed |
| `src/pages/` | Page descriptors, manager (`page_manager.cpp`, SRAM-resident; `mounted_page.cpp`, `held_page.cpp` and `swipe_navigation.cpp`, flash: the Mounted page, the held page, the swipe request), the active page decision, swipe tiers, the excluded-pages feed, transitions, registry, custom-page parser and loader, the "too small" placeholder (`widget_size_guard.*`, `widget_min_sizes.h`), `builtin/*.json` |
| `src/pkg_version/` | Page-builder package version check and its alert |
| `src/radio/` | Radio status parser, poll schedule, HTTP client |
| `src/swerve/` | Finds which swerve library (CTRE, YAGSL, AdvantageKit) the robot runs, for `Swerve` and `Field` |
| `src/system_menu/` | Menu state (rows, hold to confirm, idle close, the `PendingAction` sequencing) and its glue |
| `src/systemcore_clients/` | `systemcore_clients.def` and `systemcore_clients.h` (header-only): the one list of the Systemcore clients (the Hub client and the HTTP status clients) that boot initialises and the main loop polls, in poll order |
| `src/systemcore_control/` | Restart and reboot requests on TCP 1740 |
| `src/systemcore_diag/` | Hub link (`systemcore_diag_client.cpp`, interface `hub_link.h`; the only SRAM-resident file), alerts subscription, `systemcore_diag_hub_open.cpp` (the upgrade request and core subscribes), phone-home (the Systemcore address discovery), package-alert publisher, cold diagnostics logging (all flash-resident, a small header each), protocol decoder (three files plus its internal header), providers, readouts |
| `src/systemcore_status/` | The Systemcore's HTTP status faces: hwmon (USB ports, I2C buses) and Wi-Fi AP settings clients and parsers, each with its own Providers |
| `src/widgets/` | Plain LVGL widgets, theme, shared helpers |
| `src/wpilib/` | `ControlWord` bit decoding |

The pieces of `src/network/`:

- Network candidates and the rotation through them.
- `usb_netif`: the USB Ethernet link to lwIP (frame queues, netif, `tud_network_*` callbacks, the
  USB service call).
- `systemcore_session.h`: the Stamp every Systemcore reading is held in (forgotten with its
  session).
- `http_get`: the one-shot lwIP HTTP GET that the radio, hwmon, Wi-Fi AP and package-version
  clients share. It reads the response head, so clients see body bytes only and a non-2xx or
  truncated answer is a terminal result.
- `http_response_head.{h,cpp}`: the one HTTP response-head reader (status, Content-Length,
  Transfer-Encoding, end of headers). Flash-resident, not on the SRAM list; `log_fetch` also uses it
  through its `HeadCollector`.
- `http_request.{h,cpp}`: the cold, flash-resident request builder and transport-failure log that
  the poller calls.
- `http_poller`: the poll loop on top of `http_get`, used by the hwmon, Wi-Fi AP, package-version
  and radio clients. It applies the Wanted, pacing, NT4 link and Robot-contact lock rules, writes
  the GET request from the client's path and extra header lines, and logs a transport failure once.
- `wanted.h`: the expiring "somebody still wants this" claim that the poller and `hub_demand` both
  keep.
- `http_poll_schedule.h`: the poller's pure pacing (Wanted plus next-request deadline).
- `tcp_queue.{h,c}`: the one way every client queues a request on an lwIP pcb (one `tcp_write()`
  then `tcp_output()`).

### Everywhere else

| Path | Contents |
| --- | --- |
| `CMakeLists.txt`, `ld/` (`default_text_excludes.incl.in`, the template of the SRAM-resident object list), `lv_conf.h`, `cmake/pins.cmake`, `versions.env`, `pico_sdk_import.cmake` | Firmware build, SRAM-resident object list, LVGL configuration, pinned JPEGDEC, SDK bootstrap |
| `tests/` | Host tests, mirrors `src/`; `tests/golden/` images, `tests/data/` fixtures, `tests/fakes/`, `tests/netglue/` lwIP glue against a fake lwIP, `tests/fakes/boards/` host display profiles (`null_board`, `compact_board`: not boards), `tests/scripts/` Python tests |
| `tools/` | `lv_preview/`, `pagebuilder/`, `promo/`, `camera_bench/` (JPEG fixtures for the on-device decode bench) |
| `img/` | Logo assets (`logo.svg`) used by README and the style guide |
| `site/` | Web site: docs, flasher and page builder (Astro, Svelte 5, TypeScript; layout in site/README.md) |
| `ipk/` | Systemcore package: the page builder, the docs and the radio forwarding rules |
| `scripts/` | Build, test, flash, preview, release and Systemcore scripts: [internals/scripts-reference.md](internals/scripts-reference.md) |
| `examples/pages/` | Working custom-page JSON files |
| `docs/` | This documentation; `docs/internals/` for contributor detail |
| `vendor/` | Vendored third-party source (FatFs) |
| `.claude/skills/` | Workflow notes for AI coding assistants |
| `.github/workflows/` | The CI, extended, fuzz and release workflows; `.github/actions/` holds the composite actions they share (toolchain fetch from `versions.env`, compiler cache, Clang) |
| `VERSION`, `RELEASE_EPOCH`, `CHANGELOG.md` | Release inputs |
