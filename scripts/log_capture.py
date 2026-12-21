"""Shared helper for scripts that stream a live, potentially high-volume
feed to stdout -- the UDP debug log (udp-log-listen.py), an NT4 `watch`
(nt4-client.py) -- so both always mirror the full, unfiltered stream to a
timestamped file under logs/ and prune older auto-named captures instead
of accumulating them forever.

Unlike build.py/run-tests.py's single log file (overwritten in place on
every run), these are long-running listeners with no natural "done" point
to truncate at, so each run gets its own timestamped file and cleanup has
to happen some other way -- pruning down to the N most recent on startup.
Only files matching this script's own naming convention are ever touched;
an explicit --out path is never pruned.
"""

import datetime
import sys
from pathlib import Path


def default_log_path(repo_root, prefix, keep=20):
    """Prune old f"{prefix}-*.log" captures under logs/ down to `keep`
    (0 disables pruning), then return a fresh timestamped path there.
    """
    logs_dir = Path(repo_root) / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    prune_old_logs(logs_dir, prefix, keep)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    return str(logs_dir / f"{prefix}-{stamp}.log")


def prune_old_logs(logs_dir, prefix, keep):
    if keep <= 0:
        return
    captures = sorted(Path(logs_dir).glob(f"{prefix}-*.log"), key=lambda p: p.stat().st_mtime, reverse=True)
    for stale in captures[keep:]:
        try:
            stale.unlink()
        except OSError as exc:
            print(f"WARNING: could not prune old log {stale}: {exc}", file=sys.stderr)
