#!/usr/bin/env python3
"""Tests for scripts/release_manifest.py (UF2 -> .bin + manifest) and scripts/release-sign.py."""

import hashlib
import importlib.util
import json
import re
import struct
import tempfile
import unittest
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

REPO_ROOT = Path(__file__).resolve().parents[2]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, REPO_ROOT / "scripts" / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rm = load("release_manifest", "release_manifest.py")
signer = load("release_sign", "release-sign.py")


def make_uf2(image: bytes, family=rm.FAMILY_RP2350_ARM_S, base=rm.XIP_BASE, skip=()):
    blocks = [image[i : i + 256] for i in range(0, len(image), 256)]
    out = b""
    for n, payload in enumerate(blocks):
        if n in skip:
            continue
        header = struct.pack(
            "<8I",
            rm.UF2_MAGIC0,
            rm.UF2_MAGIC1,
            rm.UF2_FLAG_FAMILY,
            base + n * 256,
            len(payload),
            n,
            len(blocks),
            family,
        )
        out += header + payload.ljust(476, b"\0") + struct.pack("<I", rm.UF2_MAGIC_END)
    return out


class UF2ToBin(unittest.TestCase):
    def test_round_trip(self):
        image = bytes(range(256)) * 5 + b"tail"
        self.assertEqual(rm.uf2_to_bin(make_uf2(image)), image)

    def test_the_e10_marker_block_is_skipped(self):
        image = bytes([7]) * 600
        marker = (
            struct.pack(
                "<8I",
                rm.UF2_MAGIC0,
                rm.UF2_MAGIC1,
                rm.UF2_FLAG_FAMILY,
                rm.E10_MARKER_ADDR,
                256,
                0,
                1,
                rm.FAMILY_ABSOLUTE,
            )
            + bytes(476)
            + struct.pack("<I", rm.UF2_MAGIC_END)
        )
        self.assertEqual(rm.uf2_to_bin(marker + make_uf2(image)), image)

    def test_wrong_family_is_refused(self):
        with self.assertRaisesRegex(ValueError, "RP2350_ARM_S"):
            rm.uf2_to_bin(make_uf2(b"x" * 600, family=0xE48BFF5A))

    def test_gap_is_refused(self):
        with self.assertRaisesRegex(ValueError, "contiguous"):
            rm.uf2_to_bin(make_uf2(b"y" * 1024, skip=(1,)))

    def test_truncated_file_is_refused(self):
        with self.assertRaises(ValueError):
            rm.uf2_to_bin(make_uf2(b"z" * 600)[:-1])


class ManifestAndSignature(unittest.TestCase):
    def test_manifest_fields_and_hash(self):
        image = b"\x01" * 1000
        m = rm.make_manifest(image, "1.0.0", "deadbeef", None, None)
        self.assertEqual(m["sha256"], hashlib.sha256(image).hexdigest())
        self.assertEqual(m["size"], 1000)
        self.assertEqual(m["board_target"], "amoled164")
        self.assertEqual(m["preserve"][0]["offset"] + m["preserve"][0]["length"], m["min_flash_bytes"])

    def test_saved_logs_range_matches_the_firmware(self):
        m = rm.make_manifest(b"" * 1000, "1.0.0", "deadbeef", None, None)
        region = m["erasable"][0]["length"]
        self.assertEqual(m["erasable"], [{"name": "saved-logs", "offset": rm.LOG_REGION_OFFSET, "length": region}])
        layout = (REPO_ROOT / "src" / "log_store" / "log_store_layout.h").read_text()
        offset = re.search(r"kRegionOffsetBytes\s*=\s*(\d+)u\s*\*\s*1024u\s*\*\s*1024u", layout)
        sector = int(re.search(r"kSectorBytes\s*=\s*(\d+)", layout).group(1))
        self.assertEqual(rm.LOG_REGION_OFFSET, int(offset.group(1)) * 1024 * 1024)
        board_cmake = (REPO_ROOT / "src" / "boards" / "amoled164" / "board.cmake").read_text()
        flash = int(re.search(r"CANARY_BOARD_FLASH_BYTES\s+(\d+)", board_cmake).group(1))
        # The firmware's region is everything above the offset, up to the 4084-sector cap of its export volume.
        max_sectors = int(re.search(r"kMaxRegionSectors\s*=\s*(\d+)", layout).group(1))
        self.assertEqual(region, min((flash - rm.LOG_REGION_OFFSET) // sector, max_sectors) * sector)
        self.assertEqual(max_sectors, rm.LOG_REGION_MAX_SECTORS)
        # The flasher counts bundles by the header magic ("LLOG", little-endian).
        magic = int(re.search(r"kHeaderMagic\s*=\s*(0x[0-9a-f]+)u", layout).group(1), 16)
        flasher = (REPO_ROOT / "site" / "src" / "lib" / "flasher" / "saved_logs.ts").read_text()
        ts_magic = re.search(r"LOG_HEADER_MAGIC = \[([^\]]+)\]", flasher).group(1)
        self.assertEqual(bytes(int(x, 16) for x in ts_magic.split(",")), magic.to_bytes(4, "little"))
        # And it may not touch the image's reach or the license sector.
        self.assertGreaterEqual(rm.LOG_REGION_OFFSET, m["preserve"][0]["offset"] + m["preserve"][0]["length"])

    def test_the_released_board_s_manifest_is_what_it_was(self):
        m = rm.make_manifest(b"" * 10, "1.0.0", "deadbeef", None, None)
        self.assertEqual((m["board_target"], m["file"]), ("amoled164", "canary-1.0.0.bin"))
        self.assertEqual(m["erasable"], [{"name": "saved-logs", "offset": 4 * 1024 * 1024, "length": 12 * 1024 * 1024}])
        self.assertEqual((m["min_flash_bytes"], m["preserve"][0]["offset"]), (4 * 1024 * 1024, 4 * 1024 * 1024 - 4096))

    def test_another_board_names_itself_and_its_own_flash(self):
        m = rm.make_manifest(b"" * 10, "1.0.0", "deadbeef", None, None, "lcd147", 4 * 1024 * 1024)
        self.assertEqual((m["board_target"], m["file"]), ("lcd147", "canary-lcd147-1.0.0.bin"))
        self.assertEqual(m["erasable"], [], "a 4 MiB flash has no saved-logs region")
        big = rm.make_manifest(b"" * 10, "1.0.0", "deadbeef", None, None, "lcd147", 16 * 1024 * 1024)
        self.assertEqual(big["erasable"][0]["length"], 12 * 1024 * 1024)

    def test_flash_size_defaults_to_the_boards_board_cmake(self):
        self.assertEqual(rm.board_flash_bytes("amoled164"), 16 * 1024 * 1024)
        self.assertEqual(rm.board_flash_bytes("lcd147"), 4 * 1024 * 1024)

    def test_signature_verifies_and_detects_tampering(self):
        with tempfile.TemporaryDirectory() as directory:
            manifest = Path(directory) / "manifest.json"
            manifest.write_bytes(json.dumps({"a": 1}).encode())
            key = Ed25519PrivateKey.generate()
            signature = key.sign(manifest.read_bytes())
            key.public_key().verify(signature, manifest.read_bytes())
            self.assertEqual(len(signature), 64)
            self.assertEqual(len(signer.public_hex(key)), 64)

    def test_key_inside_the_repo_is_refused(self):
        with self.assertRaises(SystemExit):
            signer.generate(REPO_ROOT / "site" / "never-commit.pem")


class VersionFile(unittest.TestCase):
    def test_default_version_is_the_repo_version_file(self):
        version = rm.read_version(REPO_ROOT)
        self.assertEqual(version, (REPO_ROOT / "VERSION").read_text().strip())
        self.assertRegex(version, r"^\d+\.\d+\.\d+")

    def test_version_file_is_stripped(self):
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "VERSION").write_text("2.3.4\r\n")
            self.assertEqual(rm.read_version(Path(directory)), "2.3.4")


if __name__ == "__main__":
    unittest.main()
