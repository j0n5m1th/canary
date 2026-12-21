# Developing Canary

How to build, test and change the firmware. When you need to know how the pieces fit together,
[architecture.md](architecture.md) explains it; you do not have to read it before you start. Before
a firmware change, skim the rules that are easy to break in
[internals/gotchas.md](internals/gotchas.md).

Terms: a **host test** runs on your computer, not on the board. **BOOTSEL** is the RP2350's
built-in firmware-loading mode, where the board appears as a USB drive and accepts a `.uf2` file.
**NT4** (NetworkTables 4) is the protocol robot programs use to share values.

## Set up

### Smallest setup for your change

You do not need everything below for every change. Pick the row for yours. Each needs Git, a clone
of the repository and Python 3.13, and every command runs from the repository root.

| Your change | Install | Run before the pull request |
| --- | --- | --- |
| Docs only (`*.md`, `docs/`, `CONTEXT.md`) | Nothing more: the doc checks use only Python's standard library and Git | `python scripts/check-docs.py` |
| Python scripts only (`scripts/*.py`, `tests/scripts/`) | `pip install -r scripts/requirements.txt`, then `python scripts/setup-dev.py` (the pinned formatter and the commit hook) | `python scripts/run-tests.py --python-only`, then `python scripts/format.py --check` |
| Firmware, host tests or anything else | Docker only, or the full setup below | `docker compose run --rm firmware` and `docker compose run --rm test` ([in a container](#or-build-and-test-in-a-container)), or [Check that it works](#check-that-it-works) |

`check-docs.py` runs the documentation checks (glossary words, links, the docs map, 100-column
prose) in a few seconds. `run-tests.py --python-only` runs the behavior-linkage audit and every
`tests/scripts/test_*.py`, the doc checks included, with no C/C++ build; it is what CI's
`Python tests` job runs. Which checklist items such a change can skip is in
[Before you open a pull request](#before-you-open-a-pull-request).

### Quick setup by operating system

Clone the repository (your fork, if you plan to send a pull request), then follow your system's
steps. Run every command from the repository root. Afterwards
`python scripts/setup-dev.py --doctor` lists anything still missing, with the fix for your OS, and
[Check that it works](#check-that-it-works) runs the build and the tests once. The sections after
these steps explain each piece.

**Windows (10 or 11, x64)**

1. Install [Git for Windows](https://git-scm.com/download/win), [Python 3.13](https://www.python.org/downloads/windows/)
   (tick "Add python.exe to PATH") and [CMake](https://cmake.org/download/) 3.25 or newer.
2. Install [Visual Studio Build Tools](https://visualstudio.microsoft.com/downloads/) with the "Desktop development
   with C++" workload (the host tests and golden images use MSVC).
3. Install [VS Code](https://code.visualstudio.com/) and the Raspberry Pi Pico extension (the workspace recommends
   it). The extension installs the Pico SDK, the Arm toolchain, picotool and Ninja under `%USERPROFILE%\.pico-sdk`,
   where the build finds them; its "Import Project" step is not needed. Without VS Code, run
   `python scripts/setup-dev.py --fetch-toolchain` for the SDK, toolchain and picotool and install Ninja yourself
   (`winget install Ninja-build.Ninja`).
4. Run the commands in Git Bash or PowerShell: `pip install -r scripts/requirements.txt`, then
   `python scripts/setup-dev.py`, then `python scripts/build.py`.

**Linux (x86-64 or arm64; the commands are for Ubuntu or Debian)**

1. `sudo apt install git build-essential cmake ninja-build libusb-1.0-0-dev python3 python3-venv python3-pip`.
   The build needs Python 3.13 and CMake 3.25 or newer: if your release ships older ones, install them with
   [uv](https://docs.astral.sh/uv/) (`uv python install 3.13`) and Kitware's CMake apt repository or `pip install cmake`.
2. Make a Python 3.13 virtual environment outside the repository, so that `python` means Python 3.13
   (activate it again in every new shell): `python3.13 -m venv ~/.venvs/canary` (with uv:
   `uv venv --seed --python 3.13 ~/.venvs/canary`), then
   `. ~/.venvs/canary/bin/activate && pip install -r scripts/requirements.txt`.
3. `python scripts/setup-dev.py --fetch-toolchain` downloads the Pico SDK, the Arm toolchain and picotool into
   `~/.pico-sdk` and verifies their hashes. Export what the build reads (the same three variables CI sets):

   ```bash
   export PICO_SDK_PATH="$HOME/.pico-sdk/sdk/2.3.0"
   export PATH="$HOME/.pico-sdk/toolchain/15_2_Rel1/bin:$PATH"
   export CMAKE_PREFIX_PATH="$HOME/.pico-sdk/picotool/2.3.0"
   ```

   (Put them in `~/.profile`; the versions are the ones in `versions.env`.)
4. `python scripts/setup-dev.py`, then `python scripts/build.py`.
5. To flash, see [Flash a board](#flash-a-board). `flash-bootsel.py` copies to the BOOTSEL drive your desktop
   mounts; its picotool fallback talks to the USB device directly and may need `sudo` or a udev rule.

**macOS (Apple silicon; `--fetch-toolchain` does not support Intel Macs)**

1. Install the Xcode Command Line Tools (`xcode-select --install`) and [Homebrew](https://brew.sh/), then
   `brew install cmake ninja python@3.13 git libusb`.
2. The same virtual environment as Linux:
   `python3.13 -m venv ~/.venvs/canary && . ~/.venvs/canary/bin/activate && pip install -r scripts/requirements.txt`.
3. `python scripts/setup-dev.py --fetch-toolchain` and the same three `export` lines as Linux (in `~/.zprofile`).
4. `python scripts/setup-dev.py`, then `python scripts/build.py`.

The web site and page builder (`site/`) need Node 22 on any system; see [../site/README.md](../site/README.md).

### The tools in detail

The versions are the ones `versions.env` and `CMakeLists.txt` pin (CI reads them through `.github/actions/fetch-toolchain`).

| Tool | Version | Used for | Windows | Linux | macOS |
| --- | --- | --- | --- | --- | --- |
| Git | any | Cloning, the commit hook | Git for Windows | package manager | package manager |
| Python | 3.13 | Every script and the Python tests | python.org | package manager | package manager |
| CMake | 3.25 or newer | Firmware and host-test builds (`CMakePresets.json` is schema version 6; `CMakeLists.txt` itself needs 3.17) | cmake.org | package manager | package manager |
| Ninja | any | The firmware build (the `dev` and `release` presets use the Ninja generator) | The Pico VS Code extension installs 1.13.2 | `ninja-build` | package manager |
| Pico SDK | 2.3.0 | RP2350 support, TinyUSB, lwIP | See below | See below | See below |
| Arm GNU toolchain | 15.2.rel1 | Compiles the firmware | The Pico VS Code extension installs it | arm.com download | arm.com download |
| picotool | 2.3.0 | Loading firmware when no BOOTSEL drive mounts | The extension installs it | CI downloads it from raspberrypi/pico-sdk-tools | same |
| Host C/C++ compiler | MSVC (Windows), GCC (Linux) | Host tests, golden images | Visual Studio Build Tools | `build-essential` | Apple clang (Xcode Command Line Tools); CI has no macOS leg, so macOS is unchecked |
| libusb 1.0 | any | Installed by `release.yml` on Linux | n/a | `libusb-1.0-0-dev` | `brew install libusb` (picotool uses it to reach the board) |

Needed only for the web site and the page builder:

| Tool | Version | Used for |
| --- | --- | --- |
| Node.js and npm | 22 | `site/` typecheck, tests and build |
| Docker, or a local Emscripten (`emcc`) | the image pinned in `scripts/build-pagebuilder-wasm.py` | Building the page builder's WebAssembly module |
| Playwright's Chromium | installed by `npx playwright install chromium` | `npm run test:e2e` |

**How the build finds the SDK.** `CMakeLists.txt` includes `~/.pico-sdk/cmake/pico-vscode.cmake`
when it exists. The Raspberry Pi Pico extension for VS Code installs that file, and it locates the
SDK 2.3.0, the toolchain and picotool under `~/.pico-sdk`. Without the extension:

- Set `PICO_SDK_PATH` to a Pico SDK 2.3.0 checkout whose `lib/tinyusb` and `lib/lwip` submodules
  are initialized.
- Put the Arm toolchain's `bin` directory on `PATH`.
- Set `CMAKE_PREFIX_PATH` to the folder that holds picotool.

CI does exactly this on Linux. If `scripts/build.py` cannot find `ninja` or the compiler, add them
to `PATH`. With the extension's layout in Git Bash on Windows:

```
PATH="$HOME/.pico-sdk/ninja/v1.13.2:$HOME/.pico-sdk/toolchain/15_2_Rel1/bin:$PATH" python scripts/build.py
```

**Check what is missing.** `python scripts/setup-dev.py --doctor` prints one line per requirement
(Python, CMake 3.25 or newer, Ninja, the Arm toolchain, the Pico SDK, a host compiler, the Python
packages, picotool, the git hook): what it found and, for anything missing, the fix for your OS. It
changes nothing. It exits non-zero only when something a firmware build needs is missing (CMake,
Ninja on `PATH`, the Arm toolchain, the Pico SDK at the pinned version); the host compiler,
packages, hook and picotool are reported but never fail it. `scripts/build.py` runs the same check
first and points back at the doctor.

`python scripts/setup-dev.py --fetch-toolchain` downloads the SDK, toolchain and picotool into
`~/.pico-sdk/` (the Pico extension's layout) and verifies a SHA-256 for each archive and the SDK's
commit hash. It supports Windows x64, Linux x64 and arm64, and macOS arm64 (Arm's 15.2.rel1
toolchain has no Intel macOS archive). It is opt-in, never run by the plain command, and refuses to
start on a platform whose pins in `versions.env` are still the placeholder `PENDING`. It does not
install Ninja or CMake.

CI and the release workflow fetch the same tools with `.github/actions/fetch-toolchain` (GitHub-hosted
Linux, x86-64 or ARM64; developers use `--fetch-toolchain`). It reads the versions and pins from
`versions.env` and verifies each download against them. The pins and the SDK commit are real, so it
enforces them; for a `PENDING` pin it would still fetch but print a `::warning::` that the download
is unverified. Every action in the workflows is pinned to a full commit SHA (a test enforces it);
Dependabot (`.github/dependabot.yml`) proposes bumps weekly.

**Presets.** `CMakePresets.json` names the supported firmware configurations, and
`tests/CMakePresets.json` the host tests. `python scripts/build.py` and `python scripts/run-tests.py`
configure through them, so a plain CMake command gives the same result:

| Preset | Folder | Same as |
| --- | --- | --- |
| `dev` | `build/` | `python scripts/build.py` |
| `release` | `build-release/` | `python scripts/build.py --release` (that script also stages the UF2s and checks the image) |
| `host-tests` (run from `tests/`) | `tests/build/` | `python scripts/run-tests.py` |
| `host-tests-sanitize` (run from `tests/`) | `tests/build-san/` | `python scripts/run-tests.py --sanitize` (GCC or Clang only) |
| `host-fuzz` (run from `tests/`) | `tests/build-fuzz/` | `python scripts/run-fuzz.py` (Clang only) |

```
cmake --preset dev
cmake --build --preset dev
```

VS Code's CMake Tools extension is told not to use the presets (`.vscode/settings.json`), because the
Pico extension drives it with its own kit. A configure that asks for `CMAKE_BUILD_TYPE=Debug` stops
with an error (see [Build, test, flash](#build-test-flash) for why).

**The Python packages and the hook.** `pip install -r scripts/requirements.txt` installs what the
scripts and host tests import (`pyntcore`, `Pillow`, `jsonschema`, `cryptography`, `paramiko`).
`python scripts/setup-dev.py` installs the pinned formatter and linter (`clang-format`, `ruff`,
`pre-commit`) and a git pre-commit hook that formats the files you commit.
`python scripts/setup-dev.py --check` reports whether both are in place and changes nothing. The
first host-test build downloads LVGL and Unity with CMake `FetchContent`, so it needs network
access.

### Check that it works

Run these once after setting up. Neither needs a Board.

```
python scripts/build.py
```

```
python scripts/run-tests.py --golden
```

The build ends with a line starting `OK: build` and leaves `build/canary.uf2`. The tests end with
`OK: golden images`. If either fails, `python scripts/setup-dev.py --doctor` names what is missing.

### Or build and test in a container

To skip installing the toolchain, use the Docker Compose services, which hold every tool at the
pinned versions (Docker is the only prerequisite): `docker compose run --rm firmware` builds and
`docker compose run --rm test` tests. A container cannot reach the board over USB, so flashing, the
board's USB network and debugging still happen on the host, and there is no editor integration. See
[../docker/README.md](../docker/README.md).

## Build, test, flash

| Task | Command | What success looks like |
| --- | --- | --- |
| Build | `python scripts/build.py` | The last line is `OK: build`, and `build/canary.uf2` exists. The full log is `build/build.log`. |
| Clean build | `python scripts/build.py --clean` | Same, after deleting `build/`. |
| Build the distributed firmware | `python scripts/build.py --release` | Uses its own `build-release/`, stages the `.uf2` in `dist/release/`, and fails if the image still contains debug-log text. |
| Fast syntax check | `python scripts/syntax-check.py` | Prints only failures. Run `build.py` once first. Pass file names to check just those. |
| Format and lint | `python scripts/format.py` | Reformats every tracked file in place. `--check` only reports. |
| All host tests | `python scripts/run-tests.py` | Ends with `OK: ctest` and the log reports `100% tests passed`. Options: `--clean`, `--golden`, `--werror`, `--sanitize` (ASan + UBSan, Linux/macOS; CI runs it), `--python-only` (only the behavior audit and the Python tests, no C/C++ build), `--verbose`. |
| One host test | `ctest --test-dir tests/build -C Debug -R <test_file_stem>` | The named test passes. |
| Golden-image check | `python scripts/golden-images.py check` | `golden images: all N match`. |
| Accept a visual change | `python scripts/golden-images.py update [--only <name>]` | Prints each golden as `UPDATED` or `new`. |
| Headless preview | `python scripts/render-preview.py` | Writes `tools/lv_preview/build/preview.bmp`. `--scene <name>` picks another scene; `--profile compact` renders at 320x172 into `tools/lv_preview/build-compact/` (ad hoc, never a golden). |
| Memory headroom | `python scripts/report-memory.py` | Prints main-SRAM headroom of a board (`--board <id>`, `--board all`). `--build-dir build-release` for the release build. |
| Where the memory went | `python scripts/memory-map.py` | A breakdown by owner. `--save` and `--compare` measure a change. |

`build.py` builds the default board (`src/boards/default_board.txt`). The Reference board LCD147
builds with `--board lcd147` into `build-lcd147/`, and `--board all` builds every board, each in
its own directory. The default build type is Release. Do not use
`--build-type Debug` on a board you cannot attach a debugger to: it turns library `assert()`s into
breakpoint traps that hard-fault the board. CMake refuses a Debug configure unless
`-DCANARY_ALLOW_DEBUG=ON` is given, which `build.py --build-type Debug` does for you.

**When to run the host tests.** Before every pull request (step 2 of the
[checklist](#before-you-open-a-pull-request)), and while you work after touching any of the paths
in [internals/testing.md](internals/testing.md#when-to-run-the-host-tests). Add `--golden` when a
change alters how a page looks.

**Add a host test.** Put `test_<thing>.cpp` (or `.c`) in the `tests/` folder that mirrors the
`src/` folder it covers, tag it with `// BEHAVIOR:` rows ([internals/behavior.md](internals/behavior.md)),
and add one line to that folder's `tests.cmake`:
`canary_add_test(test_thing SOURCES test_thing.cpp ${SRC}/thing/thing.cpp LIBS nt4_core)`. Options
(`INCLUDES`, `DEFINES`, `MSVC_DISABLE`, `TIMEOUT`) and the shared libraries are in
[internals/testing.md](internals/testing.md#adding-a-test). A new folder is also named in the
`foreach(dir ...)` list in `tests/CMakeLists.txt`.

**Golden images are made on Windows.** Review every diff picture before `update`, and never
hand-edit a golden. If the check fails on Linux or macOS on pages your change does not touch, do
not regenerate them: see
[When the check fails on Linux or macOS](internals/testing.md#when-the-check-fails-on-linux-or-macos).

### Flash a board

1. Put the board in BOOTSEL. Either hold the board's BOOT button
   ([where it is](flashing.md#put-the-board-in-bootsel-mode)) while you plug in USB, or, when
   it already runs a development build and is connected to NT4, run
   `python scripts/trigger-bootsel.py --host <nt4-server-ip>`. `--host` is the NT4 server the board
   connects to, not the board's own address. A release build ignores that trigger.
2. Run `python scripts/flash-bootsel.py`. It finds the mounted BOOTSEL drive (or falls back to
   picotool) and copies the firmware. Success prints `Firmware copied to <drive>`, and the board
   reboots on its own. Use `--release` to flash the staged release image instead of the dev build.

Never flash a profiling image (`--pc-sample`) with under about 1.1 KB of SRAM headroom (see
[gotchas.md](internals/gotchas.md#never-flash-a-profiling-image-with-under-11-kb-headroom)).

### Develop without a robot

Run the WPILib simulator on your computer. Plug the board into that computer. The board offers an
address through its own DHCP server and connects to your computer as the NT4 server (see
[Networking in architecture.md](architecture.md#usb-and-networking)).
`python scripts/nt4-client.py --host <ip> {list,get,set,watch}` acts as a second NT4 client, so
you can read and write topics without a robot program.
`python scripts/publish-page.py --host <ip> page.json --activate` publishes a custom page, and
`--check` validates it offline.

**Never poll or probe TCP port 1740 on a Systemcore.** It is the Driver Station's single slot (see
[gotchas.md](internals/gotchas.md#tcp-port-1740-on-the-systemcore-is-the-driver-stations-with-one-slot-never-poll-or-probe-it)).

### Build options

CMake options change what a build contains. Pass them to `cmake` when you configure, for example
`cmake --preset dev -DCANARY_NT4_TOPIC_AGE_TRACKING=ON`, then `cmake --build --preset dev`.

- `CANARY_NT4_TOPIC_AGE_TRACKING` (default off) records when each NT4 topic's value was received and
  when its source stamped it, to diagnose NT4 lag. It costs about 3.3 KB of RAM and some work on every
  update, so it is off unless you need it. It applies to every board. A release build
  (`--release`) refuses it, as it refuses every diagnostic option.

## Boards

A board is a directory `src/boards/<id>/`; [internals/adding-a-board.md](internals/adding-a-board.md)
is the checklist for a new one, starting from `src/boards/_template/`. `-DCANARY_BOARD=<id>` (default: the id in
`src/boards/default_board.txt`) selects it at configure time, one board per build directory:
`build/` and `build-release/` for the default board, `build-<id>/` and `build-release-<id>/` for
any other (`python scripts/build.py --board <id>` does this). The image is `canary.elf/.uf2` for
the default board and `canary-<id>.elf/.uf2` for the others, so a wrong-board image is never named
like the default. Each build directory also gets a `canary-board.json` (id, status, output name,
flash size, UF2 family, minimum SRAM headroom) for scripts to read.

| File in `src/boards/<id>/` | What it is |
| --- | --- |
| `board.cmake` | Everything the build needs, as variables (below). Included by the root `CMakeLists.txt` before the SDK is imported. Paths are relative to the repository root. |
| `board_config.h` | The constexpr `BoardInfo` (`src/board/board_info_types.h`): panel size, bezel, touch, rotation, blit, panel power, SD, flash. `src/board/board_info.h` includes it by name, so firmware, host tests and tools all read the same numbers. No SDK or LVGL includes. |
| `board_<id>.cpp` | The `canary_board_*` functions of `src/board/board.h`. |
| `text_excludes.incl` | The board's objects that run from SRAM, spliced into `ld/default_text_excludes.incl.in`. Profile before adding to it. |
| `boot_trace_files.txt` | `<number>=<path>` lines: which source file each boot-trace file number is (1 the board file, 2 the display driver, 3, 4 and 5 shared), for `scripts/boot-trace-decode.py --board <id>`. |

`board.cmake` sets: `CANARY_BOARD_PICO_BOARD` (the SDK board name), `CANARY_BOARD_FLASH_BYTES` (the
real flash size; the root file applies `pico_override_flash_size` and the board's `.cpp`
`static_assert`s it against `BoardInfo.flash_bytes`), `CANARY_BOARD_SOURCES`,
`CANARY_BOARD_PIO_HEADERS`, `CANARY_BOARD_LIBRARIES`, `CANARY_BOARD_DEFINITIONS` (for example
`CANARY_HAS_SD=1`), `CANARY_BOARD_INCLUDE_DIRS` (`src/boards/<id>` is always added),
`CANARY_BOARD_TEXT_EXCLUDES`, an optional `CANARY_BOARD_O3_SOURCES` (the board's pixel-path sources, kept at `-O3` while the build is `-O2`), `CANARY_BOARD_STATUS` (`supported` or `experimental`) and
`CANARY_BOARD_MIN_HEADROOM` (the SRAM headroom floor in bytes). An optional
`canary_board_configure(target)` function covers anything else. An unknown `CANARY_BOARD` fails the
configure with the list of valid boards. Host tests and tools build against one board's
`board_config.h`, `amoled164` unless `-DCANARY_HOST_BOARD=<id>` says otherwise.

## Add a page

A built-in page is a JSON file. (A robot program publishes a custom page at run time instead; see
[custom-pages.md](custom-pages.md).)

1. Write `src/pages/builtin/<Key>.json`. It has the custom-page shape (`landscape` and `portrait`
   grids, widgets with `type`, `label`, `at`, `size`) plus a `comment` explaining the page, an
   optional `"hidden": true`, and the firmware-only widget kinds. The list of those, and the
   members each takes, is in the docstring at the top of `scripts/gen-builtin-pages.py`. Copy a
   similar page, for example `Pre-Match.json`.
2. Add the key to `src/pages/builtin/pages.json`. The order there is the swipe order.
3. Run `python scripts/gen-builtin-pages.py`. It checks the page (every cell inside its grid, no
   overlaps, every provider and accessor name declared in a header) and regenerates
   `src/pages/page_registry.cpp`, a `const` table in flash. Never edit that file by hand.
   `python scripts/gen-builtin-pages.py --check` fails if the committed file is out of date, and a
   test runs it.
4. A page that shows a value from the board's own sources names a provider function in the JSON
   (`local_text` with a `source`). Declare the function in a header the generator reads, and
   implement it in the owning module. Such a widget needs no NT4 subscription.
5. Add goldens. `python scripts/golden-images.py check` fails until the page has an image for each
   orientation. Run `python scripts/golden-images.py update --only <key>_landscape <key>_portrait`
   (names are the lowercase key plus the orientation; `golden-images.py list` shows them), review
   the pictures and commit them.
6. Run `python scripts/run-tests.py --golden`. `test_page_activation_memory` cycles every built-in
   page through the real page manager and checks that it takes exactly its topics and gives them
   back. It also subtracts the three hidden built-in pages (`diagnostics`, `SafeAreaCalib`,
   `Connecting`) when it counts page-indicator dots, so update that count if you add a hidden page.

Only one page's widgets and subscriptions exist at a time, and the subscription set is refcounted
and capped at 14 names (3 permanent, up to 9 for the page, 2 spare). Keep a page to at most
`PAGE_MAX_WIDGETS` (9) widgets. Details: [internals/pages.md](internals/pages.md).

## Add a widget kind

This checklist follows one simple existing kind, the boolean box (`"boolean"` in a custom page,
`WidgetType::kNT4BooleanBox` in the firmware), through every file a contributor edits. Edit the
files in this order. Steps 1 to 4 make the widget draw. Steps 5 to 10 are needed only if a robot
program may use it from a custom page. A kind for built-in pages only skips them, and does step 11
instead.

**Draw it**

1. **Plain widget**: `src/widgets/lv_boolean_box.{h,cpp}`. A widget built with the shared styles from
   `lv_theme_canary.h`. It has no NT4 or lwIP dependency. Put pure logic (text formatting, sizing)
   in a header-only helper beside it so a host test can cover it (`lv_<kind>_format.h`,
   `lv_<kind>_layout.h`). Widgets attach shared theme styles and never copy a theme color onto an
   object. `tests/scripts/test_theme_usage.py` enforces this and lists the few exceptions.
2. **NT4 wrapper**: `src/nt4_widgets/nt4_boolean_box.{h,cpp}`. It derives from the plain widget,
   holds an `NT4BoundTopic`, and has a `poll()` that reads the value only when its generation number
   moved (`rate_limiter_.ready_on_change(...)`). It shows a neutral pending look until the first
   value arrives. The wrapper does not subscribe its descriptor topic: the page manager does.
   `poll()` runs about 30,000 times a second, so never look a topic up by name in it.
3. **Register the sources in CMake.** A missing entry is a link error. There are three files:
   - `CMakeLists.txt`: `CANARY_COMMON_SOURCES` (the firmware).
   - `tools/lv_preview/real_page_sources.cmake`: used by `golden_render`, by the page builder's
     WebAssembly build (`tools/pagebuilder/CMakeLists.txt`) and by the host tests' `canary_pages`
     libraries (`tests/cmake/libs.cmake`), so the four page tests need no edit of their own.
   - `tools/lv_preview/CMakeLists.txt`: the `promo_render` target, and the `lv_preview` target if
     the widget should appear in the dashboard preview.
4. **Register the kind**: one line in `src/pages/widget_types.def`,
   `WIDGET_TYPE(kNT4<Kind>, NT4<Kind>, false)` (the enumerator, the widget's class and whether
   the kind owns a long press, that is, acts on a touch, so a hold on it never opens the System
   menu; `true` for a write-back kind; with a one-line comment), at the end of the list: the order
   is the enumerator's value. `page.h` builds
   `enum class WidgetType` from that file. Then add the widget's `#include` to
   `src/pages/widget_thunks.h` and a `create_kNT4<Kind>()` function to
   `src/pages/widget_factory.cpp` that builds the widget from its `WidgetDescriptor` (copy a
   neighbor; the boolean box's reads `invert` and `bool_provider`). A line with no `create_`
   function does not compile. The tables of create, poll and destroy functions are generated from
   the list, so there is no switch to extend. A widget whose class has `poll()` and a destructor
   needs nothing else. One that is polled or deleted differently (no `poll()`, `X::destroy()`
   instead of `delete`) gets a `WidgetThunks` specialization beside the
   others in `widget_thunks.h`. Only the poll table lives in the SRAM-resident `page_manager.cpp`
   (about 4 bytes a line, and the poll thunk); the create function and the destroy thunk are in
   flash, so a new kind costs SRAM only through its `poll()`. Add any new field the descriptor
   needs to `WidgetDescriptor` in `src/pages/page.h` (the boolean box uses `invert` and
   `bool_provider`). Put the kind's long description in the table in
   [internals/widgets.md](internals/widgets.md#widget-kinds-widgettype).

**Let a robot program use it (custom pages)**

5. **Kind list**: one line in `src/pages/page_kinds.def`, `PAGE_KIND(<KIND>, "<name>", NULL, ...)`,
   at the end of the list (the order is the enumerator's value). Its columns are the wire name; a
   default label (a preset kind only, `NULL` otherwise); the members the kind requires and the ones
   it may take (the boolean box requires `topic` and `label` and allows `invert`); the
   `WidgetType` from step 4; and, for a preset that reads the board's own sources, the provider the
   loader sets (`NO_WIRE` for a kind that needs none). `page_def_json.h` builds the
   `PAGE_DEF_KIND_<KIND>` enum from the list, `page_def_json.c` the parser's tables and
   `page_loader.cpp` the table that builds the widget, so there is nothing else to keep in step.
   Extend `kind_has_range()` in `page_def_json.c` only for a kind with `min` and `max`. If you added
   a member, copy it into the `WidgetDescriptor` where the loader builds one (`wd.invert =
   w.invert;` in `build_descriptors()`).
6. **Minimum size**: `src/pages/widget_min_sizes.h`. One line per kind, in the shape
   `{WidgetType::kNT4BooleanBox, "boolean", 24, 24, 0, 0, 0}`. Below this size the widget shows a "too
   small" placeholder. `tests/scripts/test_min_sizes_doc.py` fails if the table in
   [nt4-api.md](nt4-api.md) (under "Minimum sizes") differs, so edit that table too.
7. **Schema and reference**: `docs/nt4-pages.schema.json`. Add the name to the widget `type` enum
   and an `allOf` rule that says which members the kind requires and forbids. Then run
   `python scripts/gen-api-docs.py` to regenerate the tables in `docs/nt4-api.md`
   (`--check` reports whether they are current). Write by hand the kind's row in the
   "What each kind's `topic` holds" table in `docs/nt4-api.md`, and its suggested footprint and its
   row in the widget table in `docs/custom-pages.md`.
8. **Publisher script**: `scripts/publish-page.py`. Add the kind to `KINDS` (same order as the
    enum) and to the `REQUIRED` and `OPTIONAL` member tables. This is what `--check` validates
    against.
9. **Page builder**: `tools/pagebuilder/pagebuilder.cpp` (a `switch` over the kind that supplies
    sample values), `site/src/lib/builder/catalog.ts` (the palette entry) and
    `site/src/apps/builder/WidgetForm.svelte` (`PREVIEW_HINTS`). Rebuild the WebAssembly module with
    `python scripts/build-pagebuilder-wasm.py`, then run `cd site && npm test`.
10. **Tests**: add `tests/data/pages/valid/kind_<name>.json` (and `invalid/` cases with a matching
    `.expect` file), an entry in `kMinimalWidgets` in `tests/pages/test_page_def_json.c`, and a
    widget of the new kind in the all-kinds page in `tests/pages/test_page_activation_memory.cpp`
    (update `kAllKindsDistinctTopics`). `tests/scripts/test_page_schema.py` fails if a kind has no
    valid corpus file or the schema's kind list differs from `page_kinds.def`'s, and
    `tests/scripts/test_page_kinds.py` fails if the schema, `scripts/publish-page.py` or the page
    builder's palette names a different set of kinds.

**Built-in pages only**

11. `scripts/gen-builtin-pages.py`: add the kind to `KINDS` and `REQUIRED`, so `builtin/*.json`
    may use it, then run the generator.

**Look and feedback**

12. **Golden scenes**: `tools/lv_preview/golden_render.cpp` has a `kinds[]` table that builds the
    `Sz:<kind>:...` size scenes. Add a row (`{"bool", "boolean", "Has Target", ...}`). To pin
    those scenes as golden images, add the short name to `SIZE_KINDS` in `scripts/golden-images.py`,
    run `python scripts/golden-images.py update --only <new names>` and review the pictures.
    `python scripts/widget-sizes.py <short name>` draws the widget across sizes for a quick look.
13. **Optional extras**: `scripts/dev/page-soak.py` (`WIDGET_KINDS`, the soak tool's list),
    `tools/promo/promo_render.cpp` (the promo video's own kind table) and the kind list in
    `.claude/skills/canary-custom-pages/SKILL.md`.

A search finds the places that name an existing kind. For the boolean box,
`git grep -l "kNT4BooleanBox\|\"boolean\"" -- src scripts tools site/src docs/nt4-pages.schema.json`
lists these files, and each is covered above or is not relevant:

- Covered: `src/pages/page.h`, `widget_types.def`, `page_manager.cpp`, `page_loader.cpp`, `page_kinds.def`,
  `page_def_json.h`, `page_def_json.c`, `widget_min_sizes.h`, `docs/nt4-pages.schema.json`, `scripts/publish-page.py`,
  `scripts/gen-builtin-pages.py`, `scripts/dev/page-soak.py`, `site/src/lib/builder/catalog.ts`,
  `tools/lv_preview/golden_render.cpp`, `tools/promo/promo_render.cpp`.
- Not relevant: `src/pages/page_registry.cpp` (generated from the page JSON files),
  `src/pages/builtin/{FMS,Factory,Pre-Match}.json` (pages that use the kind),
  `src/nt4/networktables_ws.c`, `nt4_topics.c` and `nt4_topics.h` (`"boolean"` there is NT4's own
  wire type name), `scripts/nt4-client.py` (same),
  `site/src/lib/builder/model.ts` (a JavaScript `typeof` check), `tools/promo/web/record.mjs` (a
  recorded promo scenario).

A write-back widget (one that publishes values) also needs a publisher from the pool in
`src/nt4/networktables_ws.{h,c}`, the click guard, and the rules in
[internals/widgets.md](internals/widgets.md).

## How to debug

- **Live log.** Development builds send their log as UDP datagrams. Run
  `python scripts/udp-log-listen.py --port 6810` on the host the board connects to. `--grep <regex>`
  filters what prints, and the full stream always goes to a file under `logs/`. Formats, the
  `loop:` status line and the profilers: [internals/debug-log.md](internals/debug-log.md). A release
  build has no log. Never call `debug_log_linef()` per item in a hot path; use
  `debug_log_trace_linef()`.
- **Look at a page without a board.** `python scripts/render-preview.py --scene <name>` renders one
  frame to a BMP. `python scripts/golden-images.py check` renders every built-in page and writes
  diffs to `tools/lv_preview/build/golden-diff/`.
- **Poke the board over NT4.** `python scripts/nt4-client.py --host <ip> watch <topic>` and
  `python scripts/publish-page.py --host <ip> --status` (prints the board's `Info`, `PageKeys`,
  `CurrentPage` and `Pages`).
- **The board hangs, goes dark or stops answering USB.** The firmware records a boot timeline and,
  after a watchdog reset, reports where it stopped through its USB manufacturer string, which the
  host's `dmesg` shows ([Debug log and diagnostics](architecture.md#debug-log-and-diagnostics),
  `src/boot_trace.h`). `scripts/boot-trace-decode.py` turns that code back into a source line
  ([usage](internals/scripts-reference.md#scriptsboot-trace-decodepy)). A longer step-by-step
  walkthrough is in `.claude/skills/canary-hang-forensics/SKILL.md`.
- **Memory and speed.** `python scripts/report-memory.py`, `scripts/memory-map.py` and
  [internals/memory.md](internals/memory.md); `scripts/dev/pc-profile.py` for the sampling profiler.

## Scripts

Every script is plain Python and documents itself with `--help`.
[scripts/README.md](../scripts/README.md) has one line per script;
[internals/scripts-reference.md](internals/scripts-reference.md) has usage and options, including
the release, profiling and Systemcore scripts.

## Code style

C and C++ are formatted by clang-format (`.clang-format`: 2-space indent, attached braces, 100
columns; includes are not reordered and comments are not reflowed). Python is formatted and linted
by ruff (`ruff.toml`: 120 columns, and a lint for real bugs only). Source files use LF line endings
(`.gitattributes`). Both tools are pinned in `scripts/requirements-dev.txt`, so a local run, the
commit hook and CI produce the same result.

```
python scripts/setup-dev.py          # once per clone: installs the pinned tools and the pre-commit hook
python scripts/setup-dev.py --check  # report whether both are in place
python scripts/setup-dev.py --doctor # report every tool a build needs
python scripts/format.py             # format every tracked file in place
python scripts/format.py --check     # what CI runs: change nothing, fail if anything differs
```

- `format.py` prints which clang-format and ruff it uses. It takes the pip package of the Python that runs
  it before anything on `PATH`, and stops with an error when the version is not the pinned one: a Visual
  Studio or LLVM clang-format on `PATH` formats differently (CI's runner had one, and every file failed).
- The pre-commit hook formats the files you stage. If it changes them, it stops the commit: add them
  again and commit again.
- The hook lives in the clone's shared `.git/hooks`: install it once per clone and it covers every
  branch and `git worktree` of that clone. A second clone needs its own install. CI runs `--check`
  regardless.
- Generated and vendored code is skipped (`EXCLUDED` in `scripts/format.py`).
- To keep a block as written, wrap it in `// clang-format off` and `// clang-format on`, and say why.
- In Visual Studio Code, the tasks *Format code*, *Format the open file* and *Check formatting*
  (Terminal, Run Task) run the same script.

## Before you open a pull request

This is the one list; the pull request form has a box for each step. CI runs steps 1, 2 and 4 again
on Linux ([what CI runs](internals/testing.md#ci)).

A smaller change skips the steps that cannot apply to it. **Docs only:** run
`python scripts/check-docs.py` in place of steps 1 and 2 (CI's `Format and lint` job still checks
line endings), and skip steps 3, 4, 5, 6 and 10. **Python scripts only** (`scripts/`,
`tests/scripts/`): run `python scripts/run-tests.py --python-only` in place of step 2, and skip
steps 3, 4 and 5.

1. **Format.** `python scripts/format.py`, then `python scripts/format.py --check`.
2. **Test.** `python scripts/run-tests.py --golden`. It runs every host test, every
   `tests/scripts/test_*.py` and the golden-image check, the same set CI runs.
3. **Golden images.** A visual change updates the goldens in the same commit, after you review
   every diff picture. A golden difference you did not expect is a bug in the code, not in the
   golden.
4. **Build.** For any change under `src/`, build both images with `--werror`, as CI does, so a new
   warning in project code fails locally: `python scripts/build.py --werror` and
   `python scripts/build.py --release --werror`.
5. **Memory.** After those builds, run `python scripts/report-memory.py` and
   `python scripts/report-memory.py --build-dir build-release`, and write the headroom before and
   after your change in the pull request. CI fails a build under its board's floor
   (`CANARY_BOARD_MIN_HEADROOM` in `src/boards/<id>/board.cmake`).
6. **Tests and behaviors.** New logic gets a host test, and a change to documented behavior
   updates its row in [internals/behavior.md](internals/behavior.md). Tests cite those row IDs in
   `// BEHAVIOR:` tags, and `scripts/check-behavior-links.py` audits them before every test build.
7. **Docs.** Update the docs for any behavior you changed, in the words of
   [CONTEXT.md](../CONTEXT.md); a new concept gets an entry there.
8. **Decisions.** A decision that is hard to reverse, surprising and a real trade-off gets a record
   in [adr/](adr/README.md) and a row in its index.
9. **No stored settings.** The Board is stateless (see
   [architecture.md](architecture.md#design-rules)); a new option is a new NT4 topic.
10. **Hardware.** Say in the pull request what you tested on a real board, or that you did not. A
    change to USB, the display, touch, flash writes or timing needs a bench check on hardware.
