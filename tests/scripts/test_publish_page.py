#!/usr/bin/env python3
"""scripts/publish-page.py's offline checks: it must accept exactly the pages the board accepts
(the shared corpus in tests/data/pages) and every example page, and name the problem otherwise."""

import argparse
import importlib.util
import json
import subprocess
import sys
import unittest
from unittest import mock
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = REPO_ROOT / "scripts" / "publish-page.py"
CORPUS = REPO_ROOT / "tests" / "data" / "pages"
EXAMPLES = REPO_ROOT / "examples" / "pages"

SPEC = importlib.util.spec_from_file_location("publish_page", SCRIPT)
assert SPEC is not None and SPEC.loader is not None
publish = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(publish)
import canary_devices as devices  # noqa: E402 (publish-page.py puts scripts/ on the path)


class CorpusTests(unittest.TestCase):
    def test_every_valid_page_is_accepted(self):
        for path in sorted((CORPUS / "valid").glob("*.json")):
            with self.subTest(path.name):
                self.assertEqual(publish.check_page_bytes(path.read_bytes()), [])

    def test_every_invalid_page_is_rejected(self):
        for path in sorted((CORPUS / "invalid").glob("*.json")):
            with self.subTest(path.name):
                self.assertTrue(publish.check_page_bytes(path.read_bytes()), "accepted")

    def test_the_example_pages_are_valid(self):
        pages = sorted(EXAMPLES.glob("*.json"))
        self.assertTrue(pages)
        for path in pages:
            with self.subTest(path.name):
                self.assertEqual(publish.check_file(path, path.stem), [])


class KeyTests(unittest.TestCase):
    def test_keys_the_board_refuses(self):
        for key in ["", "a/b", "Cam:front", "Pre-Match", "diagnostics", "x" * 32, 'a"b']:
            with self.subTest(key=key):
                self.assertTrue(publish.check_key(key))

    def test_keys_the_board_takes(self):
        for key in ["Shot", "my page", "x" * 31, "Auto-2"]:
            with self.subTest(key=key):
                self.assertEqual(publish.check_key(key), [])


class ReportTests(unittest.TestCase):
    def test_a_problem_names_its_path(self):
        page = json.loads((EXAMPLES / "CanDemo.json").read_text(encoding="utf-8"))
        page["widgets"][0]["landscape"]["size"][0] = 9
        problems = publish.check_page_bytes(json.dumps(page).encode("utf-8"))
        self.assertTrue(any("size" in path for path, _ in problems), problems)

    def test_a_page_over_the_size_limit_is_refused(self):
        problems = publish.check_page_bytes(b" " * (publish.MAX_BYTES + 1))
        self.assertEqual(problems[0][0], "(root)")

    def test_check_runs_offline_and_sets_the_exit_code(self):
        good = subprocess.run(
            [sys.executable, str(SCRIPT), "--check", str(EXAMPLES / "CanDemo.json")], capture_output=True, text=True
        )
        self.assertEqual(good.returncode, 0, good.stdout + good.stderr)
        bad = next((CORPUS / "invalid").glob("*.json"))
        result = subprocess.run([sys.executable, str(SCRIPT), "--check", str(bad)], capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(bad.name, result.stdout + result.stderr)


class DeviceTests(unittest.TestCase):
    """Several boards on one server: which are there, and whose page a status line is about."""

    def test_only_a_board_that_publishes_status_counts(self):
        names = [
            "/Canary/Devices/3FA9C2/Status/Info",
            "/Canary/Devices/3FA9C2/Status/Pages",
            "/Canary/Devices/00B1D4/Status/CurrentPage",
            "/Canary/Devices/FFFFFF/ActivePage",  # written by robot code; no board behind it
            "/Canary/Pages/Shot",
        ]
        self.assertEqual(devices.ids_from_topic_names(names), ["00B1D4", "3FA9C2"])

    def test_device_ids_are_six_hex_characters_in_upper_case(self):
        self.assertEqual(devices.parse_device_id("3fa9c2"), "3FA9C2")
        for bad in ["3FA9C", "3FA9C2A", "intake", "3FA9/2"]:
            with self.subTest(bad=bad), self.assertRaises(argparse.ArgumentTypeError):
                devices.parse_device_id(bad)

    def test_status_lines_of_common_and_device_pages_are_kept_apart(self):
        raw = json.dumps({"pages": {"Shot": "not shown", "device/Shot": "ok", "Other": "ok"}, "notes": []})
        self.assertEqual(publish.pages_for(raw, device_only=True), {"Shot": "ok"})
        self.assertEqual(publish.pages_for(raw, device_only=False), {"Shot": "not shown", "Other": "ok"})
        self.assertEqual(publish.pages_for("", device_only=False), {})


class LateBoardTests(unittest.TestCase):
    """A board may connect after the script has started (a --watch session, or a board still booting)."""

    def test_the_boards_are_looked_for_again_at_each_report(self):
        server = publish.Server.__new__(publish.Server)
        server.device, server.devices, server.status_subs, server.ntcore = None, [], {}, object()
        server.inst = mock.Mock()
        server.inst.getStringTopic.return_value.subscribe.return_value.get.return_value = '{"pages":{"a":"ok"}}'
        with mock.patch.object(publish, "find_devices", return_value=["3FA9C2"]):
            self.assertTrue(server.report(["a"], {"3FA9C2": ({}, "")}, timeout=0.2))
        self.assertEqual(["3FA9C2"], server.devices)


if __name__ == "__main__":
    unittest.main()
