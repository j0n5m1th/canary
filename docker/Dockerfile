# syntax=docker/dockerfile:1
#
# The Canary development image: everything a contributor needs to build the firmware, run the host tests,
# format, and work on the web site, with nothing installed on the host but Docker. See docker/README.md.
#
# Stages (the build context is the repository root; .dockerignore keeps it small):
#   uv, node   reference images the tools are copied from (no install scripts run from the network)
#   base       Ubuntu 24.04 (the CI runners' OS: the same GCC 13 and Clang 18), the apt packages, Python
#              from versions.env in an empty /opt/venv, Node, the `dev` user
#   toolchain  the Pico SDK, Arm toolchain and picotool, fetched and hash-verified by the repo's own
#              `scripts/setup-dev.py --fetch-toolchain` from versions.env (this file names no tool version, so
#              tests/scripts/test_pins_single_source.py holds). Its own stage: it is rebuilt only when
#              versions.env or the fetch scripts change, not when a Python requirement does.
#   dev        base + toolchain + scripts/requirements*.txt + Playwright's Chromium: every docker-compose service
#
# Linux x86-64 and arm64 both work (an Apple Silicon Mac builds a native arm64 image).

ARG UBUNTU_VERSION=24.04
ARG UV_VERSION=0.9.0
ARG NODE_VERSION=22

FROM ghcr.io/astral-sh/uv:${UV_VERSION} AS uv
FROM node:${NODE_VERSION}-bookworm-slim AS node

# --------------------------------------------------------------------------------------------------------
FROM ubuntu:${UBUNTU_VERSION} AS base

ENV DEBIAN_FRONTEND=noninteractive \
    LANG=C.UTF-8 \
    UV_LINK_MODE=copy \
    UV_PYTHON_INSTALL_DIR=/opt/python \
    VIRTUAL_ENV=/opt/venv \
    PATH=/opt/venv/bin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin

# build-essential, cmake, ninja: the host tests and the firmware build. clang and its sanitizer runtime:
# run-tests.py --sanitize and the fuzzers. libusb: picotool links it. ccache: the compiler cache the compose
# file points CMake at. openssh-client, iputils-ping: the scripts/systemcore tools and checking the board.
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      build-essential cmake ninja-build git curl ca-certificates xz-utils unzip pkg-config ccache \
      clang libusb-1.0-0-dev openssh-client iputils-ping less nano gdb-multiarch \
 && apt-get install -y --no-install-recommends "libclang-rt-$(clang -dumpversion | cut -d. -f1)-dev" \
 && rm -rf /var/lib/apt/lists/*

# The non-root user the container runs as. Ubuntu 24.04 ships an `ubuntu` user at uid 1000; replace it so the
# files a bind mount creates belong to the same uid as the host user (override with --build-arg USER_UID).
ARG USERNAME=dev
ARG USER_UID=1000
ARG USER_GID=1000
RUN (userdel -r ubuntu 2>/dev/null || true) \
 && groupadd --gid "$USER_GID" "$USERNAME" \
 && useradd --create-home --shell /bin/bash --uid "$USER_UID" --gid "$USER_GID" "$USERNAME"


# Node: the official image's runtime, copied (the site needs >= the version in site/package.json "engines").
COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/local/lib/node_modules /usr/local/lib/node_modules
RUN ln -s ../lib/node_modules/npm/bin/npm-cli.js /usr/local/bin/npm \
 && ln -s ../lib/node_modules/npm/bin/npx-cli.js /usr/local/bin/npx

# Python: the version CI uses (versions.env), in a venv that is first on PATH. The scripts' requirements are
# installed in the dev stage, so changing one does not rebuild this stage or the toolchain download below.
COPY --from=uv /uv /uvx /usr/local/bin/
COPY versions.env /tmp/build/versions.env
RUN . /tmp/build/versions.env \
 && uv python install "$PYTHON_VERSION" \
 && uv venv "$VIRTUAL_ENV" --python "$PYTHON_VERSION" \
 && chmod -R a+rX /opt/python /opt/venv \
 && rm -rf /tmp/build

# --------------------------------------------------------------------------------------------------------
FROM base AS toolchain

COPY versions.env /repo/versions.env
COPY scripts/setup-dev.py scripts/toolchain_doctor.py scripts/toolchain_fetch.py scripts/pins.py /repo/scripts/
# Downloads into /opt/pico/.pico-sdk/{sdk,toolchain,picotool}/<version> and writes /opt/pico/toolchain.env
# (PICO_SDK_PATH, ARM_TOOLCHAIN_DIR, PICOTOOL_ROOT). Stable symlinks beside it give the dev stage fixed paths.
RUN python /repo/scripts/setup-dev.py --fetch-toolchain --toolchain-home /opt/pico \
 && set -a && . /opt/pico/toolchain.env && set +a \
 && ln -s "$PICO_SDK_PATH" /opt/pico/sdk \
 && ln -s "$ARM_TOOLCHAIN_DIR" /opt/pico/arm-toolchain \
 && ln -s "$PICOTOOL_ROOT" /opt/pico/picotool-root \
 && /opt/pico/arm-toolchain/bin/arm-none-eabi-gcc --version | head -1 \
 && /opt/pico/picotool-root/picotool/picotool version

# --------------------------------------------------------------------------------------------------------
FROM base AS dev

COPY --from=toolchain /opt/pico /opt/pico

COPY scripts/requirements.txt scripts/requirements-dev.txt /tmp/build/
RUN uv pip install --python "$VIRTUAL_ENV/bin/python" -r /tmp/build/requirements.txt -r /tmp/build/requirements-dev.txt \
 && chmod -R a+rX /opt/venv \
 && rm -rf /tmp/build

ENV PICO_SDK_PATH=/opt/pico/sdk \
    PICO_TOOLCHAIN_PATH=/opt/pico/arm-toolchain \
    ARM_TOOLCHAIN_DIR=/opt/pico/arm-toolchain \
    PICOTOOL_ROOT=/opt/pico/picotool-root \
    CMAKE_PREFIX_PATH=/opt/pico/picotool-root \
    PLAYWRIGHT_BROWSERS_PATH=/opt/playwright \
    PATH=/opt/pico/arm-toolchain/bin:/opt/venv/bin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin

# The site's end-to-end tests drive Chromium. Installed at the version the lock file pins (the site's own
# node_modules live in a volume at run time, so the browser is kept out of them).
COPY site/package.json site/package-lock.json /tmp/site/
RUN cd /tmp/site \
 && npm ci --ignore-scripts --no-audit --no-fund \
 && npx playwright install --with-deps chromium \
 && chmod -R a+rX /opt/playwright \
 && rm -rf /tmp/site /var/lib/apt/lists/* /root/.npm

ARG USERNAME=dev
RUN mkdir -p /var/cache/ccache && chown "$USERNAME:$USERNAME" /var/cache/ccache

# Named volumes are created root-owned. The entrypoint runs as root, hands the build directories to the dev user,
# and drops to that user (setpriv) for the command, so the container has no sudo.
COPY docker/entrypoint.sh /usr/local/bin/canary-entrypoint
RUN chmod 0755 /usr/local/bin/canary-entrypoint

WORKDIR /workspaces/canary
# A bind-mounted checkout is often owned by another uid (a Linux host, a Windows one through WSL).
RUN su "$USERNAME" -c 'git config --global --add safe.directory /workspaces/canary \
 && git config --global core.autocrlf input'

ENTRYPOINT ["canary-entrypoint"]
CMD ["bash"]
