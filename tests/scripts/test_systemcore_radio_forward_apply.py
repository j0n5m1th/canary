#!/usr/bin/env python3
"""Tests for systemcore_radio_forward_apply.py: --radio-ip validation and the interfaces the rules cover."""

import argparse
import importlib.util
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT_DIR = REPO_ROOT / "scripts" / "systemcore"
import sys

sys.path.insert(0, str(SCRIPT_DIR))
SPEC = importlib.util.spec_from_file_location(
    "systemcore_radio_forward_apply", SCRIPT_DIR / "systemcore_radio_forward_apply.py"
)
assert SPEC is not None and SPEC.loader is not None
apply_mod = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(apply_mod)


class RadioIpValidationTests(unittest.TestCase):
    def test_accepts_plain_ipv4(self):
        self.assertEqual(apply_mod.ipv4_address("10.12.34.1"), "10.12.34.1")

    def test_rejects_shell_metacharacters_and_non_ipv4(self):
        for bad in ["1.2.3.4; id", "1.2.3.4\n", "$(id)", "1.2.3", "::1", "radio.local", "", "1.2.3.4 "]:
            with self.subTest(bad=bad):
                with self.assertRaises(argparse.ArgumentTypeError):
                    apply_mod.ipv4_address(bad)


class InterfaceTests(unittest.TestCase):
    def test_the_rules_cover_renamed_and_unrenamed_adapters_and_the_wifi_ap(self):
        # A board's adapter is ethadaptN once the image renames it, usbN when that rename fails.
        self.assertEqual(set(apply_mod.DEVICE_INTERFACES), {"ethadapt+", "usb+", "wlan0"})
        helper = apply_mod.HELPER_CONTENT.format(
            radio_ip="10.0.0.1", chain=apply_mod.CHAIN, interfaces=" ".join(apply_mod.DEVICE_INTERFACES)
        )
        self.assertIn("for DEV in ethadapt+ usb+ wlan0; do", helper)
        self.assertIn('$IPT -I FORWARD -i "$DEV" -o eth0', helper)
        self.assertIn('$IPT -I FORWARD -i eth0 -o "$DEV"', helper)


if __name__ == "__main__":
    unittest.main()
