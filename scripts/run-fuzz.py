#!/usr/bin/env python3
"""Build and run the libFuzzer harnesses in tests/fuzz/ (the network parsers).

Needs Clang (libFuzzer is part of its runtime): Linux or macOS, or Windows with LLVM. The harnesses
are configured through the `host-fuzz` preset in tests/CMakePresets.json into tests/build-fuzz/.
Each runs for --seconds (default 60) against its seed corpus. A crash, timeout or out-of-memory
input is written to tests/fuzz/crashes/ (ignored by git) and the script exits 1. Turn the file into a
regression case in the matching unit test before fixing the bug.

    python scripts/run-fuzz.py                       # every harness, 60 s each
    python scripts/run-fuzz.py --seconds 3600 fuzz_page_def
    python scripts/run-fuzz.py --list
    python scripts/run-fuzz.py --replay tests/fuzz/crashes/fuzz_page_def-crash-1234   # re-run one input
"""

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

from fs_util import force_rmtree

REPO_ROOT = Path(__file__).resolve().parent.parent
TEST_DIR = REPO_ROOT / "tests"
BUILD_DIR = TEST_DIR / "build-fuzz"
CRASH_DIR = TEST_DIR / "fuzz" / "crashes"
PAGES_CORPUS = TEST_DIR / "data" / "pages"

# Harness name -> extra libFuzzer options. -max_len bounds the inputs to what the real code can see
# (a page document is at most 8000 bytes; a camera frame buffer is much bigger than a header).
TARGETS = {
    "fuzz_nt4_ws_frame": [],
    "fuzz_nt4_binary_frame": [],
    "fuzz_nt4_announce": ["-max_len=8192"],
    "fuzz_page_def": ["-max_len=8200"],
    "fuzz_mjpeg": ["-max_len=16384"],
    "fuzz_hub_radio": ["-max_len=8192"],
    "fuzz_nt4_stream": ["-max_len=16384"],
}


def _record(topic_id, type_code, value):
    """A NetworkTables binary record [id, timestamp 0, type, value] as MessagePack."""
    return bytes([0x94, topic_id, 0x00, type_code]) + value


def _mjpeg_stream():
    frame_a = bytes([0xFF, 0xD8, 0x01, 0xFF, 0x00, 0x02, 0xFF, 0xD8, 0x03, 0xFF, 0xD9])
    frame_b = bytes([0xFF, 0xD8, 0xAA, 0xBB, 0xFF, 0xD9])
    head = b"HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace;boundary=bdry\r\n\r\n"
    part = b"--bdry\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n"
    return head + part % len(frame_a) + frame_a + b"\r\n" + part % len(frame_b) + frame_b + b"\r\n--bdry\r\n"


def _ws_frame(opcode, payload):
    """An unmasked server-to-client WebSocket frame (payload under 126 bytes uses the short form)."""
    if len(payload) < 126:
        return bytes([0x80 | opcode, len(payload)]) + payload
    return bytes([0x80 | opcode, 126, len(payload) >> 8, len(payload) & 0xFF]) + payload


def seeds():
    """Small hand-made seeds (the same shapes the unit tests use) for the harnesses with no corpus
    under tests/data/. Returns {harness: {file name: bytes}}."""
    announce = (
        b'[{"method":"announce","params":{"id":7,"name":"/FMSInfo/IsRedAlliance","type":"boolean","properties":{}}},'
        b'{"method":"unannounce","params":{"name":"\\/x","id":4}}]'
    )
    double_value = bytes([0xCB, 0x40, 0x0C, 0, 0, 0, 0, 0, 0])
    binary = {
        "bool": _record(1, 0, b"\xc3"),
        "int": _record(2, 2, b"\x03"),
        "float": _record(3, 3, bytes([0xCA, 0x3F, 0x80, 0, 0])),
        "double": _record(4, 1, double_value),
        "string": _record(5, 4, b"\xa5REKIL"),
        "string_array": _record(10, 0x14, b"\x91\xa2hi"),
        "double_array": _record(9, 0x11, b"\x92" + double_value + double_value),
        "raw": _record(11, 5, bytes([0xC4, 0x03, 0xAA, 0xBB, 0xCC])),
        "two_records": _record(1, 0, b"\xc3") + _record(2, 2, b"\x07"),
    }
    radio = (
        b'{"status":"ACTIVE","version":"VH-109_2.0.1","teamNumber":118,"networkStatus24":{"ssid":"FRC-118",'
        b'"isLinked":true,"signalDbm":-47,"noiseDbm":-92,"rxRateMbps":54.0,"dataAgeMs":120},'
        b'"networkStatus6":{"isLinked":false,"bandwidthUsedMbps":0.0}}'
    )
    stream_text = _ws_frame(0x1, announce)
    stream_binary = _ws_frame(0x2, _record(1, 2, bytes([3])) + _record(2, 2, bytes([7])))
    return {
        "fuzz_nt4_stream": {
            "announce_in_pieces": bytes([3, 7, 7, 40]) + stream_text,
            "binary_one_segment": bytes([0]) + stream_binary,
            "both_split": bytes([2, 5, 1]) + stream_text + stream_binary,
        },
        "fuzz_nt4_ws_frame": {
            "text_unmasked": bytes([0x81, 0x02]) + b"hi",
            "text_masked": bytes([0x81, 0x82, 0x12, 0x34, 0x56, 0x78, 0x7A, 0x5D]),
            "len126": bytes([0x82, 126, 0x00, 0x80]) + bytes(128),
            "len127": bytes([0x82, 127, 0, 0, 0, 0, 0, 0, 0, 0x04]) + bytes(4),
            "ping": bytes([0x89, 0x00]),
            "close": bytes([0x88, 0x02, 0x03, 0xE8]),
        },
        "fuzz_nt4_binary_frame": binary,
        "fuzz_nt4_announce": {"announce": announce, "empty_array": b"[]"},
        "fuzz_mjpeg": {"stream": bytes([7]) + _mjpeg_stream(), "headers_only": bytes([1]) + _mjpeg_stream()[:60]},
        "fuzz_hub_radio": {
            "hub_text": b"\x00" + announce.replace(b'"id":7', b'"id":42'),
            "hub_binary": b"\x01" + _record(7, 1, double_value),
            "radio": b"\x02" + radio,
            "radio_truncated": b"\x02" + radio[:90],
        },
    }


def prepare_seeds():
    """(Re)writes tests/build-fuzz/seeds/<harness>/ and returns that folder."""
    root = BUILD_DIR / "seeds"
    if root.exists():
        force_rmtree(root)
    for target, files in seeds().items():
        folder = root / target
        folder.mkdir(parents=True)
        for name, data in files.items():
            (folder / name).write_bytes(data)
    # The page corpus is the existing tests/data/pages files (valid and invalid documents).
    folder = root / "fuzz_page_def"
    folder.mkdir(parents=True, exist_ok=True)
    for kind in ("valid", "invalid"):
        for source in sorted((PAGES_CORPUS / kind).glob("*.json")):
            shutil.copyfile(source, folder / f"{kind}_{source.name}")
    return root


def find_executable(name):
    # tests/fuzz/ is a subdirectory of the test build, so the harnesses land in <build>/fuzz/ (CMake keeps the layout).
    for folder in (BUILD_DIR / "fuzz", BUILD_DIR):
        if (folder / name).is_file():
            return folder / name
    return None


def build(targets, verbose):
    steps = [
        ["cmake", "--preset", "host-fuzz"],
        ["cmake", "--build", "--preset", "host-fuzz", "--target", *targets],
    ]
    for cmd in steps:
        print("==>", " ".join(cmd))
        result = subprocess.run(cmd, cwd=TEST_DIR, capture_output=not verbose, text=True, errors="replace")
        if result.returncode != 0:
            if not verbose:
                sys.stdout.write((result.stdout or "")[-6000:] + (result.stderr or "")[-6000:])
            print(f"!! {' '.join(cmd[:2])} failed (exit {result.returncode})")
            return False
    return True


def summarize(output):
    """The executed-inputs and coverage numbers from libFuzzer's final stats, for the report."""
    executed = re.search(r"stat::number_of_executed_units:\s*(\d+)", output)
    seconds = re.search(r"stat::average_exec_per_sec:\s*(\d+)", output)
    done = re.findall(r"#\d+\s+(?:DONE|INITED)\s+cov:\s*(\d+)\s+ft:\s*(\d+)", output)
    coverage = done[-1] if done else ("?", "?")
    return (
        f"executions={executed.group(1) if executed else '?'} "
        f"exec/s={seconds.group(1) if seconds else '?'} cov={coverage[0]} features={coverage[1]}"
    )


def run_target(name, seconds, seed_root, verbose):
    exe = find_executable(name)
    if exe is None:
        print(f"!! {name}: executable not found under {BUILD_DIR}")
        return False
    corpus = BUILD_DIR / "corpus" / name
    corpus.mkdir(parents=True, exist_ok=True)
    CRASH_DIR.mkdir(parents=True, exist_ok=True)
    log_dir = BUILD_DIR / "logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    before = {p.name for p in CRASH_DIR.glob(f"{name}-*")}
    cmd = [
        str(exe),
        f"-max_total_time={seconds}",
        f"-artifact_prefix={CRASH_DIR.as_posix()}/{name}-",
        "-print_final_stats=1",
        "-timeout=10",
        "-rss_limit_mb=2048",
        *TARGETS[name],
        str(corpus),
        str(seed_root / name),
    ]
    print(f"==> {name}: {seconds} s")
    result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    (log_dir / f"{name}.log").write_text(result.stdout, encoding="utf-8")
    if verbose:
        print(result.stdout)
    new = sorted(p.name for p in CRASH_DIR.glob(f"{name}-*") if p.name not in before)
    if result.returncode != 0 or new:
        print(f"!! {name}: FAILED (exit {result.returncode}); crash files: {', '.join(new) or 'none written'}")
        print("".join(result.stdout.splitlines(keepends=True)[-40:]))
        print(f"(full output: {log_dir / (name + '.log')})")
        return False
    print(f"OK: {name}: {summarize(result.stdout)}")
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("targets", nargs="*", help="harnesses to run (default: all; see --list)")
    parser.add_argument("--seconds", type=int, default=60, help="time per harness (default 60)")
    parser.add_argument("--list", action="store_true", help="list the harnesses and exit")
    parser.add_argument("--clean", action="store_true", help="delete tests/build-fuzz first (drops the corpus)")
    parser.add_argument("--no-build", action="store_true", help="run the harnesses already built")
    parser.add_argument("--replay", metavar="FILE", help="run one input file through the harness named by its prefix")
    parser.add_argument("--verbose", "-v", action="store_true", help="show cmake and libFuzzer output")
    args = parser.parse_args()

    if args.list:
        print("\n".join(TARGETS))
        return 0
    if args.seconds < 1:
        parser.error("--seconds must be at least 1")

    if args.replay:
        file = Path(args.replay)
        name = next((t for t in TARGETS if file.name.startswith(t + "-")), None)
        if name is None:
            parser.error("--replay needs a file named <harness>-<anything>, as libFuzzer writes crashes")
        args.targets = [name]
    unknown = [t for t in args.targets if t not in TARGETS]
    if unknown:
        parser.error(f"unknown harness(es): {', '.join(unknown)} (see --list)")
    targets = args.targets or list(TARGETS)

    if shutil.which("clang") is None or shutil.which("clang++") is None:
        print("run-fuzz.py needs clang and clang++ on PATH (libFuzzer ships with Clang); none found.")
        print("The harnesses build and run in CI (the fuzz job in .github/workflows/ci.yml).")
        return 2

    if args.clean and BUILD_DIR.exists():
        force_rmtree(BUILD_DIR)
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    if not args.no_build and not build(targets, args.verbose):
        return 1

    if args.replay:
        exe = find_executable(targets[0])
        if exe is None:
            print(f"!! {targets[0]} is not built")
            return 1
        return subprocess.run([str(exe), args.replay]).returncode

    seed_root = prepare_seeds()
    failed = [t for t in targets if not run_target(t, args.seconds, seed_root, args.verbose)]
    if failed:
        print(f"!! failed: {', '.join(failed)}")
        return 1
    print(f"OK: {len(targets)} harness(es), {args.seconds} s each")
    return 0


if __name__ == "__main__":
    sys.exit(main())
