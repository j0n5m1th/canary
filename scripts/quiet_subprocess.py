"""Shared helper for build.py / run-tests.py: run a subprocess with its
combined stdout+stderr captured to a log file instead of streamed live,
printing a short pass/fail summary in its place.

A full two-target ninja build or an MSVC test build can be hundreds to
thousands of lines -- fine for a human watching a terminal, but expensive
to read back through a tool that captures stdout into an LLM context
window. Quiet mode keeps the full output on disk (for `Grep`/`tail`) and
only prints the tail of it when something actually fails, which is the
part that matters.

Pass verbose=True to fall back to live streaming (e.g. a human watching
interactively, or CI that already discards its own log).
"""

import subprocess
import sys


def run_step(cmd, log_path, label, verbose=False, tail_lines=60, cwd=None):
    print(f"==> {label}")
    with open(log_path, "a", encoding="utf-8", errors="replace") as log_f:
        log_f.write(f"\n=== {label}: {' '.join(cmd)} ===\n")
        log_f.flush()
        if verbose:
            proc = subprocess.Popen(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                bufsize=1,
                errors="replace",
                cwd=cwd,
            )
            lines = []
            for line in proc.stdout:
                print(line, end="")
                log_f.write(line)
                lines.append(line)
            proc.wait()
            returncode = proc.returncode
        else:
            result = subprocess.run(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                errors="replace",
                cwd=cwd,
            )
            lines = result.stdout.splitlines(keepends=True)
            log_f.writelines(lines)
            returncode = result.returncode

    if returncode != 0:
        tail = lines[-tail_lines:]
        print(f"!! {label} FAILED (exit {returncode}) -- last {len(tail)} of {len(lines)} line(s):")
        sys.stdout.writelines(tail)
        print(f"(full output: {log_path})")
    elif not verbose:
        warnings = sum(1 for line in lines if "warning" in line.lower())
        print(f"OK: {label} -- {len(lines)} line(s), {warnings} warning(s) -- log: {log_path}")
    return returncode
