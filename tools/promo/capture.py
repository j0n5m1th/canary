#!/usr/bin/env python3
"""Records live data from a real Systemcore / robot into a scenario file the promo can play back.

    # Systemcore internal hub (port 6810): the rows the Overview and System pages show
    python tools/promo/capture.py --host 172.30.0.1 --port 6810 --seconds 30 --out tools/promo/captures/systemcore.txt --hub

    # A robot's (or WPILib sim's) own NT4 server: any topics you name
    python tools/promo/capture.py --host 127.0.0.1 --seconds 20 --out tools/promo/captures/robot.txt \
        --topic /Robot/Battery/Voltage --topic /SmartDashboard/Flywheel

Each sample becomes one scenario line (`prov ...` for the hub's text rows, `set double|bool|string` for NT4
topics) with its time in ms from the start of the capture. Splice the file into a scenario at the moment it
should start with the `include` verb, e.g. `32800 include captures/systemcore.txt`: lines are shifted by that
time, so a 30 s capture plays back as the same 30 s of numbers. Rates are throttled to --hz (default 2) so a
250 Hz odometry topic does not make a 200 k line file.

Not captured (no source this script can reach): the five CAN buses' health/utilization and the radio's
signal / SNR / trip rows. The firmware reads those through its own HTTP and hub clients; script them with
`can` and `prov radio.*` lines (see README "Hardware captures").
"""

import argparse
import sys
import time
from pathlib import Path

try:
    import ntcore
except ImportError:
    sys.exit("pyntcore is required: pip install pyntcore")

# The Systemcore hub's /sys table -> the promo provider key that row feeds (see src/systemcore_diag/).
HUB = {
    "/sys/cpu": ("prov", "sys.cpu", lambda v: f"{v:.1f}%"),
    "/sys/temp": ("prov", "sys.temp", lambda v: f"{v:.1f}°C"),
    "/sys/storageavail": ("prov", "sys.storage", lambda v: f"{v / 1e9:.1f} GB"),
    "/sys/ramAvail": ("prov", "sys.ram", lambda v: f"{v / 1e9:.1f} GB"),
    "/sys/osver": ("prov", "sys.osver", str),
    "/sys/emmc/status": ("prov", "sys.emmc", str),
    "/sys/teamnum": ("prov", "sys.team", lambda v: str(int(v))),
    "/sys/battery": ("prov", "sys.battery", lambda v: f"{v:.2f}"),
    "/Netcomm/Status/HasUserCode": ("prov", "sys.code_running", lambda v: "1" if v else "0"),
}


def pct(s):
    from urllib.parse import quote

    return quote(str(s), safe="/")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=5810)
    ap.add_argument("--seconds", type=float, default=20)
    ap.add_argument("--hz", type=float, default=2.0, help="max samples per second per topic")
    ap.add_argument("--out", required=True)
    ap.add_argument("--hub", action="store_true", help="capture the Systemcore /sys table (use --port 6810)")
    ap.add_argument("--topic", action="append", default=[], help="an NT4 topic to record (repeatable)")
    args = ap.parse_args()

    inst = ntcore.NetworkTableInstance.create()
    inst.startClient4("canary-promo-capture")
    inst.setServer(args.host, args.port)
    topics = list(args.topic) + (list(HUB) if args.hub else [])
    subs = {t: inst.getTopic(t).genericSubscribe() for t in topics}
    t0 = time.time()
    last = {}
    lines = []
    while time.time() - t0 < args.seconds:
        now = time.time() - t0
        for t, sub in subs.items():
            v = sub.get()
            if not v.isValid() or now - last.get(t, -9) < 1.0 / args.hz:
                continue
            last[t] = now
            ms = int(now * 1000)
            kind = v.type()
            val = v.value()
            if t in HUB:
                verb, key, fmt = HUB[t]
                if verb == "prov":
                    lines.append(f"{ms} prov {key} {pct(fmt(val))}")
                else:
                    lines.append(f"{ms} set double {pct(key)} {val:.3f}")
            elif kind == ntcore.NetworkTableType.kBoolean:
                lines.append(f"{ms} set bool {pct(t)} {1 if val else 0}")
            elif kind in (
                ntcore.NetworkTableType.kDouble,
                ntcore.NetworkTableType.kInteger,
                ntcore.NetworkTableType.kFloat,
            ):
                lines.append(f"{ms} set double {pct(t)} {float(val):.4f}")
            elif kind == ntcore.NetworkTableType.kString:
                lines.append(f"{ms} set string {pct(t)} {pct(val)}")
        time.sleep(0.02)
    inst.stopClient()
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    header = (
        f"# captured {time.strftime('%Y-%m-%d %H:%M:%S')} from {args.host}:{args.port}, "
        f"{args.seconds:.0f} s, {len(lines)} samples. Play back with: <t> include <this file>\n"
    )
    Path(args.out).write_text(header + "\n".join(lines) + "\n", encoding="utf-8")
    print(f"{len(lines)} samples -> {args.out}", file=sys.stderr)
    if not lines:
        print("warning: nothing was received (wrong host/port, or the topics do not exist)", file=sys.stderr)


if __name__ == "__main__":
    main()
