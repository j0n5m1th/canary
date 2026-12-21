#!/usr/bin/env python3
"""Tests that CMakePresets.json and scripts/build.py configure the firmware identically."""

import importlib.util
import json
import sys
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "scripts"))
SPEC = importlib.util.spec_from_file_location("canary_build", REPO_ROOT / "scripts" / "build.py")
assert SPEC is not None and SPEC.loader is not None
build = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(build)


def preset_cache(name):
    """The cacheVariables of a root configure preset, with its parents' folded in."""
    presets = {p["name"]: p for p in json.loads((REPO_ROOT / "CMakePresets.json").read_text())["configurePresets"]}

    def merged(preset_name):
        preset = presets[preset_name]
        parent = merged(preset["inherits"]) if "inherits" in preset else {}
        return {**parent, **preset.get("cacheVariables", {})}

    return merged(name)


class PresetsMatchBuildScript(unittest.TestCase):
    def defaults_for(self, *flags):
        args = build.build_parser().parse_args(list(flags))
        variables = dict(build.cache_variables(args))
        # build.py always says which board; the presets leave it to CMakeLists.txt's default
        # (src/boards/default_board.txt), so they never name one.
        self.assertEqual(build.default_board(), variables.pop("CANARY_BOARD"))
        return variables, build.preset_name(args.release)

    def test_dev_build_sets_exactly_the_dev_preset_values(self):
        variables, preset = self.defaults_for()
        self.assertEqual("dev", preset)
        self.assertEqual(preset_cache("dev"), variables)

    def test_release_build_sets_exactly_the_release_preset_values(self):
        variables, preset = self.defaults_for("--release")
        self.assertEqual("release", preset)
        self.assertEqual(preset_cache("release"), variables)

    def test_debug_build_type_opts_in_to_the_debug_guard(self):
        variables, _ = self.defaults_for("--build-type", "Debug")
        self.assertEqual("Debug", variables["CMAKE_BUILD_TYPE"])
        self.assertEqual("ON", variables["CANARY_ALLOW_DEBUG"])

    def test_presets_never_allow_debug(self):
        for name in ("dev", "release"):
            self.assertEqual("Release", preset_cache(name)["CMAKE_BUILD_TYPE"])
            self.assertEqual("OFF", preset_cache(name)["CANARY_ALLOW_DEBUG"])

    def test_presets_do_not_name_a_board(self):
        for name in ("dev", "release"):
            self.assertNotIn("CANARY_BOARD", preset_cache(name))

    def test_every_build_preset_names_a_configure_preset(self):
        data = json.loads((REPO_ROOT / "CMakePresets.json").read_text())
        configure = {p["name"] for p in data["configurePresets"]}
        for preset in data["buildPresets"]:
            self.assertIn(preset["configurePreset"], configure)


if __name__ == "__main__":
    unittest.main()
