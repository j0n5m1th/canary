#!/usr/bin/env python3
"""Tests for scripts/ci-changes.py, which lets CI skip the jobs a change cannot affect."""

import importlib.util
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("ci_changes", REPO_ROOT / "scripts" / "ci-changes.py")
assert SPEC is not None and SPEC.loader is not None
cc = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cc)

NOTHING = {"firmware": False, "native": False, "site": False, "sanitize": False}


class Classify(unittest.TestCase):
    def test_a_documentation_only_change_runs_no_build(self):
        for paths in (
            ["docs/internals/behavior.md"],
            ["CHANGELOG.md", "CONTEXT.md", "README.md"],
            ["reference/x.txt"],
            [],
        ):
            flags = cc.classify(paths)
            self.assertFalse(flags["firmware"], paths)
            self.assertFalse(flags["native"], paths)
            self.assertFalse(flags["sanitize"], paths)

    def test_docs_and_examples_feed_the_site_but_not_the_firmware(self):
        for path in ("docs/nt4-api.md", "examples/pages/CanDemo.json", "site/src/pages/index.astro"):
            flags = cc.classify([path])
            self.assertTrue(flags["site"], path)
            self.assertFalse(flags["firmware"], path)
            self.assertFalse(flags["native"], path)

    def test_a_host_test_change_runs_the_native_suite_and_the_sanitizers_but_not_the_firmware_or_site(self):
        flags = cc.classify(["tests/widgets/test_lv_page_indicator.cpp", "tests/CMakeLists.txt"])
        self.assertEqual({**NOTHING, "native": True, "sanitize": True}, flags)

    def test_the_build_configuration_runs_the_sanitizers(self):
        for path in ("CMakeLists.txt", "cmake/pins.cmake", "lv_conf.h", "versions.env", "tests/nt4/test_x.cpp"):
            self.assertTrue(cc.classify([path])["sanitize"], path)

    def test_python_tests_and_goldens_do_not_run_the_sanitizers(self):
        for path in ("tests/scripts/test_ci_changes.py", "tests/golden/FMS.png"):
            self.assertFalse(cc.classify([path])["sanitize"], path)

    def test_the_container_files_run_no_build(self):
        for paths in (["docker/Dockerfile"], ["docker-compose.yml", ".dockerignore", "docker/README.md"]):
            flags = cc.classify(paths)
            self.assertFalse(flags["firmware"] or flags["native"] or flags["sanitize"], paths)

    def test_the_firmware_sources_run_everything_they_can_affect(self):
        flags = cc.classify(["src/widgets/lv_readout.cpp"])
        self.assertTrue(flags["firmware"] and flags["native"] and flags["site"])
        self.assertFalse(flags["sanitize"])

    def test_a_network_code_change_runs_the_sanitizers(self):
        self.assertTrue(cc.classify(["src/nt4/nt4_msgpack.c"])["sanitize"])
        self.assertTrue(cc.classify(["tests/fuzz/fuzz_page_def.c"])["sanitize"])
        self.assertFalse(cc.classify(["src/display_power/display_power_policy.h"])["sanitize"])

    def test_the_site_job_runs_for_everything_the_wasm_module_and_site_read(self):
        for path in (
            "CHANGELOG.md",
            "cmake/pins.cmake",
            "tests/fakes/fake_camera_stream.cpp",
            "tests/data/pages/valid/a.json",
            "src/log_store/x.cpp",
        ):
            self.assertTrue(cc.classify([path])["site"], path)

    def test_network_clients_and_the_log_store_run_the_sanitizers(self):
        for path in ("src/pkg_version/a.cpp", "src/systemcore_control/a.cpp", "src/log_store/a.cpp", "src/wpilib/a.c"):
            self.assertTrue(cc.classify([path])["sanitize"], path)

    def test_anything_the_firmware_build_reads_needs_one(self):
        for path in (
            "src/main.cpp",
            "src/pages/builtin/FMS.json",
            "src/boards/amoled164/board.cmake",
            "CMakeLists.txt",
            "ld/default_text_excludes.incl.in",
            "versions.env",
            "VERSION",
            "scripts/build.py",
            "lv_conf.h",
        ):
            self.assertTrue(cc.classify([path])["firmware"], path)

    def test_development_scripts_do_not_need_a_build(self):
        flags = cc.classify(["scripts/dev/pc-profile.py", "scripts/systemcore/flash.py"])
        self.assertFalse(flags["firmware"] or flags["native"])

    def test_a_change_to_ci_runs_everything(self):
        for path in (".github/workflows/ci.yml", "scripts/ci-changes.py"):
            self.assertEqual({k: True for k in NOTHING}, cc.classify([path]), path)

    def test_one_source_file_among_docs_is_enough(self):
        self.assertTrue(cc.classify(["docs/architecture.md", "src/app_loop_ui.cpp"])["firmware"])

    def test_windows_separators_are_handled(self):
        self.assertFalse(cc.classify(["docs\\adr\\0007.md"])["native"])
        self.assertTrue(cc.classify(["src\\main.cpp"])["firmware"])

    def test_a_new_branch_or_unknown_base_runs_everything(self):
        self.assertIsNone(cc.changed_files(""))
        self.assertIsNone(cc.changed_files("0" * 40))
        self.assertEqual({k: True for k in NOTHING}, cc.classify(None))

    def test_a_base_git_cannot_resolve_runs_everything(self):
        self.assertIsNone(cc.changed_files("not-a-commit-" + "f" * 20))


class ChangedFiles(unittest.TestCase):
    def test_a_rename_reports_both_the_old_and_the_new_path(self):
        """Without --no-renames only the destination is listed, hiding a moved build input."""
        with tempfile.TemporaryDirectory() as tmp:

            def git(*args):
                subprocess.run(["git", "-C", tmp, *args], check=True, capture_output=True)

            git("init", "-q")
            git("config", "user.email", "ci@example.com")
            git("config", "user.name", "ci")
            (Path(tmp) / "tools").mkdir()
            (Path(tmp) / "tools" / "render.cpp").write_text("int x;\n" * 40)
            git("add", "-A")
            git("commit", "-q", "-m", "one")
            (Path(tmp) / "docs").mkdir()
            git("mv", "tools/render.cpp", "docs/render.cpp")
            git("commit", "-q", "-m", "two")
            cwd = os.getcwd()
            try:
                os.chdir(tmp)
                paths = cc.changed_files("HEAD~1")
            finally:
                os.chdir(cwd)
        self.assertEqual({"tools/render.cpp", "docs/render.cpp"}, set(paths))


class PathListsStayInSync(unittest.TestCase):
    def test_fuzz_workflow_paths_match_the_sanitize_dirs(self):
        """A push to master that touches network-facing code must start fuzz.yml, as a pull request starts the sanitizers."""
        text = (REPO_ROOT / ".github" / "workflows" / "fuzz.yml").read_text(encoding="utf-8")
        listed = set(re.findall(r'^      - "(src/[a-z0-9_]+)/\*\*"', text, flags=re.MULTILINE))
        wanted = {d.rstrip("/") for d in cc.SANITIZE_DIRS if d.startswith("src/")}
        self.assertEqual(wanted, listed)

    def test_the_site_job_covers_the_wasm_cache_key(self):
        text = (REPO_ROOT / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
        key = re.search(r"hashFiles\(([^)]*)\)", text.split("pagebuilder-wasm-", 1)[1]).group(1)
        for glob in re.findall(r"'([^']+)'", key):
            probe = glob.replace("**", "x.cpp")
            self.assertTrue(cc.classify([probe])["site"], glob)


if __name__ == "__main__":
    unittest.main()
