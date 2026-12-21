"""Reads versions.env (the repo's pinned tool versions and download hashes) at the repo root."""

import re
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
PINS_FILE = REPO_ROOT / "versions.env"


def load_pins(path=None):
    """The KEY=value lines of a versions.env file as a dict. Blank lines and # comments are skipped."""
    pins = {}
    for number, raw in enumerate(Path(path or PINS_FILE).read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        key, sep, value = line.partition("=")
        if not sep or not key.strip():
            raise ValueError(f"{path or PINS_FILE}:{number}: expected KEY=value, got {raw!r}")
        pins[key.strip()] = value.strip()
    return pins


def is_sha256(value):
    """True for a real SHA-256 (64 hex digits); False for the PENDING placeholder or anything else."""
    return re.fullmatch(r"[0-9a-fA-F]{64}", value or "") is not None


def is_git_commit(value):
    """True for a full git commit hash (40 hex digits)."""
    return re.fullmatch(r"[0-9a-fA-F]{40}", value or "") is not None
