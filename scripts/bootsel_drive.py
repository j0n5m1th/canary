"""Shared RPI-RP2 mass-storage drive detection (Windows, macOS, Linux), used by both
flash-bootsel.py (which needs the drive to already be mounted) and
trigger-bootsel.py (which polls for it to appear after remotely rebooting
the board into BOOTSEL over NT4 -- see docs/nt4-api.md's BootselMode entry).
"""

import platform
import string
from pathlib import Path

# The ROM bootloader's mass-storage volume label depends on the chip, not
# just "RPI-RP2" -- confirmed on real hardware here: an RP2350 (this
# project's pico2 target, PICO_PLATFORM rp2350-arm-s in CMakeLists.txt)
# mounts as "RP2350", not "RPI-RP2" (that's RP2040's label). Checking both
# means this keeps working if the target board ever changes.
BOOTSEL_VOLUME_LABELS = ("RPI-RP2", "RP2350")


def find_rpi_rp2_drive_windows():
    import ctypes

    kernel32 = ctypes.windll.kernel32
    bitmask = kernel32.GetLogicalDrives()
    for i, letter in enumerate(string.ascii_uppercase):
        if not (bitmask >> i) & 1:
            continue
        root = f"{letter}:\\"
        volume_name = ctypes.create_unicode_buffer(261)
        ok = kernel32.GetVolumeInformationW(ctypes.c_wchar_p(root), volume_name, 261, None, None, None, None, 0)
        if ok and volume_name.value in BOOTSEL_VOLUME_LABELS:
            return root
    return None


def find_rpi_rp2_drive_macos(volumes_root="/Volumes"):
    """macOS mounts every volume at /Volumes/<label>."""
    root = Path(volumes_root)
    for label in BOOTSEL_VOLUME_LABELS:
        candidate = root / label
        if candidate.is_dir():
            return str(candidate)
    return None


def find_rpi_rp2_drive_posix(proc_mounts="/proc/mounts", media_roots=("/media", "/run/media")):
    try:
        mounts = Path(proc_mounts).read_text()
    except OSError:
        mounts = ""
    for line in mounts.splitlines():
        parts = line.split()
        if len(parts) >= 2 and Path(parts[1]).name in BOOTSEL_VOLUME_LABELS:
            return parts[1]

    for base in media_roots:
        base_path = Path(base)
        if not base_path.is_dir():
            continue
        for label in BOOTSEL_VOLUME_LABELS:
            for candidate in base_path.glob(f"*/{label}"):
                if candidate.is_dir():
                    return str(candidate)
    return None


def find_rpi_rp2_drive():
    if platform.system() == "Windows":
        return find_rpi_rp2_drive_windows()
    if platform.system() == "Darwin":
        return find_rpi_rp2_drive_macos()
    return find_rpi_rp2_drive_posix()
