# Scripts reference

Usage and options for the scripts under `scripts/`.

**Layout.**

- Scripts a contributor or team runs sit at the top level of `scripts/` (one line each in
  [scripts/README.md](../../scripts/README.md)), together with the modules they import.
- Bench, profiling and lab tools are in `scripts/dev/` (`page-soak.py`, `nt4-load-server.py`,
  `drive-bench-publisher.py`, `pc-profile.py`, `publish_streams.py`, `mjpeg-test-server.py`,
  `oversize-camera-server.py`).
- Everything that talks to a Systemcore over SSH, and the files that run on it, is in
  `scripts/systemcore/` (`systemcore_*.py`, `sniff_1740.py`). `systemcore_conn.py` there reads
  the connection settings (flags, then the environment, then `.env`; see `.env.example`).

Run each by its full path from the repo root, for example `python scripts/dev/pc-profile.py`.

## `scripts/build.py`

Builds the project in the standard `build/` directory. It configures through the `dev` preset in
`CMakePresets.json` (`release` with `--release`) and builds with the matching build preset, so
`cmake --preset dev && cmake --build --preset dev` produces the same image. It still passes every
cache variable on the command line, so a build directory configured another way is reset. A test
(`tests/scripts/test_cmake_presets.py`) keeps the presets' defaults equal to the script's. CMake
refuses `CMAKE_BUILD_TYPE=Debug` unless `CANARY_ALLOW_DEBUG=ON`, which `--build-type Debug` sets.

Usage:

```
python ./scripts/build.py
```

Optional clean build:

```
python ./scripts/build.py --clean
```

Pick the board with `--board <id>` (a directory under `src/boards/`; the default is the id in
`src/boards/default_board.txt`; `--board all` builds every board). Each board has its own build
directory: `build/` and `build-release/` for the default, `build-<id>/` and `build-release-<id>/`
for the others, whose images are named `canary-<id>.elf` and `.uf2`. `--board _template` is
accepted only so that CMake can say the template is not a board. `scripts/board_layout.py` knows
these names and the `canary-board.json` each build writes.

Build without the swipe animation (the default is on; pages then change instantly):

```
python ./scripts/build.py --page-transitions off
```

Build a firmware that never dims or turns off the AMOLED screen (the default is on; see
[Screen on / dim / off](gesture-tuning.md)):

```
python ./scripts/build.py --display-power off
```

Build the firmware that is distributed to users (see [Builds, releases and the web
site](../architecture.md#builds-releases-and-the-web-site)). It uses its own `build-release/`
directory, compiles debug-log text out, stages the UF2s in `dist/release/` (the default board only
unless `--board all`) and checks them for leftover log text. The distributed release itself comes
from `scripts/release.py` (see [Releasing](../releasing.md)).

```
python ./scripts/build.py --release
```

`--werror` (either build) sets `CANARY_WERROR`, which turns every warning in the project's own
sources (`src/`) into an error; LVGL, the SDK, lwIP, TinyUSB, FatFs and JPEGDEC are never
affected. CI passes it. The project's sources always build with `-Wall -Wextra
-Wdouble-promotion`, and a missing `switch` case, a missing `return` or a call to an undeclared C
function is an error with or without `--werror`.

## `scripts/setup-dev.py`

One-time developer setup. With no option it installs `scripts/requirements-dev.txt` (the pinned
formatter, linter and `pre-commit`), installs the git pre-commit hook (once per clone, shared by
every worktree), and finishes by printing the doctor report below (its exit code is still 0).

```
python scripts/setup-dev.py                    # install the tools and the hook, then the doctor report
python scripts/setup-dev.py --check            # only report whether the tools and the hook are in place
python scripts/setup-dev.py --doctor           # report every tool a build needs; changes nothing
python scripts/setup-dev.py --fetch-toolchain  # opt in: download the SDK, toolchain and picotool
```

`--doctor` prints one line per requirement: found version and location, or `missing` with the fix
for the current OS. Versions come from `versions.env`. It exits 1 only if a firmware-build
requirement is missing:

- Python 3.13 or newer.
- CMake 3.25 or newer (for `CMakePresets.json`).
- Ninja on `PATH`. One that only sits in the Pico extension's `~/.pico-sdk/ninja/` is reported as
  missing.
- `arm-none-eabi-gcc`, on `PATH`, in `PICO_TOOLCHAIN_PATH`, or in `~/.pico-sdk/toolchain/` with the
  extension's `pico-vscode.cmake` present. A different release than the pinned one is a warning.
- The Pico SDK at the pinned version with `lib/tinyusb` and `lib/lwip` populated (`PICO_SDK_PATH`,
  or `~/.pico-sdk/sdk/<version>`).

Recommended, never fatal: a host compiler (MSVC, found through `vswhere`, or gcc/clang), the
packages in `requirements.txt` and `requirements-dev.txt` at their pinned versions, and the git
hook. Optional: picotool and `paramiko` (Systemcore SSH scripts only). `scripts/build.py` runs the
CMake, Ninja and compiler checks (`scripts/toolchain_doctor.py`) before configuring.

`--fetch-toolchain` (`scripts/toolchain_fetch.py`) fetches whatever is missing under
`~/.pico-sdk/`:

- the Pico SDK (git clone of its tag, checked against the commit in `PICO_SDK_COMMIT`, then
  `lib/tinyusb` and `lib/lwip`);
- the Arm toolchain and picotool (archives checked against `ARM_TOOLCHAIN_SHA256_<PLATFORM>` and
  `PICOTOOL_SHA256_<PLATFORM>`).

A mismatch discards the download. While any needed value in `versions.env` is the placeholder
`PENDING` it refuses to start and downloads nothing. Platforms: Windows x64, Linux x64 and arm64,
macOS arm64 (Arm publishes no Intel macOS toolchain for 15.2.rel1; only the Linux x64 download URLs
are proven by CI). `--dry-run` prints the plan only. `--toolchain-home <dir>` installs under
`<dir>/.pico-sdk` instead of `~/.pico-sdk` and writes `<dir>/toolchain.env` (`PICO_SDK_PATH`,
`ARM_TOOLCHAIN_DIR`, `PICOTOOL_ROOT`). It does not install CMake or Ninja.

## `scripts/check-release-image.py`

Fails (exit 1) if a firmware image about to be distributed still contains debug-log text.
`build.py --release` runs it on the staged `.uf2` files, and you can run it by hand on any `.uf2` or
`.bin`:

```
python ./scripts/check-release-image.py dist/release/canary.uf2
```

It finds the log tags (`[NT4]`, `[PageManager]`, ...) used by log and `printf` calls and the
`boot_trace_mark()` labels in the source tree, then looks for each in the image (a tag followed by
a space; UF2 payloads are joined in address order, so a string split across two blocks is still
found). It also looks for build-machine paths: this checkout's path, the home directory,
drive-letter or `/Users/`/`/home/` paths. Run on a dev image it fails with the list, which shows
it is not passing vacuously. Exit 2 means an unreadable image or no tags found. Host-tested by
`tests/scripts/test_release_image.py` (run by `run-tests.py`).

## `scripts/boot-trace-decode.py`

Turns a release board's boot-trace code (`mk<file>:<line>`, as read from `dmesg`'s USB manufacturer string after a watchdog reboot) back into the source line and its neighbors. Needs the git revision the release was built from, because line numbers move:

```
python ./scripts/boot-trace-decode.py "usb 3-1.2: Manufacturer: mk2:260" --rev <tag>
```

Without `--rev` it reads the working tree. `--board <id>` picks the board the release was built for (default `src/boards/default_board.txt`): the file numbers come from `src/boards/<id>/boot_trace_files.txt`. See [Builds, releases and the web site](../architecture.md#builds-releases-and-the-web-site); host-tested by `tests/scripts/test_boot_trace_decode.py`.

## `scripts/list-boards.py`

Prints the boards (`src/boards/*/board.cmake`) with their `CANARY_BOARD_STATUS` as JSON; `--status supported` (or `experimental`) prints just the ids. CI's `boards` job feeds it to the firmware matrix: `supported` boards get the dev build, the release build, the leftover-log check and the headroom floor; `experimental` boards get a dev build and the floor in a separate job that may fail. No network, no build directory.

```
python ./scripts/list-boards.py --status supported
```

## `scripts/ci-changes.py`

Prints which CI jobs the files changed from `--base <rev>` to `HEAD` need, as `firmware=`,
`native=`, `site=` and `sanitize=` lines (`true` or `false`). They say whether the firmware
images, the host C/C++ suite and goldens, the web site and the sanitizer build (network-facing
code, the host tests and the build configuration) can be affected.

- Documentation, notes, examples and the site never reach the C/C++ jobs.
- Tests and `tools/` never reach the firmware build.
- The container files (`docker/`, `docker-compose.yml`, `.dockerignore`) reach no build (the Python
  tests check them).
- An empty or all-zero base (a new branch), a git failure or a change under `.github/` is `true`
  for all.

CI's `changes` job runs it with `--github-output` (appends the lines to `$GITHUB_OUTPUT`) and the
jobs it gates are skipped when it is `false`; a skipped job passes `CI passed`. Host-tested by
`tests/scripts/test_ci_changes.py`; the path lists are at the top of the script.

```
python ./scripts/ci-changes.py --base origin/master
```

## `scripts/report-memory.py`

Reports each board's main-SRAM usage and remaining headroom from its ELF, plus the RP2350
scratch-SRAM core0 stack window and linker reservations. The window distinguishes usable core0
capacity from the smaller amount the linker reserves; when the unused SDK core1 stack is disabled,
core0 can use both scratch banks. It also lists the largest main-SRAM BSS symbols, to make
dominant allocations visible.

Build first. The default reports the default board; `--board <id>` reports another one and
`--board all` every board. A board other than the default lives in
`<build-dir>-<id>/canary-<id>.elf`; its missing ELF is skipped with a note, while a missing
default ELF is an error.

- `--min-headroom BYTES` fails under a fixed floor.
- `--board-floor` fails under the board's own floor (`CANARY_BOARD_MIN_HEADROOM`, read from its
  `canary-board.json`; CI uses it).
- It warns when main-SRAM headroom is below 8 KiB, so check the result before adding persistent
  buffers.

Diagnostic builds may opt into stack watermarks and PC sampling with
`-DCANARY_STACK_WATERMARK=ON` and `-DCANARY_PC_SAMPLE=ON`. The sample count defaults to 512
(2 KiB) and can be set with `-DCANARY_PC_SAMPLE_COUNT=<count>`. The same settings are available
through `scripts/build.py --stack-watermark --pc-sample --pc-sample-count <count>`. Both options
are off by default.

Usage:

```
python ./scripts/report-memory.py
```

## `scripts/memory-map.py`

Shows **where** main SRAM goes, and measures what a memory change saved. `report-memory.py` says how much
headroom is left; this reads the build's linker map (`build/canary.elf.map`) and attributes every byte of main
SRAM to the object file that owns it, then rolls the objects up into named groups (display buffers, the NT4
topic table, the LVGL pool, code that runs from SRAM, USB/lwIP buffers, ...). The headroom figure comes from
`report-memory.py`, so the two always agree. The groups are `GROUP_RULES` at the top of the script: add a rule
when a subsystem gets a noticeable buffer. Build first (`python ./scripts/build.py`).

```
python ./scripts/memory-map.py                          # groups, kinds, top objects, top symbols
python ./scripts/memory-map.py --top 60 --symbols 40    # wider
python ./scripts/memory-map.py --board lcd147           # another board (`build.py --board lcd147` first)
python ./scripts/memory-map.py --json                   # the same report as JSON on stdout
python ./scripts/memory-map.py --save build/before.json # snapshot, then change something and rebuild ...
python ./scripts/memory-map.py --compare build/before.json   # ... headroom delta + per-group / per-object / per-symbol deltas
```

The shape of the map, the list of savings candidates (with where each constant lives and what
to check on the board) and the rules past savings settled are in
[docs/internals/memory.md](memory.md).
`tests/scripts/test_memory_map.py` (run by `run-tests.py`) covers the map parser, the grouping rules and the
compare logic.

## `scripts/canary_devices.py`

Not run on its own. `publish-page.py`, `trigger-bootsel.py` and `dev/page-soak.py` import it to find
boards on an NT4 server, by Device ID, from those that publish a `Status/` topic, so an ID that only robot
code writes to does not count.

## `scripts/trigger-bootsel.py`

Reboots a running, NT4-connected board into USB BOOTSEL mode over NT4, instead of a press of the
BOOT button. It publishes `/Canary/BootselMode = true`, or with `--device <id>` that board's own
`/Canary/Devices/<id>/BootselMode` (see [docs/nt4-api.md](../nt4-api.md)'s
"Remote BOOTSEL entry" section and `src/bootsel/bootsel_trigger.h`), waits for the mass-storage
drive to mount on this computer, then un-publishes the topic. Needs `pyntcore`
(`scripts/requirements.txt`).

Usage:

```
python ./scripts/trigger-bootsel.py --host <nt4-server-ip>
```

With [more than one board](../nt4-api.md#more-than-one-canary), pass `--device <id>` for one board or
`--all` for every board. With neither, and two or more boards on the server, the script refuses and
lists their ids.

`--host` is the NT4 *server* the board connects to (the robot or Systemcore address, or
`127.0.0.1` for a local WPILib sim), not the board's own address. It works only on a development
build that is connected to NT4; a release build ignores the topic. Otherwise press the BOOTSEL
button. `--port`, `--connect-timeout` and `--drive-timeout` adjust the rest.

## `scripts/flash-bootsel.py`

Loads the latest firmware into a board that is already in USB BOOTSEL mode (whether it got there via `trigger-bootsel.py` or a physical button press).

Usage:

```
python ./scripts/flash-bootsel.py --board <id>
```

`--board` names the board; without it a single UF2 on disk is used, and if more than one board has one the script refuses to guess and asks for `--board`. It also refuses a build directory whose `canary-board.json` says it was built for a different board than the one asked for (a wrong-board image leaves the screen dark behind a clean boot log). `--release` flashes the staged image from `dist/release/` instead of the dev build in `build/`. The BOOTSEL drive is found by volume label (Windows), mount point (Linux) or `/Volumes/<label>` (macOS); with no drive it falls back to `picotool`, taken from `PATH` first and then from the pinned version under `~/.pico-sdk/picotool/`. This script is intended to be used after the board is confirmed to be in BOOTSEL mode.

## `scripts/validate-usb-ethernet.py`

Performs host-side checks for a successfully enumerated USB Ethernet adapter.

Usage:

```
python ./scripts/validate-usb-ethernet.py
```

This script checks for the presence of a USB Ethernet adapter and prints the relevant network interface information so the developer can confirm the Board is visible to the host OS.

## `scripts/host-check.py`

Quick host connectivity check for a connected USB Ethernet adapter — identifies the board's own USB network adapter (`scripts/usb_adapter.py`'s shared heuristic), then actually pings the board itself (taking its address as the first one in the `/29` the board leased that adapter, since the firmware deliberately advertises no DHCP gateway) rather than just checking that some adapter enumerated.

Usage:

```
python ./scripts/host-check.py
```

This script is intended for manual validation after the board is enumerated. It runs on Windows (PowerShell), Linux (`ip`, `ping`) and macOS (`networksetup`, `ifconfig`, `ping`; not yet run on a real Mac); any other system exits `1` with a message. Exit code: `0` board reached, `1` no USB-like adapter found, `2` adapter found but the board never answered.

## `scripts/nt4-handshake-check.py`

Stands in for a NetworkTables 4 server: listens on a given host and port, accepts the WebSocket
upgrade, and prints whatever the RP2350 sends. Use it to validate the NT4 client against a real
WebSocket handshake without a full robot program.

Usage:

```
python scripts/nt4-handshake-check.py --host <this-computer-on-the-board-link> --port 5810
```

## `scripts/nt4-client.py`

Acts as a second NT4 client against a live NetworkTables 4 server (a robot program, a WPILib
simulation, or any other NT4 server). It is built on `pyntcore` (RobotPy's official `ntcore`
bindings), not a reimplementation of the wire protocol, so it can sit alongside the board on the
same server and close the loop on testing: publish values the board subscribes to and watch it
react, or subscribe to values the board publishes. Subcommands:

- `list`: discover topics under a prefix
- `get`: read one topic's current value
- `set`: publish a value
- `watch`: print live value updates

See the `nt4-client` Claude Code skill for the fuller workflow.

Usage:

```
python scripts/nt4-client.py --host 127.0.0.1 list
python scripts/nt4-client.py --host 127.0.0.1 set /FMSInfo/IsRedAlliance true --type boolean
python scripts/nt4-client.py --host 127.0.0.1 watch /Canary/Devices/<id>/Status/DebugLog --duration 15
```

Requires `pip install -r scripts/requirements.txt` (`pyntcore`).

## `scripts/publish-page.py`

Validates and publishes [custom pages](../custom-pages.md). Each `FILE` is one page document (its
key is the file's stem, or `--key`). Before anything is published, the script checks it against
the same rules the board applies: `docs/nt4-pages.schema.json`, plus the cross-field rules a schema
cannot say (cells inside the grid, no overlap, `min < max`, byte limits). It then publishes the
page as the string topic `/Canary/Pages/<key>` and prints each connected board's verdict from its
`Status/Pages`. With `--device <id>` it publishes under that board's own topics, and `--activate`,
`--remove` and `--status` act on that board only. `publish-page.py`, `trigger-bootsel.py` and
`dev/page-soak.py` find the boards through `scripts/canary_devices.py`. Problems print as `file: path: reason`, the same shape as the board's own
status text.

```
python scripts/publish-page.py --check examples/pages/*.json            # offline validation only
python scripts/publish-page.py --host 127.0.0.1 examples/pages/CanDemo.json --activate
python scripts/publish-page.py --host 127.0.0.1 --watch my_page.json     # republish on save
python scripts/publish-page.py --host 127.0.0.1 --status                 # Info, PageKeys, CurrentPage, Pages
python scripts/publish-page.py --host 127.0.0.1 --remove my_page
```

The process stays running (`--hold N` seconds, or until Ctrl-C) because a topic only exists while
its publisher is connected. `--retained` makes the server keep the page after the script exits
(remove it with `--remove KEY`). Requires `pip install -r scripts/requirements.txt` (`pyntcore`,
`jsonschema`). See the `canary-custom-pages` Claude Code skill for the full design-a-page
workflow.

## `scripts/build-ipk.py`

Builds the Systemcore package that serves the page builder and the docs (`ipk/`: control files, systemd units,
`serve.py`, `radio-forward.sh`) from the built site: `python scripts/build-ipk.py [--dist site/dist] [--out dist/ipk]
[--version X.Y.Z]` (version defaults to `VERSION`). It also writes `<ipk>.sha256` and, with the
release key (`--key` or `CANARY_RELEASE_KEY`), `<ipk>.sha256.sig` (needs `cryptography`). It is
pure Python (writes the `ar`/tar itself, so no `ar`, `yq` or `opkg-build`) and reproducible, and
it refuses a site built without the page builder module or the docs and their search index. Tests: `tests/scripts/test_build_ipk.py`.

## `scripts/gen-api-docs.py`

Renders the page-field, widget-field and per-kind tables in `docs/nt4-api.md` (between its `<!-- schema:...:begin/end -->` markers) from `docs/nt4-pages.schema.json`, so the doc cannot drift from the schema; `--check` only reports, and `tests/scripts/test_api_docs.py` runs it.

## `scripts/udp-log-listen.py`

Listens for and prints the board's live debug log (see [the debug log](debug-log.md)). It needs no
physical UART capture; it works as long as the host is reachable over the same USB-Ethernet link
the board uses for NT4.

Usage:

```
python scripts/udp-log-listen.py --port 6810
```

Options:

- `--bind`: address to listen on (default `0.0.0.0`).
- `--out FILE`: the full stream goes to this file (default `logs/udp-log-<timestamp>.log` under
  the repo root).
- `--grep REGEX`: print only matching lines; the file still gets everything.
- `--keep-logs N`: prune the default log files to the newest N (default 20; 0 keeps all).

Each printed line is prefixed with the listener's own receive timestamp, ahead of the firmware's
own sequence number.

## `scripts/dev/pc-profile.py`

Summarizes a captured log from a `CANARY_PC_SAMPLE=1` build (see [the debug log](debug-log.md)): the share of CPU samples per function and per object file, whether each runs from flash (`F`) or SRAM (`R`), and samples per KB of code (what `ld/default_text_excludes.incl.in` is chosen by).

```
python scripts/dev/pc-profile.py profile.log --rounds 2-10
```

Practical notes:

- Build the image in a separate dir (`cmake -S . -B build/prof-pc -DCANARY_PC_SAMPLE=ON
  -DCANARY_PC_SAMPLE_COUNT=512`) and pass that dir's `--elf`.
- Keep the image's `report-memory.py` headroom above about 1.1 KB. The buffers come out of the C
  heap, and an image with less may not boot
  ([gotchas.md](gotchas.md#never-flash-a-profiling-image-with-under-11-kb-headroom)).
- Drive the Swerve page with `scripts/dev/drive-bench-publisher.py <nt4-host> <rate-hz>
  <seconds>`. The board subscribes at `periodic:0.033`, so rates above ~30 Hz load it the same.

The script needs the profiled image's ELF and linker map (default `build/canary.elf` and
`build/canary.elf.map`); `--elf` and `--map` point elsewhere. `--rounds` skips sample rounds from
before the workload started, and `--top` sets the rows per table. It needs `arm-none-eabi-nm` on
`PATH` or under `~/.pico-sdk/toolchain`.

## `scripts/systemcore/systemcore_hotplug_fix_apply.py` / `scripts/systemcore/systemcore_hotplug_fix_rollback.py`

Installs (or removes), over SSH, the udev-rule fix for the Systemcore's hot-plug IP-assignment
limitation (see [USB and networking](../architecture.md#usb-and-networking)). Check that it applies
first: a Board the image renames `ethadaptN` never needs it (the `systemcore-remote` skill explains). Needs
`paramiko` (`scripts/requirements.txt`).

Usage:

```
python scripts/systemcore/systemcore_hotplug_fix_apply.py
python scripts/systemcore/systemcore_hotplug_fix_rollback.py
```

Both accept `--host`/`--user`/`--password`/`--hostkey` overrides; see `--help`.

## `scripts/systemcore/systemcore_radio_forward_apply.py` / `scripts/systemcore/systemcore_radio_forward_rollback.py`

Over SSH, add (or remove) one narrow Systemcore firewall rule chain so a USB- or WiFi-attached board can reach the FRC radio's HTTP status endpoint (`--radio-ip`; `--no-e2e-test` skips the end-to-end check). Same connection options as the hot-plug scripts. The rule covers USB network adapters (`ethadaptN` or `usbN`) and the WiFi AP. Run apply again over an older install to update its rules. The [Systemcore package](#scriptsbuild-ipkpy) installs its own, wider rules, so a robot with the package does not need this. The script does not bring back the Radio page, which the board shows only with the package.

## `scripts/systemcore/sniff_1740.py`

Runs on the Systemcore as root: a passive `AF_PACKET` capture that prints both directions of TCP port 1740 (the Driver Station's channel) with flags and payload bytes, for an image with no tcpdump. It makes no connection of its own; the port is one constant for any other. Usage is in its docstring and the `systemcore-remote` skill.

## `scripts/dev/mjpeg-test-server.py`

Serves an MJPEG stream the way a robot camera server does, on port 1181 (WPILib
`CameraServer`'s default) and every path. See [Cameras and
core1](../architecture.md#cameras-and-core1) for how the board discovers a stream. Sources:

- `--camera NAME` passes a USB camera's own MJPEG frames through ffmpeg untouched (`--size WxH`
  picks the capture mode; `--reencode --out-size WxH --quality Q` re-encodes instead). Needs
  `ffmpeg` on `PATH`.
- `--dir DIR --fps N` loops a folder of JPEGs at a fixed rate.

## `scripts/dev/oversize-camera-server.py`

Run on a Systemcore, serves frames padded to 30 KB (`big`), alternating 30 KB and normal (`mixed`), or 14 KB (`fit`) from a real camera frame, to exercise the camera page's skipped-frame warning. `python3 oversize-camera-server.py PORT MODE SECONDS`; the file's docstring has the NT4 entries that make the board show it as a `Cam:<name>` page.

## Other bench tools in `scripts/dev/`

Each prints its usage with `--help`, and each needs `pyntcore` (`scripts/requirements.txt`).

| Script | What it does |
| --- | --- |
| `page-soak.py` | Acts as the robot: publishes more and more custom pages of live widgets, switches through them, and reads the Board's debug log to find where it degrades. With more than one board connected, `--device <id>` picks whose status is read (soak one board at a time). |
| `nt4-load-server.py` | An NT4 server that publishes `--pages` custom pages of `--widgets` widgets each, to load the Board. |
| `drive-bench-publisher.py` | Publishes CTRE-style `/DriveState` pose, speeds and module states at a fixed rate: `HOST RATE_HZ DURATION_S`. |
| `publish_streams.py` | Announces or removes a camera under `/CameraPublisher`: `<host> <camera> <live\|gone> [hold_s] [url]`. |

## `scripts/jpeg-fixtures-to-c.py`

Bakes a folder of JPEGs into a C source for the on-device decode bench (`src/camera/camera_bench.cpp`). Run by CMake when the firmware is configured with `-DCANARY_CAMERA_BENCH_FIXTURES=<dir>` (a set is in `tools/camera_bench/fixtures/`); the bench decodes each fixture on core1 at 1/1, ½ and ¼ and logs `[cambench]` timings over UDP.

## `scripts/syntax-check.py`

Reruns the recorded compile command of every firmware source (`src/`) from `build/compile_commands.json` with `-fsyntax-only`, in parallel, and prints only the failures (exit 1 if any). Needs one prior `python scripts/build.py` to create `compile_commands.json`, and the toolchain on `PATH` as for the build. Useful for a fast correctness check when the full build is broken.

Usage:

```
python scripts/syntax-check.py                   # all firmware sources
python scripts/syntax-check.py src/nt4/foo.c     # only these files
python scripts/syntax-check.py --build-dir build-release
```

## `scripts/run-tests.py`

Runs the standard-library Python tests and builds and runs the host-side unit tests under
`tests/` (see [Unit tests](testing.md#unit-tests)). The Python tests are every
`tests/scripts/test_*.py`, found by `python -m unittest discover` (the run prints how many files
it found), so a new file needs no registration. A test that needs an optional dependency should
skip itself with `unittest.skipUnless` and a reason. CI runs the same command, so the local and CI
sets are equal. `scripts/fs_util.py` holds `force_rmtree`, shared by `build.py`, `run-tests.py` and
`render-preview.py`.

Usage:

```
python ./scripts/run-tests.py
```

Optional clean build:

```
python ./scripts/run-tests.py --clean
```

The tests are configured, built and run through the `host-tests` presets in
`tests/CMakePresets.json`. Options:

- `--python-only`: only the behavior-linkage audit and the Python tests (no CMake, no C/C++
  build; CI's `Python tests` job). `--skip-python` does the opposite and skips them.
- `--verbose`: stream the cmake and ctest output. Otherwise the full log is
  `tests/build/run-tests.log`.
- `--werror`: every compiler warning in the tests and the sources they build is an error
  (`CANARY_WERROR`; CI passes it on Linux with GCC; MSVC's `/WX` is not checked in CI). A
  `switch` over an enum that misses an enumerator fails the build either way
  (`-Werror=switch`, `/we4062`).
- `--sanitize`: build and run the ctest suite under AddressSanitizer and UndefinedBehaviorSanitizer
  (`CANARY_SANITIZE`, the `host-tests-sanitize` preset, own folder `tests/build-san/`). It needs
  GCC or Clang, so Linux or macOS; with MSVC CMake stops with a message. It skips the Python tests
  and the golden check (a sanitizer changes neither) and cannot be combined with `--golden`. UBSan
  findings are fatal (`-fno-sanitize-recover=undefined`). CI runs it as `host-tests-sanitize` with
  Clang.
- `--golden`: also run the golden-image pixel check after the unit tests. Opt-in, because it builds
  the LVGL preview renderer (see [Golden-image regression
  tests](testing.md#golden-image-regression-tests)).

## `scripts/run-fuzz.py`

Builds and runs the libFuzzer harnesses in `tests/fuzz/` (see [Fuzzing](testing.md#fuzzing)). It needs Clang
on `PATH` (and exits 2 with a message without it); CI runs it in `.github/workflows/fuzz.yml`.

```
python ./scripts/run-fuzz.py                                  # every harness, 60 s each
python ./scripts/run-fuzz.py --seconds 3600 fuzz_page_def     # one harness for an hour
python ./scripts/run-fuzz.py --list                           # the harness names
python ./scripts/run-fuzz.py --replay tests/fuzz/crashes/fuzz_page_def-crash-<hash>   # re-run one input
```

It configures the `host-fuzz` preset into `tests/build-fuzz/`, builds the requested harnesses,
writes the seed corpus to `tests/build-fuzz/seeds/`, keeps what libFuzzer learns in
`tests/build-fuzz/corpus/<harness>/`, and puts crash, timeout and out-of-memory inputs in
`tests/fuzz/crashes/` (ignored by git). Per harness it prints the executions, executions per
second and coverage from libFuzzer's final stats; a crash makes the exit status 1. `--no-build`
runs what is built, `--clean` deletes `tests/build-fuzz/` (and the corpus).

## `scripts/golden-images.py`

Golden-image (pixel) regression gate for the on-device pages: see
[Golden-image regression tests](testing.md#golden-image-regression-tests).

```
python ./scripts/golden-images.py check                  # render all, compare to tests/golden/ (exit 1 on mismatch)
python ./scripts/golden-images.py update [--only NAME..] # accept an intended change
python ./scripts/golden-images.py list                   # the golden set and which goldens exist
python ./scripts/golden-images.py determinism            # two renders must be byte-identical
python ./scripts/run-tests.py --golden                   # the unit tests, then the golden check
```

## `scripts/format.py`

Formats or checks the repo's code: C and C++ with clang-format, Python with ruff, and LF line endings. CI
and the pre-commit hook run `--check`. The tool versions are pinned in `scripts/requirements-dev.txt`, and the
script stops with the versions it found if they differ.

```
python ./scripts/format.py                  # fix what can be fixed in place, report the rest
python ./scripts/format.py --check          # change nothing; exit 1 listing what needs fixing (CI)
python ./scripts/format.py path/a.cpp ...   # only these files (what the pre-commit hook passes)
```

## `scripts/render-preview.py`

Builds `tools/lv_preview` with the host's own compiler and renders the dashboard with sample values into a
BMP (`tools/lv_preview/build/preview.bmp`), without a board. It uses the host compiler CMake finds (MSVC on
Windows), not the ARM cross toolchain. `--clean` rebuilds; an optional argument names the output file. `--scene <name>` picks another scene (`--help` lists them). `--profile compact` renders at 320x172 into `tools/lv_preview/build-compact/` (ad hoc, never a golden).

```
python ./scripts/render-preview.py
```

## `scripts/widget-sizes.py`

Contact sheets of one widget kind at many grid footprints, in both orientations, so a widget's behavior across
sizes can be reviewed at a glance. Output is in `tools/lv_preview/build/`.

```
python ./scripts/widget-sizes.py bool num str          # sheets for those kinds
python ./scripts/widget-sizes.py --all                 # every kind
python ./scripts/widget-sizes.py num --sizes 4x1 8x2   # chosen spans only
```

## `scripts/gen-builtin-pages.py`

Generates `src/pages/page_registry.cpp` (the built-in page table) from `src/pages/builtin/*.json`. Never edit
the generated file: change the JSON and run the script, and the [golden images](testing.md) are the gate. A
built-in page is the same shape as a custom page plus `comment`, `hidden` and the widget kinds only firmware
pages use (see [docs/nt4-api.md](../nt4-api.md#custom-pages)).

```
python ./scripts/gen-builtin-pages.py
```

## `scripts/convert-field-image.py`

Converts WPILib's 2026 field image (`src/img/field26.png`, WPILib's `2026-rebuilt.png`) into the C
array the Field page draws, already at the page's exact size (the Board has no PNG decoder and no
filesystem, so the picture is compiled into flash). It crops the 4196x2035 image to the playing
field plus an equal margin (118 px, the smallest of WPILib's uneven four) using the geometry in
WPILib's `2026-rebuilt-welded.json`, then downscales it to the draw width; the field size, scale and
margin in the generated header are derived from that geometry. Run it again whenever the Field
page's draw size changes; `test_page_activation_memory` fails if the asset is stale.

```
python ./scripts/convert-field-image.py --input field26.png --width <draw width>
```

## `scripts/build-pagebuilder-wasm.py`

Builds the web page builder's WebAssembly module from `tools/pagebuilder/` into `site/public/pagebuilder/`: the
firmware's strict page parser and its real page code, compiled with Emscripten ([ADR
0013](../adr/0013-the-page-builder-runs-the-firmware-as-webassembly.md)). It uses a local `emcc` when one is on
`PATH` and otherwise the pinned emsdk Docker image. The output is built, never committed.

```
python ./scripts/build-pagebuilder-wasm.py [--clean]
```

## `scripts/release.py`

The one-command release pipeline (`check`, `bump`, `build`, `verify`, `notes`, `tag`). The procedure, the
signing key and the checks are in [docs/releasing.md](../releasing.md).

```
python ./scripts/release.py check
```

## `scripts/release-sign.py`

Signs a release manifest with the Ed25519 release key and writes `manifest.sig`. The private key is read
from `--key` or the `CANARY_RELEASE_KEY` environment variable (a path to a PEM file) and never from the
repository; `--generate-key PATH` makes one outside the repo, and `--verify` checks an existing signature.
`release.py build` calls it; see [docs/releasing.md](../releasing.md).

```
python ./scripts/release-sign.py --generate-key PATH
python ./scripts/release-sign.py [--manifest dist/release/manifest.json] [--key PATH]
```

## `scripts/check-docs.py`

Runs only the documentation checks, quickly and with no build: the docs use the words in
[CONTEXT.md](../../CONTEXT.md) and not the ones it retires, `CONTEXT.md` still quotes names the code has,
the [ADR index](../adr/README.md) is complete and the paths the records cite exist, dated sentences have not
crept into prose (a ratchet in `tests/scripts/test_prose_dates.py`), and every relative link resolves. The
same tests run inside `run-tests.py`; the pre-commit hook runs this script when a Markdown file changes.

```
python ./scripts/check-docs.py
```

## `scripts/check-behavior-links.py`

Audits the link between [docs/internals/behavior.md](behavior.md)'s behavior IDs and the host
tests that prove them. Each test source carries `// BEHAVIOR: ID, ID` tags (whole-file when the
file covers one behavior, per-case when it covers many). The script checks that every tag names a
real docs/internals/behavior.md row, that every row whose Tests cell claims a test actually has
one, and that the cell and the tags agree. `run-tests.py` runs it (and regenerates the CTest
labels) before every build, so a test added without updating its row, or deleted without removing
the claim, fails the suite.

Usage:

```
python ./scripts/check-behavior-links.py            # audit (exit 1 on drift)
python ./scripts/check-behavior-links.py --coverage # print ID -> tests table
python ./scripts/check-behavior-links.py --write-labels  # regen tests/behavior_labels.cmake
```

The tags also become CTest `LABELS`, so you can run every test that proves one behavior:

```
ctest --test-dir tests/build -C Debug -L CAM-DISC-008   # run them
ctest --test-dir tests/build -C Debug -N -L CAM-DISC    # just list them
```

