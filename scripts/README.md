# scripts/

One line per script. What a contributor or team runs sits at the top level of this folder. Run
everything from the repo root as `python scripts/<name>.py`; `--help` prints the options. Per-script
usage and notes:
[docs/internals/scripts-reference.md](../docs/internals/scripts-reference.md).

- [`dev/`](dev/): bench, profiling and lab tools (soak and load servers, the drive-bench publisher, the
  PC-sample profiler, the MJPEG test server, a camera-stream publisher). Used to measure the firmware,
  not to build or ship it.
- [`systemcore/`](systemcore/): everything that talks to a Systemcore over SSH (paramiko): the
  hot-plug and radio-forward fixes, the passive port-1740 sniffer, and the radio bridge and its
  unit that run on the Systemcore itself. Never run these against a robot you do not own.

## Top-level scripts

| Script | What it does |
| --- | --- |
| `build.py` | Build the firmware (`--release` for the distributed image, `--board` for the board). |
| `setup-dev.py` | One-time developer setup and `--doctor` / `--fetch-toolchain` checks. |
| `format.py` | Format and lint C/C++ (clang-format) and Python (ruff); `--check` only reports. |
| `run-tests.py` | Build and run the host tests and the Python tests in `tests/scripts/`. |
| `run-fuzz.py` | Build and run the libFuzzer harnesses for the network parsers. |
| `golden-images.py` | Pixel-compare every built-in page against `tests/golden/`; `update` accepts a change. |
| `render-preview.py` | Render the UI headlessly to a BMP. |
| `widget-sizes.py` | Contact sheet of widget kinds at their sizes. |
| `syntax-check.py` | Fast syntax check of the firmware sources without a full build. |
| `report-memory.py` | SRAM headroom of a build. |
| `memory-map.py` | SRAM use by owner; `--save` / `--compare` a change. |
| `check-release-image.py` | Fail if a distributable image still contains debug-log text. |
| `list-boards.py` | The boards (`src/boards/*/board.cmake`) and their status as JSON; CI builds its firmware matrix from it. |
| `ci-changes.py` | Which CI jobs a change needs (firmware, native tests, site, sanitizers); CI skips the rest. |
| `boot-trace-decode.py` | Turn a release board's boot-trace code into the source line. |
| `flash-bootsel.py` | Load the built firmware into a board that is in BOOTSEL mode. |
| `trigger-bootsel.py` | Reboot a dev-build board into BOOTSEL over NT4. |
| `nt4-client.py` | A second NT4 client: `list`, `get`, `set`, `watch`. |
| `nt4-handshake-check.py` | Debug an NT4 WebSocket handshake. |
| `publish-page.py` | Validate (`--check`) and publish a custom page over NT4. |
| `canary_devices.py` | Shared by `publish-page.py`, `trigger-bootsel.py` and `dev/page-soak.py`: which boards are on a server. |
| `gen-builtin-pages.py` | Regenerate `page_registry.cpp` from `src/pages/builtin/*.json`. |
| `gen-api-docs.py` | Regenerate the tables in `docs/nt4-api.md` from the page schema. |
| `check-docs.py` | Run just the documentation checks (glossary words, ADR index, dated prose, links) in seconds. |
| `check-behavior-links.py` | Audit the `docs/internals/behavior.md` rows against the tests that cite them. |
| `convert-field-image.py` | Convert a field PNG to the page's draw size. |
| `jpeg-fixtures-to-c.py` | Bake JPEGs into a C source for the camera decode bench (run by CMake). |
| `udp-log-listen.py` | Listen for the board's UDP debug log. |
| `host-check.py` | Check the USB network adapter came up and the board answers a ping. |
| `validate-usb-ethernet.py` | List the host's USB Ethernet adapters. |
| `build-ipk.py` | Build the Systemcore package that serves the web page builder and the docs. |
| `build-pagebuilder-wasm.py` | Build the page builder's WebAssembly module. |
| `release.py` | Release procedure (`check`, `build`, `verify`); see [docs/releasing.md](../docs/releasing.md). |
| `release_manifest.py`, `release-sign.py` | Turn a UF2 into the web flasher's manifest and sign it. |

## Modules the scripts import

`board_layout.py` (build-directory and image names per board), `fs_util.py`, `quiet_subprocess.py`, `pins.py` (reads `versions.env`), `toolchain_doctor.py`,
`toolchain_fetch.py`, `bootsel_drive.py`, `usb_adapter.py`, `ntcore_import.py`, `log_capture.py`.
`requirements.txt` lists the Python packages the scripts and tests import; `requirements-dev.txt`
the pinned formatter, linter and `pre-commit` (installed by `setup-dev.py`).
