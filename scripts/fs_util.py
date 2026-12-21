"""Shared filesystem helper for build.py / run-tests.py / render-preview.py."""

import os
import shutil
import stat


def _clear_readonly(func, path, _exc_info):
    os.chmod(path, stat.S_IWRITE)
    func(path)


def force_rmtree(path):
    """shutil.rmtree that also removes read-only files (git objects, Windows build output)."""
    shutil.rmtree(path, onerror=_clear_readonly)
