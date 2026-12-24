#!/usr/bin/env python3
"""Soak test: how many custom pages, each full of live widgets, can the board hold before it degrades.

Acts as the robot: runs a NetworkTables 4 server on this host (the board connects to it over USB),
publishes N custom pages of eight widgets each, every widget on its own topic with a value that moves
at 20 Hz, then keeps switching through the pages (each switch builds and frees a page's widgets) while
it reads the board's debug log (UDP port 6810, like udp-log-listen.py). After each step it adds the
next page and reports what the board says about itself:

  heapmin   the lowest FREE C heap in bytes since boot (0 = the next allocation fails)
  lvmax     the highest LVGL pool use, in percent of LV_MEM_SIZE
  iters/s   main-loop iterations per second (a slow loop means the board is struggling)
  status    how many of the pages the board's Status/Pages reports as "ok"
  drops     NT4 connections lost during the step

A step is DEGRADED when a page is refused, the heap gets under --min-heap, the pool over --max-lvmax,
the loop slows under --min-iters, or the connection drops. It stops at the first degraded step and
prints the last safe page count.

The board must run a DEV build (a release image has no debug log) that holds enough pages:
    python scripts/build.py --page-limit 16
(the default build holds 8). Flash it, then:
    python scripts/dev/page-soak.py --from 4 --to 16

With more than one board connected, --device ID picks the one whose status is read (the debug log
lines are not told apart: soak one board at a time).

--check only builds the page documents and validates them offline (no board, no server).
Run from any directory; the NT4 server's persist file goes to a temp directory.
"""

import argparse
import json
import math
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LOG_PORT = 6810
WIDGET_KINDS = [
    "numeric",
    "string",
    "boolean",
    "number_bar",
    "radial_gauge",
    "voltage_view",
    "match_time",
    "color_view",
]
LOOP = re.compile(r"loop: (\d+) iters/s.*heapmin=(\d+) lvmax=(\d+)%")


def widget(page, i):
    """Widget i of page `page`: its own topic, two per row in landscape, one per row in portrait."""
    kind = WIDGET_KINDS[i]
    w = {"type": kind, "topic": f"/Soak/P{page}/W{i}", "label": f"P{page} {kind}"[:31]}
    if kind in ("numeric", "number_bar", "radial_gauge"):
        w["decimals"] = 1
    if kind in ("number_bar", "radial_gauge"):
        w.update(min=0, max=100)
    w["landscape"] = {"at": [(i % 2) * 4, i // 2], "size": [4, 1]}
    w["portrait"] = {"at": [0, i], "size": [4, 1]}
    return w


def page_doc(page):
    return {
        "version": 1,
        "order": page,
        "landscape": {"grid": [8, 4]},
        "portrait": {"grid": [4, 8]},
        "widgets": [widget(page, i) for i in range(len(WIDGET_KINDS))],
    }


def check(pages):
    with tempfile.TemporaryDirectory() as tmp:
        for p in range(1, pages + 1):
            path = Path(tmp) / f"Soak{p}.json"
            path.write_text(json.dumps(page_doc(p)), encoding="utf-8")
            r = subprocess.run(
                [sys.executable, str(ROOT / "scripts" / "publish-page.py"), "--check", str(path)],
                capture_output=True,
                text=True,
            )
            if r.returncode != 0:
                print(f"Soak{p}: {r.stdout}{r.stderr}")
                return 1
    print(f"{pages} pages of {len(WIDGET_KINDS)} widgets validate")
    return 0


class Log(threading.Thread):
    """Reads the board's debug-log datagrams; keeps the newest loop line's numbers."""

    def __init__(self):
        super().__init__(daemon=True)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("0.0.0.0", LOG_PORT))
        self.iters = self.heapmin = self.lvmax = None
        self.lines = 0

    def run(self):
        while True:
            data, _ = self.sock.recvfrom(2048)
            self.lines += 1
            m = LOOP.search(data.decode("utf-8", "replace"))
            if m:
                self.iters, self.heapmin, self.lvmax = (int(g) for g in m.groups())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--from", dest="first", type=int, default=4, help="pages to start with (default 4)")
    ap.add_argument("--to", type=int, default=16, help="pages to stop at (default 16)")
    ap.add_argument("--dwell", type=float, default=30.0, help="seconds to run at each page count (default 30)")
    ap.add_argument("--cycle", type=float, default=1.5, help="seconds on each page while cycling (default 1.5)")
    ap.add_argument("--min-heap", type=int, default=2048, help="degraded below this free heap, bytes (default 2048)")
    ap.add_argument("--max-lvmax", type=int, default=90, help="degraded above this LVGL pool use, percent (default 90)")
    ap.add_argument("--min-iters", type=int, default=3000, help="degraded below this loop rate, iters/s (default 3000)")
    ap.add_argument("--check", action="store_true", help="only validate the generated pages offline")
    ap.add_argument("--device", help="device ID of the board to read status from, when several are connected")
    args = ap.parse_args()
    if args.check:
        return check(args.to)

    sys.path.insert(0, str(ROOT / "scripts"))
    from canary_devices import device_topic, find_devices, parse_device_id
    from ntcore_import import require_ntcore

    ntcore = require_ntcore()

    log = Log()
    log.start()
    inst = ntcore.NetworkTableInstance.getDefault()
    inst.startServer(str(Path(tempfile.mkdtemp()) / "networktables.json"))
    pubs = {}
    for p in range(1, args.to + 1):
        for i, kind in enumerate(WIDGET_KINDS):
            topic = f"/Soak/P{p}/W{i}"
            if kind == "boolean":
                pubs[topic] = inst.getBooleanTopic(topic).publish()
            elif kind in ("string", "color_view"):
                pubs[topic] = inst.getStringTopic(topic).publish()
            else:
                pubs[topic] = inst.getDoubleTopic(topic).publish()
    page_pubs = {p: inst.getStringTopic(f"/Canary/Pages/Soak{p}").publish() for p in range(1, args.to + 1)}
    active = inst.getStringTopic("/Canary/ActivePage").publish()
    stop = threading.Event()

    def drive():
        t = 0.0
        while not stop.is_set():
            t += 0.05
            for topic, pub in pubs.items():
                kind = WIDGET_KINDS[int(topic.rsplit("W", 1)[1])]
                phase = (hash(topic) % 100) / 15.0
                v = 50 + 45 * math.sin(t + phase)
                if kind == "boolean":
                    pub.set(math.sin(t + phase) > 0)
                elif kind == "string":
                    pub.set(f"value {v:6.2f}")
                elif kind == "color_view":
                    pub.set("#%02x%02x%02x" % (int(v * 2.5), 128, int(255 - v * 2.5)))
                elif kind == "voltage_view":
                    pub.set(7 + v / 100 * 6)
                elif kind == "match_time":
                    pub.set(150 - (t % 150))
                else:
                    pub.set(v)
            stop.wait(0.05)

    threading.Thread(target=drive, daemon=True).start()
    print("waiting for the board to connect ...")
    while not inst.getConnections():
        time.sleep(0.5)

    # A board publishes its status once its clock is synced, a moment after connecting.
    found = find_devices(ntcore, inst, timeout=30.0, settle=2.0)
    device = parse_device_id(args.device) if args.device else (found[0] if len(found) == 1 else None)
    if device not in found:
        print(f"boards reporting: {', '.join(found) or 'none'}. Give --device with one of them.")
        stop.set()
        return 1
    status = inst.getStringTopic(device_topic(device, "Status/Pages")).subscribe("")

    last_safe = None
    print(f"{'pages':>5} {'heapmin':>8} {'lvmax':>6} {'iters/s':>8} {'ok':>6} {'drops':>6}  verdict")
    for n in range(args.first, args.to + 1):
        for p in range(1, n + 1):
            page_pubs[p].set(json.dumps(page_doc(p)))
        drops = 0
        connected = len(inst.getConnections()) > 0
        end = time.time() + args.dwell
        k = 0
        while time.time() < end:
            active.set(f"Soak{(k % n) + 1}")
            k += 1
            time.sleep(args.cycle)
            now = len(inst.getConnections()) > 0
            if connected and not now:
                drops += 1
            connected = now
        text = status.get()
        ok = len(re.findall(r'"Soak\d+":"ok"', text))
        reasons = []
        if ok < n:
            reasons.append(f"only {ok} of {n} pages ok")
        if log.heapmin is None:
            reasons.append("no log lines (is this a dev build?)")
        else:
            if log.heapmin < args.min_heap:
                reasons.append(f"heap {log.heapmin} B")
            if log.lvmax > args.max_lvmax:
                reasons.append(f"LVGL pool {log.lvmax}%")
            if log.iters < args.min_iters:
                reasons.append(f"loop {log.iters}/s")
        if drops:
            reasons.append(f"{drops} connection drop(s)")
        print(
            f"{n:>5} {log.heapmin!s:>8} {log.lvmax!s:>6} {log.iters!s:>8} {ok:>6} {drops:>6}  "
            f"{'DEGRADED: ' + ', '.join(reasons) if reasons else 'ok'}"
        )
        if reasons:
            break
        last_safe = n
    stop.set()
    print(f"last safe page count: {last_safe if last_safe is not None else 'none (below --from)'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
