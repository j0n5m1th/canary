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
4. The WebSocket and NT4 implementation (src/ws_session, src/nt4) is general: it knows nothing of
   this product. What does lives in src/canary_nt4 and src/identity, which include it, never the
   reverse (NT4-LAYER-001).
"""

import re
import unittest
from pathlib import Path

import test_comment_references as refs  # the comment-aware C/C++ scanner

REPO_ROOT = Path(__file__).resolve().parents[2]
SRC_ROOT = REPO_ROOT / "src"

QUOTED_INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)

CLIENT_MODULES = (
    "nt4",
    "canary_nt4",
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


GENERIC_MODULES = ("ws_session", "nt4")
PRODUCT_INCLUDE = re.compile(r'^\s*#\s*include\s+["<](?:canary_nt4|identity)/', re.MULTILINE)
PRODUCT_TOPIC = re.compile(r"/canary", re.IGNORECASE)
GENERIC_SUFFIXES = {".c", ".h", ".cpp", ".hpp", ".inc", ".def"}

# Generic files that still know the product, until the refactor that separates them is finished. The
# test fails both for a new offender and for one listed here that no longer is, so this only shrinks.
NOT_YET_GENERIC = frozenset(
    {
        "src/nt4/networktables_ws.c",
        "src/nt4/nt4_binary_frame.c",
        "src/nt4/nt4_publishers.c",
    }
)


def rel(path):
    return path.relative_to(REPO_ROOT).as_posix()


def knows_the_product(path):
    text = path.read_text(encoding="utf-8", errors="replace")
    if PRODUCT_INCLUDE.search(text):
        return True
    # Outside comments only: the scanner knows a "//" inside a string is not one.
    in_comments = sum(len(PRODUCT_TOPIC.findall(comment)) for _, comment in refs.c_comments(text))
    return len(PRODUCT_TOPIC.findall(text)) > in_comments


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
                name = rel(path)
                for inc in quoted_includes(path):
                    if not inc.startswith(FORBIDDEN_FOR_CLIENTS):
                        continue
                    if (name, inc) in CLIENT_UI_ALLOWLIST:
                        continue
                    offenders.append(f"{name} -> {inc}")
        self.assertEqual(
            offenders,
            [],
            "network client modules must not include pages/ or widgets/ headers "
            "(docs/architecture.md, 'Network clients'); documented exceptions live in "
            "CLIENT_UI_ALLOWLIST here; found: " + ", ".join(offenders),
        )

    # BEHAVIOR: NT4-LAYER-001
    def test_generic_nt4_code_knows_nothing_of_the_product(self):
        offenders = set()
        for module in GENERIC_MODULES:
            for path in sorted((SRC_ROOT / module).rglob("*")):
                if path.suffix in GENERIC_SUFFIXES and knows_the_product(path):
                    offenders.add(rel(path))
        self.assertEqual(
            sorted(offenders - NOT_YET_GENERIC),
            [],
            "src/ws_session and src/nt4 may not include canary_nt4/ or identity/ headers or spell a "
            "/Canary topic; put that code in src/canary_nt4",
        )
        self.assertEqual(
            sorted(NOT_YET_GENERIC - offenders), [], "these are general now: take them out of NOT_YET_GENERIC"
        )

    def test_drivers_stay_below_the_modules(self):
        module_dirs = {p.name for p in SRC_ROOT.iterdir() if p.is_dir()}
        offenders = []
        for path in sources(SRC_ROOT / "drivers"):
            name = rel(path)
            for inc in quoted_includes(path):
                if "/" not in inc:
                    continue  # same-directory or shared-kernel include
                head = inc.split("/", 1)[0]
                if head not in module_dirs:
                    continue  # SDK or vendor include: hardware/, pico/ style
                if head in DRIVERS_ALLOWED_SEGMENTS:
                    continue
                offenders.append(f"{name} -> {inc}")
        self.assertEqual(
            offenders,
            [],
            "src/drivers/** may not include a project header from outside drivers/ and "
            "src/boards/ -- drivers are leaves (docs/internals/drivers.md); found: " + ", ".join(offenders),
        )

    def test_src_never_walks_up_with_dotdot_includes(self):
        offenders = []
        for path in sources(SRC_ROOT):
            name = rel(path)
            for inc in quoted_includes(path):
                if inc.startswith("../"):
                    offenders.append(f"{name} -> {inc}")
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
