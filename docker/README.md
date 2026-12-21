# Building and testing in a container

How to build the firmware and run the tests with Docker instead of installing the toolchain.

The firmware build needs a specific Arm toolchain, the Pico SDK, picotool, a recent CMake, Python
3.13, Node 22 and a host C/C++ compiler. The host tests need GCC, Clang and the sanitizer runtime.
The container image in this directory holds all of it, at the versions the repository pins, so
building and testing need only Docker (Docker Desktop on Windows or macOS, or Docker Engine on
Linux).

This is an alternative to installing the tools on your machine
([docs/developing.md](../docs/developing.md#set-up)), not a replacement. There is no editor
integration (no Dev Container), and a container cannot reach the board over USB, so flashing, the
USB network and debugging still need the host. Nothing here changes CI: the workflows install the
same tools on the runner and do not use these files.

## Quick start

The first build of the image downloads a few hundred megabytes (the Arm toolchain, Chromium for the
site's end-to-end tests), takes a few minutes and leaves a 5 GB image. After that it starts in
seconds. From the repository root:

```bash
docker compose run --rm firmware     # build the development firmware, UF2, ELF and linker map copied to dist/
docker compose run --rm release      # build the release image (checks it for leftover log text)
docker compose run --rm test         # all host tests (add `python scripts/run-tests.py --golden` in `shell`)
docker compose run --rm format       # scripts/format.py --check
docker compose run --rm shell        # a shell in the same environment, to run any script in scripts/
docker compose up site               # the site's dev server, http://localhost:4321
docker compose run --rm wasm         # the page builder's WebAssembly module (see below)
```

Every service is in the `tools` profile, so a plain `docker compose up` starts nothing. Name the
service you want.

## What is in the image

`docker/Dockerfile` is multi-stage:

| Stage | Holds | Rebuilt when |
| --- | --- | --- |
| `base` | Ubuntu 24.04 (the CI runners' OS, so GCC 13 and Clang 18 match CI), build packages, ccache, Python from `versions.env` in `/opt/venv` with `scripts/requirements*.txt`, Node 22, the `dev` user | a requirements file or the Dockerfile changes |
| `toolchain` | the Pico SDK, Arm toolchain and picotool, fetched and hash-verified by `scripts/setup-dev.py --fetch-toolchain` from `versions.env` | `versions.env` or the fetch scripts change |
| `dev` | `base` and `toolchain`, Chromium for Playwright | any of the above |

The Dockerfile names no tool version: it runs the repository's own fetch script, so bumping a
version in `versions.env` is still a one-file change.

## How the working tree and the build directories are arranged

The checkout is bind-mounted at `/workspaces/canary`, so your edits show up instantly in both
directions. The build directories (`build/`, `build-release/`, `tests/build*/`,
`tools/lv_preview/build/`, `site/node_modules/`) are **named Docker volumes** laid over it. This
has two effects:

- A host build and a container build never share a CMake cache (they would not work together:
  different paths and compiler).
- Builds do not pay for a bind mount's file-system speed, which matters on Windows and macOS.

The compiler cache is a volume too (`ccache`), so a rebuild after a change compiles only what
changed. Files meant for you (`dist/canary.uf2`, `.elf`, `.elf.map`, `dist/release/`,
`site/public/pagebuilder/`) are on the bind mount, so they appear on the host.

To start from nothing: `docker compose down --volumes` (this deletes the build volumes and the compiler cache,
not your source).

**On Linux Docker Engine, the volume mount points are created in your checkout as root-owned, empty
directories** (`build/`, `tests/build/`, `site/node_modules/` and the others listed in
`docker-compose.yml`), unless they already exist. A host `python scripts/build.py` then fails with
permission denied. Use one or the other in a checkout: build only through Compose, or `sudo chown`
those directories back (or create them first as yourself) before a host build. Docker Desktop on
Windows and macOS creates them as your user. The Compose setup is not yet tested on Linux Docker
Engine.

## The page builder's WebAssembly module

`site/` tests that load the page builder need `site/public/pagebuilder/`, built with Emscripten.
Emscripten is about 2.5 GB, so it is not in the dev image. `docker compose run --rm wasm` runs
`scripts/build-pagebuilder-wasm.py` in the pinned `emscripten/emsdk` image against the bind-mounted
checkout. The output lands on the host, and the other services see it through the bind mount. Run
it once, and again when the page code changes.

## What a container cannot do

- **Flash over USB.** A container cannot see the board in BOOTSEL mode or its USB Ethernet interface on Windows
  and macOS. Build in the container, then flash from the host with `python scripts/flash-bootsel.py` (Python and
  `picotool` on the host) or drag the UF2 from `dist/`, or reboot the board into BOOTSEL over the network from
  the container with `python scripts/trigger-bootsel.py --host <ip>` (development images only).
- **Talk to the board or a robot on a host-only network.** The network scripts (`nt4-client.py`,
  `publish-page.py`, `udp-log-listen.py`) work wherever the container can reach the board's address. On
  Docker Desktop the container is behind NAT: outbound traffic works, and to receive the board's UDP debug log
  publish the port (`docker compose run --rm -p 6810:6810/udp shell python scripts/udp-log-listen.py --port 6810`).
- **Use a `git worktree` checkout.** A worktree's `.git` file points at the main checkout's path on the host,
  which does not exist in the container. Use a normal clone for container work.
- **Install the git pre-commit hook.** The hook lives in the checkout's `.git`, shared with the host, and would
  point at the container's Python. Run `python scripts/format.py` in the container (CI checks it regardless), or
  install the hook on the host with `python scripts/setup-dev.py`.

## Maintenance

`tests/scripts/test_docker_files.py` keeps the pieces consistent: the Dockerfile names no tool
version, the entrypoint hands every volume under `/workspaces/canary` to the dev user, and the
`wasm` service uses the Emscripten version the build script does. To build the image by hand, run
`docker compose build firmware` (every service shares the image).

The checkout is mounted at `/workspaces/canary` rather than a short path such as `/workspace` on
purpose. `scripts/check-release-image.py` fails a release image that contains the checkout's path,
and `/workspace` is a substring of the strings Arm's own C library carries
(`.../jenkins/workspace/GNU-toolchain/...`), so a release build in a container mounted there would
always fail the check.
