#!/usr/bin/env python3
"""Tests for scripts/check-release-image.py: the UF2 reader, log-tag discovery and the leak check."""

import importlib.util
import struct
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("check_release_image", REPO_ROOT / "scripts" / "check-release-image.py")
assert SPEC is not None and SPEC.loader is not None
cri = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cri)


def uf2(payload_by_address, flags=0):
    """A UF2 file with one block per (address, bytes) pair."""
    blocks = []
    count = len(payload_by_address)
    for number, (address, payload) in enumerate(sorted(payload_by_address.items())):
        header = struct.pack(
            "<IIIIIIII",
            cri.UF2_MAGIC_START0,
            cri.UF2_MAGIC_START1,
            flags,
            address,
            len(payload),
            number,
            count,
            0xE48BFF59,
        )
        body = payload + bytes(476 - len(payload))
        blocks.append(header + body + struct.pack("<I", cri.UF2_MAGIC_END))
    return b"".join(blocks)


class ReadImage(unittest.TestCase):
    def read(self, data, name="image.uf2"):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / name
            path.write_bytes(data)
            return cri.read_image(path)

    def test_payloads_are_joined_in_address_order(self):
        data = uf2({0x10000100: b"BBBB", 0x10000000: b"AAAA"})
        self.assertEqual(self.read(data), b"AAAABBBB")

    def test_a_string_straddling_two_blocks_is_found(self):
        data = uf2({0x10000000: b"xx[NT4", 0x10000100: b"] closing"})
        image = self.read(data)
        self.assertEqual(cri.find_leaks(image, {"NT4"}, ()), ["[NT4]"])

    def test_a_raw_bin_is_read_as_is(self):
        self.assertEqual(self.read(b"raw bytes", name="image.bin"), b"raw bytes")

    def test_blocks_not_for_main_flash_are_skipped(self):
        data = uf2({0x10000000: b"flash"}) + uf2({0x20000000: b"family"}, flags=cri.UF2_FLAG_NOT_MAIN_FLASH)
        self.assertEqual(self.read(data), b"flash")

    def test_garbage_and_truncated_files_are_rejected(self):
        with self.assertRaises(cri.ImageError):
            self.read(b"not a uf2 file at all" * 40)
        with self.assertRaises(cri.ImageError):
            self.read(uf2({0x10000000: b"abc"})[:300])


class FindLeaks(unittest.TestCase):
    def test_a_clean_image_has_no_leaks(self):
        self.assertEqual(cri.find_leaks(b"labels and fonts only", {"NT4", "Alerts"}, ("tcp_write failed",)), [])

    def test_a_tag_must_be_followed_by_a_space_to_count(self):
        # "[MED] battery" is an on-screen alert prefix, not a log line; and a bare "[NT4]" is not a log line either.
        self.assertEqual(cri.find_leaks(b"[NT4]", {"NT4"}, ()), [])
        self.assertEqual(cri.find_leaks(b"[NT4] closing: x", {"NT4"}, ()), ["[NT4]"])

    def test_extra_markers_are_found_without_a_tag(self):
        self.assertEqual(
            cri.find_leaks(b"..tcp_write failed: %d..", set(), ("tcp_write failed",)), ["tcp_write failed"]
        )


class BootLabels(unittest.TestCase):
    def test_labels_come_from_boot_trace_mark_calls(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "src").mkdir()
            (root / "src" / "a.cpp").write_text(
                'boot_trace_mark("amoled: gpio");\n'
                'boot_trace_mark( "board: init_lvgl()" );\n'
                "boot_trace_mark(label);\n"
                'other("not a label");\n',
                encoding="utf-8",
            )
            self.assertEqual(cri.discover_boot_labels(root), {"amoled: gpio", "board: init_lvgl()"})

    def test_a_label_in_the_image_is_a_leak(self):
        self.assertEqual(cri.find_label_leaks(b"..amoled: gpio..", {"amoled: gpio", "board: x"}), ["amoled: gpio"])
        self.assertEqual(cri.find_label_leaks(b"clean", {"amoled: gpio"}), [])

    def test_the_real_source_tree_has_labels(self):
        self.assertIn("main loop entered", cri.discover_boot_labels(REPO_ROOT))


class PathLeaks(unittest.TestCase):
    def test_this_checkouts_path_and_the_home_directory_are_found(self):
        image = b"..." + str(cri.REPO_ROOT).replace("\\", "/").encode() + b"/src/x.c..."
        self.assertTrue(cri.find_path_leaks(image))
        self.assertTrue(cri.find_path_leaks(b"x" + str(Path.home()).encode() + b"x"))

    def test_absolute_paths_of_any_machine_are_found(self):
        self.assertTrue(cri.find_path_leaks(b"C:/Users/someone/work/lvgl/src/lv_obj.c"))
        self.assertTrue(cri.find_path_leaks(b"D:\\build\\canary\\main.c"))
        self.assertTrue(cri.find_path_leaks(b"/Users/someone/dev/x.c"))
        self.assertTrue(cri.find_path_leaks(b"/home/ci/work/x.c"))

    def test_relative_scrubbed_paths_and_ordinary_text_are_not(self):
        for clean in (
            b"./src/widgets/lv_pool_allocated.h",
            b"build/_deps/lvgl-src/src/core/lv_obj.c",
            b"sdk/src/rp2_common/pico_platform/platform_panic.c",
            b"http://192.168.7.1/status",
            b"Reading: 5/10",
            b"a/b/c",
        ):
            self.assertEqual(cri.find_path_leaks(clean), [], clean)


class DiscoverTags(unittest.TestCase):
    def write(self, root, relative, text):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def test_tags_come_from_log_and_printf_lines_only(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.write(
                root,
                "src/a.c",
                'debug_log_linef("[Alpha] x %d", 1);\n'
                'printf("[Beta] y\\n");\n'
                'DEBUG_LOG_TRACE("[Gamma:Sub] z");\n'
                'label = "[MED] battery";\n'
                'snprintf(line, n, "[Delta] w");\n',
            )
            self.write(root, "src/main.cpp", 'debug_log_uart_printf("[Main] hello");\n')
            self.assertEqual(cri.discover_tags(root), {"Alpha", "Beta", "Gamma:Sub", "Delta", "Main"})

    def test_the_real_source_tree_has_tags(self):
        tags = cri.discover_tags(REPO_ROOT)
        for expected in ("NT4", "SystemcoreDiag", "PageManager", "main"):
            self.assertIn(expected, tags)
        self.assertNotIn("MED", tags)  # an on-screen alert level, not a log tag


if __name__ == "__main__":
    unittest.main()
