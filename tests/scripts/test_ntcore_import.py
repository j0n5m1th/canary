#!/usr/bin/env python3
"""scripts/ntcore_import.py: a missing pyntcore exits 1 with the install hint, not a traceback."""

import io
import sys
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest import mock

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))

import ntcore_import  # noqa: E402


class RequireNtcoreTest(unittest.TestCase):
    def test_missing_pyntcore_exits_with_the_install_hint(self):
        err = io.StringIO()
        with mock.patch.dict(sys.modules, {"ntcore": None}), redirect_stderr(err):
            with self.assertRaises(SystemExit) as raised:
                ntcore_import.require_ntcore()
        self.assertEqual(raised.exception.code, 1)
        self.assertIn("pip install -r scripts/requirements.txt", err.getvalue())

    def test_installed_pyntcore_is_returned(self):
        fake = mock.MagicMock()
        with mock.patch.dict(sys.modules, {"ntcore": fake}):
            self.assertIs(ntcore_import.require_ntcore(), fake)


if __name__ == "__main__":
    unittest.main()
