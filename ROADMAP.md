# Roadmap

Open work and unverified items. Nothing here is a promise. What the firmware does today:
[docs/architecture.md](docs/architecture.md). Past changes: [CHANGELOG.md](CHANGELOG.md).

## Needs a bench check

Built and host-tested, not yet run on hardware:

- **The shared WebSocket session** (`src/ws_session/`, ADR 0017) on a real Systemcore: the Robot
  program and the Hub together, hub readouts, a reconnect, a Systemcore reboot mid-run.
- **After-match log save at a real field.** Run only with simulated matches; the System menu's Save
  logs row is the tested path.
- **MicroSD log storage:** card speed, write stalls against USB servicing, a card pulled without an
  eject. Cards over 32 GB (exFAT) are not read.
- **Write-back widgets against a real robot:** a selectable, button group, toggle or slider touched,
  swipes while a picker is open, a touch that wakes a dark screen, portrait, reconnect; `Pre-Match`
  with a real Driver Station and option list, and the auto selectable found and released.
- **Systemcore package firewall rules:** installing and removing the package from the Systemcore's web
  page (tried with `opkg`), and a laptop on the Systemcore's WiFi reaching the radio through them.
- **Systemcore status sources:** the USB, I2C and Wi-Fi AP
  widgets and the package alert against a real Systemcore, including after it reboots.
- **Two or more boards on one Systemcore** (ADR 0020): run with two, including five Systemcore
  reboots with the boards staying powered. Not yet run: hot-plug, three or more boards, the radio
  forwarding script (`scripts/systemcore/`) with a real radio, support bundles saved at once after a
  match, USB port power, and a restart of only the robot code.
- **Excluded built-in pages** from a real robot program, including excluding the page on screen.
- **The `/Canary/Devices/<id>/Status/` topics** from a real NT4 client and `publish-page.py --status`, on a dev
  and a release image.
- **Connecting page** in both orientations: spinner smoothness, loop-rate cost, the attempt counter
  against an unplugged cable and a Systemcore reboot.
- **Camera picture** in each orientation, and the oversize-frame warning.
- **A release image** on any board and on a Systemcore, and a 10-minute no-watchdog soak.
- **Unexplained, not reproduced:** an Export logs drive that did not come back after an eject, a
  failed first USB enumeration (error -110), a board that went dark after a reflash, and bursts of
  touch-controller NACKs of about 5 s that recover by themselves.

## Pages on small displays

Two gaps on the 320 x 172 `compact` test profile, skipped behind flags in
`tests/pages/test_page_activation_memory.cpp`:

- `COMPACT_DIAGNOSTICS_LAYOUT_LANDED`: the `diagnostics` page's longest values do not fit its rows.
  It needs a compact layout of its own (key over value, or taller rows).
- `COMPACT_FIELD_MAP_ASSET_LANDED`: the field map is converted for one page size, so a smaller page
  draws it scaled. It needs a second asset chosen per board at build time.

## Robot and Systemcore data

- **`MatchTime` has no topic.** `NT4MatchTime` exists, but no server seen so far publishes a match
  time. Find the topic on a server with FMS attached before wiring it; do not guess the name.
- **Robot and Driver Station logs** are not in the Saved log. Nothing on the Systemcore serves them.
- **CAN-FD bus pair layout** in the Hub's CAN data has not been observed.
- **Hub readouts not seen with real data:** a brownout, motor-controller banks, the 3.3 V rail under
  load, console and crash lines.

## Cameras

- Discover Limelight streams (`<name>_Stream` under `SmartDashboard/`). CameraServer and
  PhotonVision streams are discovered.
- A `camera` custom-page widget kind. Only one stream can decode at a time.
- Host names in a stream URL (only IPv4 literals work).
- A long, warm robot run at 250 MHz, and a camera next to busy NT4 traffic. The 250 MHz option
  stays opt-in until then.
- Do not retry a warning footer that shortens the video area: it never fixed the transition
  artifact and cost loop rate ([docs/internals/memory.md](docs/internals/memory.md)).

## Widgets and pages

- More readouts: a graph of one numeric topic, a gyro dial, a differential-drive diagram, a 3-axis
  accelerometer, Mechanism2d, command-scheduler state.
- Writable widgets: a `Step` field separate from `Decimals`, hold-to-confirm or undo for a dangerous
  toggle, a slider that writes an integer topic, a sorted option list, and a built-in page that
  uses one so the golden images cover it.
- Generate the topic parts of `docs/nt4-api.md` from a machine-readable source, as the page and
  widget tables already are.
- An FRC vendordep (Java, C++, maybe Python) with typed builders for pages and widgets.

## Boards

- The web flasher accepts only `amoled164` as `board_target`
  (`site/src/lib/flasher/manifest.ts`), so it cannot take another board's release.

## Build and CI

- `--fetch-toolchain` has not been run on a Mac, and Intel macOS is unsupported (Arm publishes no
  matching darwin-x86_64 archive).
- JPEGDEC has an upstream shift bug in `jpeg.inl` (a negative shift count for short codes), so
  UBSan's `shift` and `alignment` checks are off for `camera_jpeg.c`. The pin in `cmake/pins.cmake`
  is an untagged upstream commit taken for its overflow fixes; move it to the next tagged release
  and bench camera decode time when it does.

## Code health

- The scalar NT4 wrappers (the key-value trio, voltage, bandwidth, color, match time) still repeat
  a small `poll()`; they could share `NT4NumericGauge<Gauge>` as the bar and radial gauge do.
- A smaller topic-value union would free SRAM. Do it only if headroom needs it
  (`python scripts/report-memory.py`).
