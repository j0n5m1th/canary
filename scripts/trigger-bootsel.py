#!/usr/bin/env python3
"""Remotely reboot the board into USB BOOTSEL mode over NT4, instead of a
physical BOOTSEL button press.

Publishes /Canary/BootselMode = true (see docs/nt4-api.md's "Remote BOOTSEL
entry" section; with several boards, --device ID publishes
/Canary/Devices/<ID>/BootselMode so only that one reboots) just long enough for the board to notice and reboot, waits
for the BOOTSEL mass-storage drive to actually mount (its volume label is
chip-dependent -- see bootsel_drive.py's BOOTSEL_VOLUME_LABELS, checked here
via find_rpi_rp2_drive() -- not always "RPI-RP2"), then un-publishes the
topic -- so a stale published value can't send the newly-flashed firmware
straight back into BOOTSEL on its next reconnect.

It writes false first, then true: the board ignores a true that was already on the
server when it connected, and re-arms only after seeing the value not-true.

Dev builds only: a release image (build.py --release) compiles the network trigger out and
ignores this topic.

Requires pyntcore (pip install -r scripts/requirements.txt), same as
nt4-client.py, and a board that's already NT4-connected: this only works if
the board is running firmware new enough to poll NT4_BOOTSEL_MODE_TOPIC (see
src/bootsel/bootsel_trigger.h) and can currently reach the NT4 server given as
--host. If the board isn't connected yet, or is running older firmware
without this feature, fall back to holding the physical BOOTSEL button.

Without --device the common topic is used, which reboots every board on the server: with more than
one there, the script refuses and lists their IDs unless --all is given.

Example:
  python scripts/trigger-bootsel.py --host 127.0.0.1
  python scripts/trigger-bootsel.py --host 127.0.0.1 --device 3FA9C2
  python scripts/flash-bootsel.py
"""

import argparse
import sys
import time
from pathlib import Path

from ntcore_import import require_ntcore

ntcore = require_ntcore()

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bootsel_drive import find_rpi_rp2_drive
from canary_devices import device_topic, find_devices, parse_device_id

TOPIC = "/Canary/BootselMode"
DEFAULT_PORT = 5810
# How long the false is on the server before the true is written, so the board reads it.
FALSE_BEFORE_TRUE_SECONDS = 0.3
# How long to wait for the NT4 time sync before writing (see main()).
TIME_SYNC_TIMEOUT_SECONDS = 3.0


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument(
        "--host",
        required=True,
        help="NT4 server address -- the same server the board itself connects to (see the nt4-client skill), not the board's own IP",
    )
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"NT4 server port (default: {DEFAULT_PORT})")
    parser.add_argument("--identity", default="canary-bootsel-trigger", help="Client identity advertised to the server")
    parser.add_argument(
        "--connect-timeout",
        type=float,
        default=5.0,
        help="Seconds to wait for the WS connection before giving up (default: 5)",
    )
    parser.add_argument(
        "--drive-timeout",
        type=float,
        default=15.0,
        help="Seconds to wait for the BOOTSEL drive to mount after publishing true (default: 15)",
    )
    which = parser.add_mutually_exclusive_group()
    which.add_argument("--device", type=parse_device_id, metavar="ID", help="reboot this board only")
    which.add_argument("--all", action="store_true", help="reboot every board on the server (one drive each)")
    return parser.parse_args()


def main():
    args = parse_args()

    inst = ntcore.NetworkTableInstance.getDefault()
    inst.setServer(args.host, args.port)
    inst.startClient4(args.identity)
    connect_deadline = time.time() + args.connect_timeout
    while time.time() < connect_deadline and not inst.isConnected():
        time.sleep(0.05)
    if not inst.isConnected():
        print(
            f"WARNING: not connected to {args.host}:{args.port} after {args.connect_timeout}s; continuing anyway",
            file=sys.stderr,
        )

    # Writes made before the client's clock is synced to the server carry an older timestamp
    # than a value already on the server and are discarded ("largest timestamp wins"), which
    # would silently drop the false below when a stale true is sitting there.
    sync_deadline = time.time() + TIME_SYNC_TIMEOUT_SECONDS
    while time.time() < sync_deadline and inst.getServerTimeOffset() is None:
        time.sleep(0.05)

    topic = TOPIC
    if args.device:
        topic = device_topic(args.device, "BootselMode")
        found = find_devices(ntcore, inst)
        if args.device not in found:
            print(
                f"WARNING: no board {args.device} is reporting (found: {', '.join(found) or 'none'})", file=sys.stderr
            )
    elif not args.all:
        found = find_devices(ntcore, inst)
        if len(found) > 1:
            print(
                f"ERROR: {len(found)} boards on this server: {', '.join(found)}. "
                "Give --device ID, or --all to reboot every one.",
                file=sys.stderr,
            )
            inst.stopClient()
            return 1

    # A plain publisher, not getEntry(): an entry also subscribes, and with a stale value already
    # on the server its later set(True) after set(False) was observed to be dropped, so the
    # board never saw the false-then-true.
    entry = inst.getBooleanTopic(topic).publish()
    try:
        # The board ignores a `true` that was already on the server when it connected (a
        # stale one left by a crashed client would otherwise boot-loop it into BOOTSEL), and
        # re-arms only after it sees the value not-true. So write false first, give the board
        # time to read it, then write true: that works whatever the server was left holding.
        entry.set(False)
        inst.flush()
        time.sleep(FALSE_BEFORE_TRUE_SECONDS)
        entry.set(True)
        inst.flush()
        print(f"published {topic} = true", flush=True)

        print(f"waiting up to {args.drive_timeout}s for the BOOTSEL drive to mount...", flush=True)
        drive_deadline = time.time() + args.drive_timeout
        drive = None
        while time.time() < drive_deadline:
            drive = find_rpi_rp2_drive()
            if drive:
                break
            time.sleep(0.25)
    finally:
        # Un-publish regardless of outcome -- a value left true on the
        # server would send the next boot straight back into BOOTSEL (see
        # docs/nt4-api.md's reboot-loop caveat).
        entry.set(False)
        inst.flush()
        time.sleep(0.3)
        inst.stopClient()

    if not drive:
        print(
            f"ERROR: BOOTSEL drive never appeared within {args.drive_timeout}s. "
            "Confirm the board was actually NT4-connected (its diagnostics page) and running "
            "firmware with bootsel_trigger.h before falling back to the physical BOOTSEL button.",
            file=sys.stderr,
        )
        return 1

    print(f"Board is in BOOTSEL mode: {drive}. Run scripts/flash-bootsel.py next.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(1)
    except Exception as exc:  # pragma: no cover - CLI utility
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
