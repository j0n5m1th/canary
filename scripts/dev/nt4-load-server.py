#!/usr/bin/env python3
"""Scratch NT4 server that publishes a realistic worst-case topic load for
benchmarking canary's page polling and NT4 receive path on real hardware.

Custom pages use the live 0.2 shape (docs/nt4-api.md): ONE string topic per
page, /Canary/Pages/<key>, whose value is the whole page as a JSON
document. Every page's numeric widgets bind to their own /Bench/... double
target topics, published live, so all pages materialize -- the settled
steady state where the revision-gated page poll runs every main-loop
iteration forever with nothing left to discover.

Usage: python scripts/dev/nt4-load-server.py [--pages N] [--widgets N] [--port 5810]
"""

import argparse
import json
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ntcore_import import require_ntcore

NetworkTableInstance = require_ntcore().NetworkTableInstance


def bench_page(p: int, widgets: int) -> str:
    """One page as a strict 0.2 custom-page JSON document: `widgets` numeric
    readouts on a 4-column grid, each bound to its own target topic."""
    return json.dumps(
        {
            "version": 1,
            "order": p,
            "landscape": {"grid": [4, max(1, (widgets + 3) // 4)]},
            "portrait": {"grid": [4, max(1, (widgets + 3) // 4)]},
            "widgets": [
                {
                    "type": "numeric",
                    "label": f"W{p}-{w}",
                    "topic": f"/Bench/p{p}/w{w}/Value",
                    "decimals": 1,
                    "landscape": {"at": [w % 4, w // 4], "size": [1, 1]},
                    "portrait": {"at": [w % 4, w // 4], "size": [1, 1]},
                }
                for w in range(widgets)
            ],
        }
    )


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--pages", type=int, default=4)
    ap.add_argument("--widgets", type=int, default=8)
    ap.add_argument("--port", type=int, default=5810)
    ap.add_argument("--hold", type=float, default=0.0, help="seconds to keep publishing (0=forever)")
    ap.add_argument(
        "--quiet",
        action="store_true",
        help="publish every topic/value ONCE then idle -- no continuous value "
        "republishing. The continuous loop floods the board's 4*MSS lwIP "
        "send buffer (the pyntcore server's per-value frames make the board "
        "ack/echo traffic back up), so tcp_write returns ERR_MEM and the "
        "board reconnects in a loop. For on-hardware verification of the "
        "settled steady state (the case the revision gate optimizes), a "
        "quiet server is exactly the right scenario.",
    )
    ap.add_argument(
        "--bootsel",
        action="store_true",
        help="publish /Canary/BootselMode=true at startup (BEFORE the board "
        "connects -- the pyntcore server does not propagate new-topic "
        "announces to already-connected clients, so this must be set up "
        "before the board's subscription registers)",
    )
    args = ap.parse_args()

    inst = NetworkTableInstance.getDefault()
    # pyntcore signature: startServer(persist_filename, listen_address,
    # port3, port4). Empty listen_address = listen on any interface, so the
    # board reaching this host over its USB link connects the same way a local
    # client on 127.0.0.1 does.
    inst.startServer("networktables.json", "", 1735, args.port)

    # Built-in page topics (page_registry.cpp's FMS page + ActivePage).
    ds = inst.getTable("DriverStation")
    ds.getEntry("IsRedAlliance").setBoolean(True)
    ds.getEntry("MatchTime").setDouble(135.0)

    inst.getTable("Canary").getEntry("ActivePage")  # creates the entry so it exists for clients
    bootsel_entry = inst.getEntry("/Canary/BootselMode")
    if args.bootsel:
        bootsel_entry.setBoolean(True)

    # Custom pages: one string topic per page holding the whole JSON
    # document, plus the live double target topics its widgets bind to.
    for p in range(args.pages):
        inst.getEntry(f"/Canary/Pages/bench{p}").setString(bench_page(p, args.widgets))
        for w in range(args.widgets):
            target = f"/Bench/p{p}/w{w}/Value"
            # A live double so the numeric widgets render.
            inst.getEntry(target).setDouble(float(p * 100 + w))

    total = args.pages * (1 + args.widgets) + 3
    print(f"[load-server] publishing {total} topics on port {args.port}; Ctrl-C to stop")

    deadline = time.monotonic() + args.hold if args.hold > 0 else None
    tick = 0
    while True:
        # --quiet: everything was published once above; idle forever. This
        # is the settled steady state the revision gate optimizes.
        if args.quiet:
            time.sleep(0.5)
            if deadline is not None and time.monotonic() >= deadline:
                break
            continue
        # Continuously re-publish BootselMode=true so it wins NT4's
        # "latest timestamp wins" race against the board's own
        # reset-to-false-on-connect (see bootsel_trigger.h). A one-time
        # pre-publish gets stomped by that reset on every reconnect.
        if args.bootsel:
            bootsel_entry.setBoolean(True)
        # Keep a couple of values live-advancing so the connection is
        # exercised the way a real robot's would (and so the board's own
        # value-receive path isn't idle during the measurement window).
        ds.getEntry("MatchTime").setDouble(135.0 - (tick % 100) * 0.1)
        for p in range(args.pages):
            for w in range(args.widgets):
                inst.getEntry(f"/Bench/p{p}/w{w}/Value").setDouble(float(p * 100 + w) + (tick % 50) * 0.01)
        tick += 1
        time.sleep(0.05)
        if deadline is not None and time.monotonic() >= deadline:
            break

    inst.stopServer()


if __name__ == "__main__":
    main()
