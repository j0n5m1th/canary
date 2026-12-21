#!/usr/bin/env python3
"""Listen for canary's UDP debug-log stream and print it live.

The firmware sends every debug_log_line()/debug_log_trace_linef()/
DEBUG_LOG_TRACE() call (see src/debug_log.h) as a sequence-numbered UDP
datagram, unicast to the host at the far end of the USB link (the NT4
server address it is using), port 6810 by default, independent of whether NT4 is
connected. This is a replacement for a physical UART capture: run this on
the host connected to the board over USB (the same link WPILib sim or a
Systemcore would use).

Each printed line is prefixed with a wall-clock receive timestamp, ahead of
the firmware's own sequence number -- a gap in that sequence number means a
dropped UDP datagram, not necessarily a firmware problem.

Each line also carries the board's own to_ms_since_boot() timestamp in
brackets after the sequence number (e.g. "#0000000042 [0000123456] ..."),
so events can be ordered/correlated by board time directly instead of
relying on UDP delivery/receipt order.

The full, unfiltered stream is always appended to a log file (--out, or a
timestamped file under logs/ by default) -- a busy capture can run to
thousands of lines (see CLAUDE.md), which is fine on disk but expensive to
read back through a tool that captures stdout into an LLM context window.
Pass --grep to also narrow what's echoed to stdout live; the log file on
disk is never filtered, so nothing is lost -- read the rest of it back
with a targeted grep/tail instead of a wider unfiltered capture.

Every run under the default logs/ path prunes older auto-named captures
first, keeping only the --keep-logs most recent (default 20) -- these
accumulate one new file per run with no other cleanup, unlike build.py/
run-tests.py's single log file that's overwritten in place each time.
Only files this script created itself (logs/udp-log-*.log) are ever
touched; an explicit --out path is never pruned.
"""

import argparse
import datetime
import re
import socket
import sys
from pathlib import Path

from log_capture import default_log_path


def parse_args():
    parser = argparse.ArgumentParser(description="Listen for canary's UDP debug-log stream.")
    parser.add_argument("--port", type=int, default=6810, help="UDP port to listen on (default: 6810)")
    parser.add_argument("--bind", default="0.0.0.0", help="Local address to bind (default: 0.0.0.0)")
    parser.add_argument(
        "--out",
        help="Append each line to this file (default: logs/udp-log-<timestamp>.log, "
        "created under the repo root). The full stream always goes here "
        "regardless of --grep.",
    )
    parser.add_argument(
        "--grep",
        help="Case-insensitive regex; only lines matching it are printed to stdout. "
        "The log file on disk is unaffected -- use this to keep a live/bounded "
        "capture from flooding stdout while still keeping the full record on disk.",
    )
    parser.add_argument(
        "--keep-logs",
        type=int,
        default=20,
        help="When using the default logs/udp-log-<timestamp>.log path, delete all "
        "but the N most recent such files before starting (default: 20). Has "
        "no effect with an explicit --out. 0 disables pruning.",
    )
    return parser.parse_args()


def main():
    args = parse_args()

    if args.out:
        out_path = args.out
    else:
        repo_root = Path(__file__).resolve().parent.parent
        out_path = default_log_path(repo_root, "udp-log", keep=args.keep_logs)

    grep_re = re.compile(args.grep, re.IGNORECASE) if args.grep else None
    out_file = open(out_path, "a", encoding="utf-8", errors="replace")

    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind((args.bind, args.port))
        print(f"Listening for canary debug log on {args.bind}:{args.port} ...", file=sys.stderr)
        print(f"Full stream logged to {out_path}", file=sys.stderr)
        if grep_re is not None:
            print(f"Only echoing lines matching /{args.grep}/i to stdout", file=sys.stderr)

        try:
            while True:
                data, addr = sock.recvfrom(2048)
                timestamp = datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]
                line = data.decode("utf-8", errors="replace").rstrip("\n")
                out = f"[{timestamp}] ({addr[0]}) {line}"
                # The log file always gets every line, unfiltered.
                out_file.write(out + "\n")
                out_file.flush()
                if grep_re is None or grep_re.search(out):
                    # flush=True: stdout is fully buffered (not line-buffered)
                    # once redirected to a pipe, e.g. when a bounded `timeout`
                    # kills this process to capture a short window of output --
                    # without an explicit flush, buffered lines are lost with
                    # the process instead of reaching the reader.
                    print(out, flush=True)
        finally:
            out_file.close()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except Exception as exc:  # pragma: no cover - CLI utility
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
