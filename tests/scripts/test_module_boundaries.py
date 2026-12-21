#!/usr/bin/env python3
"""Enforcement test: include directions between modules.

Three rules, for directions that have actually been violated in this repo's
history (a driver once reached up into display_power for its tuning constants;
client modules must not grow UI includes either; a package once drifted to
"../"-relative includes). Modeled on test_flash_writes.py: grep the sources,
fail on anything outside the allowlist.

1. A network client module (src/nt4, alerts, systemcore_diag, radio, pkg_version,
   systemcore_control, log_store -- CLAUDE.md "Network clients") may not include a
   header from src/pages/ or src/widgets/. The exceptions are documented
   placements, each a piece of that module's own UI: the alerts provider builds
   the alert-count and alerts-list widgets, and the saved-log export page styles
   itself with the theme (allowlist below).
2. src/drivers/** may not include a module-qualified project header from outside
   drivers/ and src/boards/. "Module-qualified" means the repo's include convention:
   quoted, with a slash, the first segment being a top-level src/ directory -- so
   Pico SDK and LVGL quoted includes ("hardware/i2c.h", "pico/stdlib.h",
   "lvgl.h") pass, and so do bare same-directory or shared-kernel includes
   ("qmi8658_imu.h", "debug_log.h").
3. No src/ file may "#include \"../...\": every target gets src/ on its include
   path, so the two documented forms (bare kernel, module-qualified) always
   reach -- a ../ walk just hides which module a header came from.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SRC_ROOT = REPO_ROOT / "src"

QUOTED_INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)

CLIENT_MODULES = (
    "nt4",
    "alerts",
    "systemcore_diag",
    "systemcore_status",
    "systemcore_clients",
    "radio",
    "pkg_version",
    "systemcore_control",
    "log_store",
)
FORBIDDEN_FOR_CLIENTS = ("pages/", "widgets/")

# (file relative to the repo, the module-qualified include it may still make),
# each documented in the module's own comments.
CLIENT_UI_ALLOWLIST = frozenset(
    {
        ("src/alerts/alerts_providers.cpp", "widgets/nothrow_new.h"),
        ("src/alerts/alerts_providers.h", "widgets/lv_alert_count.h"),
        ("src/alerts/alerts_providers.h", "widgets/lv_alerts_list.h"),
        ("src/log_store/log_export.cpp", "widgets/lv_theme_canary.h"),
    }
)

DRIVERS_DIR = "src/drivers/"
DRIVERS_ALLOWED_SEGMENTS = ("drivers", "boards")


def quoted_includes(path):
    return QUOTED_INCLUDE.findall(path.read_text(errors="ignore"))


def sources(root):
    for pattern in ("*.c", "*.cpp", "*.h", "*.hpp"):
        yield from sorted(root.rglob(pattern))


class ModuleBoundaryTest(unittest.TestCase):
    def test_client_modules_do_not_include_ui_headers(self):
        offenders = []
        for module in CLIENT_MODULES:
            for path in sources(SRC_ROOT / module):
                rel = str(path.relative_to(REPO_ROOT)).replace("\\", "/")
                for inc in quoted_includes(path):
                    if not inc.startswith(FORBIDDEN_FOR_CLIENTS):
                        continue
                    if (rel, inc) in CLIENT_UI_ALLOWLIST:
                        continue
                    offenders.append(f"{rel} -> {inc}")
        self.assertEqual(
            offenders,
            [],
            "network client modules must not include pages/ or widgets/ headers "
            "(docs/architecture.md, 'Network clients'); documented exceptions live in "
            "CLIENT_UI_ALLOWLIST here; found: " + ", ".join(offenders),
        )

    def test_drivers_stay_below_the_modules(self):
        module_dirs = {p.name for p in SRC_ROOT.iterdir() if p.is_dir()}
        offenders = []
        for path in sources(SRC_ROOT / "drivers"):
            rel = str(path.relative_to(REPO_ROOT)).replace("\\", "/")
            for inc in quoted_includes(path):
                if "/" not in inc:
                    continue  # same-directory or shared-kernel include
                head = inc.split("/", 1)[0]
                if head not in module_dirs:
                    continue  # SDK or vendor include: hardware/, pico/ style
                if head in DRIVERS_ALLOWED_SEGMENTS:
                    continue
                offenders.append(f"{rel} -> {inc}")
        self.assertEqual(
            offenders,
            [],
            "src/drivers/** may not include a project header from outside drivers/ and "
            "src/boards/ -- drivers are leaves (docs/internals/drivers.md); found: " + ", ".join(offenders),
        )

    def test_src_never_walks_up_with_dotdot_includes(self):
        offenders = []
        for path in sources(SRC_ROOT):
            rel = str(path.relative_to(REPO_ROOT)).replace("\\", "/")
            for inc in quoted_includes(path):
                if inc.startswith("../"):
                    offenders.append(f"{rel} -> {inc}")
        self.assertEqual(
            offenders,
            [],
            "src/ files use the two documented include forms -- bare for the shared kernel "
            'at the src/ root, module-qualified from src/ (docs/architecture.md, "Layout"); '
            'every target gets src/ on its include path, so #include "../..." is never '
            "needed and only hides the header's module; found: " + ", ".join(offenders),
        )


if __name__ == "__main__":
    unittest.main()
