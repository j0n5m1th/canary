#!/usr/bin/env python3
"""Tests for scripts/toolchain_doctor.py, scripts/toolchain_fetch.py and `setup-dev.py --doctor`.

Everything runs on fake `--version` output and fake directory layouts in a temp folder. Nothing here
opens a network connection: the download function is a parameter and the tests pass local bytes.
"""

import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "scripts"))

import toolchain_doctor as td  # noqa: E402
import toolchain_fetch as tf  # noqa: E402
from pins import is_git_commit, is_sha256, load_pins  # noqa: E402

PINS = {
    "PYTHON_VERSION": "3.13",
    "CMAKE_MIN_VERSION": "3.25",
    "NINJA_VERSION": "1.13.2",
    "PICO_SDK_VERSION": "2.3.0",
    "ARM_TOOLCHAIN_VERSION": "15.2.rel1",
    "PICOTOOL_VERSION": "2.3.0",
}
ARM_OUTPUT = "arm-none-eabi-gcc (Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86)) 15.2.1 20251203\n"


def touch(path, text=""):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


class TempHome(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.home = Path(self._tmp.name) / "home"
        self.home.mkdir()

    def env(self, system="Linux", machine="x86_64", on_path=None, outputs=None, packages=None, environ=None):
        on_path = on_path or {}
        outputs = outputs or {}

        def run(cmd):
            return 0, outputs.get(Path(cmd[0]).name.lower().removesuffix(".exe"), "")

        return td.Env(
            system=system,
            machine=machine,
            home=self.home,
            environ=environ or {},
            python_version=(3, 13, 7),
            which=lambda name: on_path.get(name),
            run=run,
            installed_version=lambda name: (packages or {}).get(name),
        )


class VersionParsing(unittest.TestCase):
    def test_parse_version_reads_the_first_dotted_number(self):
        self.assertEqual((4, 1, 2), td.parse_version("cmake version 4.1.2\n\nCMake suite maintained"))
        self.assertEqual((1, 13, 2), td.parse_version("1.13.2"))
        self.assertEqual((2, 3, 0), td.parse_version("picotool v2.3.0 (Windows, GNU-16.1.0, Release)"))
        self.assertEqual((3, 25), td.parse_version("3.25"))
        self.assertIsNone(td.parse_version("no version here"))
        self.assertIsNone(td.parse_version(""))

    def test_at_least_pads_with_zeros(self):
        self.assertTrue(td.at_least((3, 25), (3, 25, 0)))
        self.assertTrue(td.at_least((3, 25, 1), (3, 25)))
        self.assertFalse(td.at_least((3, 24, 9), (3, 25)))
        self.assertTrue(td.at_least((4, 0), (3, 25, 7)))

    def test_toolchain_folder_name_matches_the_pico_extension(self):
        self.assertEqual("15_2_Rel1", td.toolchain_dir_name("15.2.rel1"))

    def test_platform_keys(self):
        self.assertEqual("WINDOWS_X86_64", td.platform_key("Windows", "AMD64"))
        self.assertEqual("LINUX_X86_64", td.platform_key("Linux", "x86_64"))
        self.assertEqual("LINUX_AARCH64", td.platform_key("Linux", "aarch64"))
        self.assertEqual("MACOS_ARM64", td.platform_key("Darwin", "arm64"))
        self.assertEqual("MACOS_X86_64", td.platform_key("Darwin", "x86_64"))
        self.assertIsNone(td.platform_key("Windows", "ARM64"))
        self.assertIsNone(td.platform_key("FreeBSD", "x86_64"))

    def test_requirements_lines(self):
        text = "# comment\nruff==0.16.10\npre-commit>=3.7\nPillow==12.3.0  # trailing\n\n"
        self.assertEqual(
            [("ruff", "==", "0.16.10"), ("pre-commit", ">=", "3.7"), ("Pillow", "==", "12.3.0")],
            td.parse_requirements(text),
        )


class CmakeAndNinja(TempHome):
    def test_cmake_ok_missing_old_and_silent(self):
        ok = td.check_cmake(self.env(on_path={"cmake": "/bin/cmake"}, outputs={"cmake": "cmake version 3.25.0"}), PINS)
        self.assertEqual(td.OK, ok.status)
        self.assertIn("3.25.0", ok.detail)
        self.assertEqual(td.FAIL, td.check_cmake(self.env(), PINS).status)
        old = td.check_cmake(self.env(on_path={"cmake": "/bin/cmake"}, outputs={"cmake": "cmake version 3.24.9"}), PINS)
        self.assertEqual(td.FAIL, old.status)
        self.assertIn("too old", old.detail)
        self.assertEqual(td.FAIL, td.check_cmake(self.env(on_path={"cmake": "/bin/cmake"}), PINS).status)

    def test_ninja_on_path(self):
        check = td.check_ninja(self.env(on_path={"ninja": "/bin/ninja"}, outputs={"ninja": "1.11.1"}), PINS)
        self.assertEqual(td.OK, check.status)

    def test_ninja_only_in_the_pico_extension_folder_is_not_enough(self):
        ninja = touch(self.home / ".pico-sdk" / "ninja" / "v1.13.2" / "ninja.exe")
        check = td.check_ninja(self.env(system="Windows", machine="AMD64"), PINS)
        self.assertEqual(td.FAIL, check.status)
        self.assertTrue(check.blocking)
        self.assertIn("not on PATH", check.detail)
        self.assertIn(str(ninja.parent), check.fix)

    def test_ninja_missing(self):
        check = td.check_ninja(self.env(), PINS)
        self.assertEqual(td.FAIL, check.status)
        self.assertIn("ninja-build", check.fix)


class ArmToolchain(TempHome):
    def make(self, name="15_2_Rel1"):
        return touch(self.home / ".pico-sdk" / "toolchain" / name / "bin" / "arm-none-eabi-gcc")

    def test_missing(self):
        check = td.check_arm_gcc(self.env(), PINS)
        self.assertTrue(check.blocking)
        self.assertIn("--fetch-toolchain", check.fix)

    def test_on_path(self):
        check = td.check_arm_gcc(
            self.env(
                on_path={"arm-none-eabi-gcc": "/opt/arm/bin/arm-none-eabi-gcc"},
                outputs={"arm-none-eabi-gcc": ARM_OUTPUT},
            ),
            PINS,
        )
        self.assertEqual(td.OK, check.status)
        self.assertIn("15.2.rel1", check.detail)

    def test_extension_folder_counts_only_with_the_extensions_cmake_file(self):
        self.make()
        without = td.check_arm_gcc(self.env(outputs={"arm-none-eabi-gcc": ARM_OUTPUT}), PINS)
        self.assertTrue(without.blocking)
        self.assertIn("PATH", without.fix)
        touch(self.home / ".pico-sdk" / "cmake" / "pico-vscode.cmake")
        with_cmake = td.check_arm_gcc(self.env(outputs={"arm-none-eabi-gcc": ARM_OUTPUT}), PINS)
        self.assertEqual(td.OK, with_cmake.status)

    def test_toolchain_path_variable_counts(self):
        base = self.make("anywhere").parent.parent
        check = td.check_arm_gcc(
            self.env(environ={"PICO_TOOLCHAIN_PATH": str(base)}, outputs={"arm-none-eabi-gcc": ARM_OUTPUT}), PINS
        )
        self.assertEqual(td.OK, check.status)

    def test_arm_toolchain_dir_variable_alone_is_off_path(self):
        base = self.make("anywhere").parent.parent
        check = td.check_arm_gcc(
            self.env(environ={"ARM_TOOLCHAIN_DIR": str(base)}, outputs={"arm-none-eabi-gcc": ARM_OUTPUT}), PINS
        )
        self.assertTrue(check.blocking)

    def test_a_different_release_warns_but_does_not_block(self):
        check = td.check_arm_gcc(
            self.env(
                on_path={"arm-none-eabi-gcc": "/bin/arm-none-eabi-gcc"},
                outputs={
                    "arm-none-eabi-gcc": "arm-none-eabi-gcc (Arm GNU Toolchain 14.3.Rel1 (Build arm-14.174)) 14.3.1\n"
                },
            ),
            PINS,
        )
        self.assertEqual(td.WARN, check.status)
        self.assertFalse(check.blocking)
        self.assertIn("15.2.rel1", check.detail)


class PicoSdk(TempHome):
    def make_sdk(self, version="2.3.0", submodules=True, where=None):
        sdk = where or self.home / ".pico-sdk" / "sdk" / version
        major, minor, rev = version.split(".")
        touch(
            sdk / "pico_sdk_version.cmake",
            f"set(PICO_SDK_VERSION_MAJOR {major})\nset(PICO_SDK_VERSION_MINOR {minor})\nset(PICO_SDK_VERSION_REVISION {rev})\n",
        )
        if submodules:
            touch(sdk / "lib" / "tinyusb" / "README.rst", "x")
            touch(sdk / "lib" / "lwip" / "README", "x")
        return sdk

    def test_found_in_the_extension_layout(self):
        self.make_sdk()
        self.assertEqual(td.OK, td.check_pico_sdk(self.env(), PINS).status)

    def test_missing(self):
        check = td.check_pico_sdk(self.env(), PINS)
        self.assertTrue(check.blocking)
        self.assertIn("2.3.0", check.detail)

    def test_wrong_version_in_pico_sdk_path_fails(self):
        other = self.make_sdk("2.1.1", where=self.home / "elsewhere")
        check = td.check_pico_sdk(self.env(environ={"PICO_SDK_PATH": str(other)}), PINS)
        self.assertTrue(check.blocking)
        self.assertIn("expects 2.3.0", check.detail)

    def test_empty_submodules_fail_with_the_git_fix(self):
        sdk = self.make_sdk(submodules=False)
        (sdk / "lib" / "lwip").mkdir(parents=True)
        check = td.check_pico_sdk(self.env(), PINS)
        self.assertTrue(check.blocking)
        self.assertIn("lib/tinyusb", check.detail)
        self.assertIn("submodule update", check.fix)

    def test_not_an_sdk(self):
        (self.home / ".pico-sdk" / "sdk" / "2.3.0").mkdir(parents=True)
        self.assertTrue(td.check_pico_sdk(self.env(), PINS).blocking)


class PicotoolHostCompilerPackages(TempHome):
    def test_picotool_is_optional_and_found_in_the_extension_layout(self):
        missing = td.check_picotool(self.env(), PINS)
        self.assertEqual((td.FAIL, td.OPTIONAL), (missing.status, missing.level))
        self.assertFalse(missing.blocking)
        touch(self.home / ".pico-sdk" / "picotool" / "2.3.0" / "picotool" / "picotool")
        found = td.check_picotool(self.env(outputs={"picotool": "picotool v2.3.0 (Linux, GNU-14.2.0, Release)"}), PINS)
        self.assertEqual(td.OK, found.status)

    def test_picotool_other_version_warns(self):
        check = td.check_picotool(
            self.env(on_path={"picotool": "/bin/picotool"}, outputs={"picotool": "picotool v2.1.0"}), PINS
        )
        self.assertEqual(td.WARN, check.status)

    def test_host_compiler_on_path(self):
        check = td.check_host_compiler(
            self.env(on_path={"gcc": "/usr/bin/gcc"}, outputs={"gcc": "gcc (GCC) 14.2.0\n"}), PINS
        )
        self.assertEqual(td.OK, check.status)
        self.assertEqual(td.RECOMMENDED, check.level)

    def test_host_compiler_missing_never_blocks(self):
        check = td.check_host_compiler(self.env(), PINS)
        self.assertEqual(td.FAIL, check.status)
        self.assertFalse(check.blocking)

    def test_packages(self):
        text = "ruff==0.16.10\npre-commit>=3.7\nparamiko==5.0.0\nPillow==12.3.0\njsonschema==4.26.0\n"
        checks = td.check_packages(self.env(), text, "requirements.txt", level=td.RECOMMENDED)
        self.assertTrue(all(c.status == td.FAIL and not c.blocking for c in checks))
        by_name = {c.name.split()[-1]: c for c in checks}
        self.assertEqual(td.OPTIONAL, by_name["paramiko"].level)
        self.assertEqual(td.RECOMMENDED, by_name["ruff"].level)
        checks = td.check_packages(
            self.env(
                packages={
                    "ruff": "0.16.10",
                    "pre-commit": "3.6",
                    "paramiko": "5.0.0",
                    "Pillow": "12.0.0",
                    "jsonschema": "4.26.0",
                }
            ),
            text,
            "requirements.txt",
        )
        status = {c.name.split()[-1]: c.status for c in checks}
        self.assertEqual(
            {"ruff": td.OK, "pre-commit": td.FAIL, "paramiko": td.OK, "Pillow": td.FAIL, "jsonschema": td.OK}, status
        )


class Report(TempHome):
    def test_report_exit_code_and_lines(self):
        lines = []
        good = [td.Check("A", td.REQUIRED, td.OK, "1.0"), td.Check("B", td.OPTIONAL, td.FAIL, "gone", "install B")]
        self.assertEqual(0, td.report(good, lines.append))
        self.assertTrue(any("install B" in line for line in lines))
        lines.clear()
        bad = good + [td.Check("CMake", td.REQUIRED, td.FAIL, "missing", "install it")]
        self.assertEqual(1, td.report(bad, lines.append))
        self.assertTrue(any("missing: CMake" in line for line in lines))

    def test_build_prerequisites_names_what_is_missing(self):
        problems = td.build_prerequisites(self.env(), PINS)
        self.assertEqual({"CMake", "Ninja", "Arm toolchain (arm-none-eabi-gcc)"}, {c.name for c in problems})
        fine = self.env(
            on_path={"cmake": "/bin/cmake", "ninja": "/bin/ninja", "arm-none-eabi-gcc": "/bin/arm-none-eabi-gcc"},
            outputs={"cmake": "cmake version 3.31.0", "ninja": "1.12.1", "arm-none-eabi-gcc": ARM_OUTPUT},
        )
        self.assertEqual([], td.build_prerequisites(fine, PINS))


class DoctorCommand(unittest.TestCase):
    def run_doctor(self, path):
        env = dict(os.environ)
        env["PATH"] = path
        return subprocess.run(
            [sys.executable, str(REPO_ROOT / "scripts" / "setup-dev.py"), "--doctor"],
            capture_output=True,
            text=True,
            env=env,
            cwd=REPO_ROOT,
            timeout=120,
        )

    def test_without_cmake_on_path_it_fails_and_names_cmake(self):
        with tempfile.TemporaryDirectory() as empty:
            result = self.run_doctor(empty)
        self.assertNotEqual(0, result.returncode, result.stdout)
        self.assertRegex(result.stdout, r"MISSING\s*\] CMake")
        self.assertIn("missing: CMake", result.stdout)


class VersionsFile(unittest.TestCase):
    """versions.env is the pin file. The copies that must stay literal (the Pico extension's block in
    CMakeLists.txt, and the `python-version` of each workflow, which setup-python cannot read from a
    file) must agree with it; test_pins_single_source.py fails on every other copy."""

    pins = load_pins()

    def test_values_that_are_set_look_right(self):
        for key, value in self.pins.items():
            if key.endswith("_COMMIT"):
                self.assertTrue(value == "PENDING" or is_git_commit(value), key)
            elif "SHA256" in key:
                self.assertTrue(value == "PENDING" or is_sha256(value), key)

    def test_every_platform_has_a_hash_slot(self):
        for key in tf.ARM_SUFFIX:
            self.assertIn(f"ARM_TOOLCHAIN_SHA256_{key}", self.pins)
            self.assertIn(f"PICOTOOL_SHA256_{key}", self.pins)

    def test_cmakelists_and_workflows_agree(self):
        cmake = (REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertEqual(self.pins["PICO_SDK_VERSION"], re.search(r"set\(sdkVersion (\S+)\)", cmake).group(1))
        self.assertEqual(self.pins["PICOTOOL_VERSION"], re.search(r"set\(picotoolVersion (\S+)\)", cmake).group(1))
        self.assertEqual(
            td.toolchain_dir_name(self.pins["ARM_TOOLCHAIN_VERSION"]),
            re.search(r"set\(toolchainVersion (\S+)\)", cmake).group(1),
        )

    def test_workflows_take_tool_versions_from_versions_env(self):
        """The workflows carry no tool version; the composite action reads every one from versions.env.
        Only setup-python's python-version stays literal (it cannot read a file), and must match."""
        github = REPO_ROOT / ".github"
        action = (github / "actions" / "fetch-toolchain" / "action.yml").read_text(encoding="utf-8")
        for key in (
            "PICO_SDK_VERSION",
            "ARM_TOOLCHAIN_VERSION",
            "PICOTOOL_VERSION",
            "PICO_SDK_COMMIT",
            "ARM_TOOLCHAIN_SHA256_LINUX_X86_64",
            "PICOTOOL_SHA256_LINUX_X86_64",
            "ARM_TOOLCHAIN_SHA256_LINUX_AARCH64",
            "PICOTOOL_SHA256_LINUX_AARCH64",
        ):
            self.assertIn(key, self.pins, key)
        for key in ("PICO_SDK_VERSION", "ARM_TOOLCHAIN_VERSION", "PICOTOOL_VERSION", "PICO_SDK_COMMIT"):
            self.assertRegex(action, rf"pin {key}\)", f"the action does not read {key} from versions.env")
        # The per-platform hashes are read by name with the platform key (LINUX_X86_64 / LINUX_AARCH64).
        self.assertIn('pin "ARM_TOOLCHAIN_SHA256_$key"', action)
        self.assertIn('pin "PICOTOOL_SHA256_$key"', action)
        for key in ("LINUX_X86_64", "LINUX_AARCH64"):
            self.assertIn(f"key={key}", action)
        self.assertIn("versions.env", action)
        for workflow in sorted((github / "workflows").glob("*.yml")):
            text = workflow.read_text(encoding="utf-8")
            for key in ("PICO_SDK_VERSION", "ARM_TOOLCHAIN_VERSION", "PICOTOOL_VERSION"):
                self.assertNotRegex(text, rf"{key}\s*:", f"{workflow.name} sets {key}; versions.env owns it")
            for version in re.findall(r'python-version:\s*"?([^"\s]+)"?', text):
                self.assertEqual(self.pins["PYTHON_VERSION"], version, workflow.name)

    def test_every_action_is_pinned_to_a_commit_sha(self):
        """`uses:` of a third-party action must name a full 40-hex commit (movable tags are a supply-chain risk);
        local actions (./...) are in this repository."""
        github = REPO_ROOT / ".github"
        files = sorted(github.rglob("*.yml"))
        self.assertGreaterEqual(len(files), 4)
        unpinned = []
        for path in files:
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                match = re.match(r"\s*(?:- )?uses:\s*(\S+)", line)
                if match and not match.group(1).startswith("./"):
                    if not re.fullmatch(r"[\w.-]+/[\w./-]+@[0-9a-f]{40}", match.group(1)):
                        unpinned.append(f"{path.relative_to(REPO_ROOT)}:{number}: {match.group(1)}")
        self.assertEqual([], unpinned)

    def test_cmake_minimum_matches_the_presets(self):
        for presets in ("CMakePresets.json", "tests/CMakePresets.json"):
            minimum = json.loads((REPO_ROOT / presets).read_text(encoding="utf-8"))["cmakeMinimumRequired"]
            self.assertEqual(
                (minimum["major"], minimum["minor"]), td.parse_version(self.pins["CMAKE_MIN_VERSION"]), presets
            )


def make_zip(path, entries):
    with zipfile.ZipFile(path, "w") as zf:
        for name, data in entries.items():
            zf.writestr(name, data)


def make_tar(path, entries, mode="w:gz"):
    with tarfile.open(path, mode) as tar:
        for name, data in entries.items():
            info = tarfile.TarInfo(name)
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))


class Fetch(TempHome):
    def setUp(self):
        super().setUp()
        self.work = self.home.parent / "work"
        self.work.mkdir()
        self.out = []

    def fake_pins(self, key="LINUX_X86_64"):
        """Pins with real-looking hashes of local archives, written for `key`'s platform."""
        arm = self.work / "arm.tar.xz"
        make_tar(arm, {"arm-gnu-toolchain-x/bin/arm-none-eabi-gcc": b"gcc", "arm-gnu-toolchain-x/lib/x": b"x"}, "w:xz")
        tool = self.work / "tool.tar.gz"
        make_tar(tool, {"picotool/picotool": b"p", "picotool/picotoolConfig.cmake": b"c"})
        self.archives = {"arm": arm, "tool": tool}
        pins = dict(PINS)
        pins[f"ARM_TOOLCHAIN_SHA256_{key}"] = hashlib.sha256(arm.read_bytes()).hexdigest()
        pins[f"PICOTOOL_SHA256_{key}"] = hashlib.sha256(tool.read_bytes()).hexdigest()
        pins["PICO_SDK_COMMIT"] = "a" * 40
        return pins

    def downloader(self):
        calls = []

        def download(url, destination):
            calls.append(url)
            source = self.archives["arm"] if "arm-gnu-toolchain" in url else self.archives["tool"]
            Path(destination).write_bytes(source.read_bytes())

        download.calls = calls
        return download

    def sdk_runner(self, head="a" * 40):
        commands = []

        def run(cmd, cwd=None):
            commands.append(cmd)
            if cmd[:2] == ["git", "clone"]:
                touch(Path(cmd[-1]) / "pico_sdk_version.cmake", "x")
            if "rev-parse" in cmd:
                return 0, head + "\n"
            return 0, ""

        run.commands = commands
        return run

    def test_placeholders_refuse_before_any_download(self):
        called = []
        # The real file's keys with every hash and commit reset to the placeholder (versions.env
        # itself is now partly pinned, which must not change what a placeholder does).
        pins = {k: "PENDING" if "SHA256" in k or k.endswith("_COMMIT") else v for k, v in load_pins().items()}
        code = tf.fetch_toolchain(
            self.env(),
            pins,
            download=lambda *a: called.append(a),
            run=lambda *a, **k: called.append(a) or (0, ""),
            out=self.out.append,
        )
        self.assertEqual(1, code)
        self.assertEqual([], called)
        joined = "\n".join(self.out)
        self.assertIn("hash not pinned yet", joined)
        self.assertIn("ARM_TOOLCHAIN_SHA256_LINUX_X86_64", joined)
        self.assertFalse((self.home / ".pico-sdk").exists())

    def test_a_single_placeholder_is_enough_to_refuse(self):
        pins = self.fake_pins()
        pins["PICOTOOL_SHA256_LINUX_X86_64"] = "PENDING"
        code = tf.fetch_toolchain(
            self.env(), pins, download=self.downloader(), run=self.sdk_runner(), out=self.out.append
        )
        self.assertEqual(1, code)
        self.assertIn("PICOTOOL_SHA256_LINUX_X86_64", "\n".join(self.out))

    def test_unsupported_platform_is_stated(self):
        code = tf.fetch_toolchain(self.env(system="Windows", machine="ARM64"), self.fake_pins(), out=self.out.append)
        self.assertEqual(1, code)
        self.assertIn("does not support Windows ARM64", "\n".join(self.out))

    def test_real_pins_cover_every_supported_platform(self):
        """versions.env has a real hash for each platform --fetch-toolchain supports, and plans it."""
        real = load_pins()
        for key in tf.ARM_SUFFIX:
            self.assertIn(key, tf.PICOTOOL_SUFFIX)
            self.assertTrue(is_sha256(real[f"ARM_TOOLCHAIN_SHA256_{key}"]), key)
            self.assertTrue(is_sha256(real[f"PICOTOOL_SHA256_{key}"]), key)
        steps = tf.plan(self.env(system="Darwin", machine="arm64"), real)
        self.assertEqual(
            "https://github.com/raspberrypi/pico-sdk-tools/releases/download/v2.3.0-0/picotool-2.3.0-mac.zip",
            steps[2]["url"],
        )
        self.assertEqual("085ea99ccc2d64309e967a72e307fb113838713a46ba45bf7e156e519cca7d8e", steps[2]["pin"])
        self.assertTrue(steps[1]["url"].endswith("darwin-arm64-arm-none-eabi.tar.xz"))

    def test_windows_plan_and_install_paths_match(self):
        """CI's Windows firmware jobs fetch with `setup-dev.py --fetch-toolchain --toolchain-home`: the plan
        installs where install_paths() says, with the Windows archives and their real pins."""
        real = load_pins()
        env = self.env(system="Windows", machine="AMD64")
        steps = tf.plan(env, real)
        paths = tf.install_paths(env, real)
        self.assertEqual(["PICO_SDK_PATH", "ARM_TOOLCHAIN_DIR", "PICOTOOL_ROOT"], list(paths))
        self.assertEqual(list(paths.values()), [step["dest"] for step in steps])
        self.assertTrue(steps[1]["url"].endswith("mingw-w64-x86_64-arm-none-eabi.zip"))
        self.assertTrue(steps[2]["url"].endswith("x64-win.zip"))
        self.assertEqual(real["ARM_TOOLCHAIN_SHA256_WINDOWS_X86_64"], steps[1]["pin"])
        self.assertEqual(real["PICOTOOL_SHA256_WINDOWS_X86_64"], steps[2]["pin"])

    def test_macos_arm64_single_placeholder_refuses_before_any_download(self):
        for missing in ("PICOTOOL_SHA256_MACOS_ARM64", "ARM_TOOLCHAIN_SHA256_MACOS_ARM64"):
            with self.subTest(missing=missing):
                called = []
                pins = dict(load_pins())
                pins[missing] = "PENDING"
                out = []
                code = tf.fetch_toolchain(
                    self.env(system="Darwin", machine="arm64"),
                    pins,
                    download=lambda *a: called.append(a),
                    run=lambda *a, **k: called.append(a) or (0, ""),
                    out=out.append,
                )
                self.assertEqual(1, code)
                self.assertEqual([], called)
                self.assertIn(missing, "\n".join(out))
                self.assertFalse((self.home / ".pico-sdk").exists())

    def test_intel_macos_is_unsupported_before_any_download(self):
        called = []
        code = tf.fetch_toolchain(
            self.env(system="Darwin", machine="x86_64"),
            load_pins(),
            download=lambda *a: called.append(a),
            run=lambda *a, **k: called.append(a) or (0, ""),
            out=self.out.append,
        )
        self.assertEqual(1, code)
        self.assertEqual([], called)
        joined = "\n".join(self.out)
        self.assertIn("does not support Darwin x86_64", joined)
        self.assertNotIn("macos x86 64", joined)
        for key in load_pins():
            self.assertNotIn("MACOS_X86_64", key)

    def test_macos_zip_layout_and_executable_bit(self):
        archive = self.work / "picotool-mac.zip"
        with zipfile.ZipFile(archive, "w") as zf:
            for name, mode in (("picotool/picotool", 0o100755), ("picotool/picotoolConfig.cmake", 0o100644)):
                info = zipfile.ZipInfo(name)
                info.external_attr = mode << 16
                zf.writestr(info, b"x")
        tf.extract_archive(archive, self.work / "mac", strip=0)
        binary = self.work / "mac" / "picotool" / "picotool"
        self.assertTrue(binary.is_file())
        if os.name != "nt":
            self.assertTrue(os.access(binary, os.X_OK))
            self.assertFalse(os.access(self.work / "mac" / "picotool" / "picotoolConfig.cmake", os.X_OK))

    def test_dry_run_downloads_nothing(self):
        download = self.downloader()
        code = tf.fetch_toolchain(
            self.env(), self.fake_pins(), download=download, run=self.sdk_runner(), dry_run=True, out=self.out.append
        )
        self.assertEqual(0, code)
        self.assertEqual([], download.calls)
        self.assertIn("nothing was downloaded", self.out[-1])

    def test_hash_mismatch_is_rejected_and_nothing_is_installed(self):
        pins = self.fake_pins()
        pins["ARM_TOOLCHAIN_SHA256_LINUX_X86_64"] = "0" * 64
        code = tf.fetch_toolchain(
            self.env(), pins, download=self.downloader(), run=self.sdk_runner(), out=self.out.append, tmp_dir=self.work
        )
        self.assertEqual(1, code)
        self.assertIn("SHA-256 mismatch", "\n".join(self.out))
        self.assertFalse((self.home / ".pico-sdk" / "toolchain").exists())

    def test_download_verified_deletes_a_mismatching_file(self):
        target = self.work / "x.bin"
        with self.assertRaises(tf.FetchError):
            tf.download_verified(
                "https://example.invalid/x", target, "1" * 64, lambda url, dest: Path(dest).write_bytes(b"evil")
            )
        self.assertFalse(target.exists())
        good = hashlib.sha256(b"fine").hexdigest()
        self.assertEqual(
            good,
            tf.download_verified(
                "https://example.invalid/x", target, good, lambda url, dest: Path(dest).write_bytes(b"fine")
            ),
        )
        self.assertTrue(target.exists())

    def test_download_verified_refuses_a_placeholder_without_downloading(self):
        called = []
        with self.assertRaises(tf.FetchError):
            tf.download_verified("https://example.invalid/x", self.work / "y", "PENDING", lambda *a: called.append(a))
        self.assertEqual([], called)

    def test_default_download_refuses_plain_http(self):
        with self.assertRaises(tf.FetchError):
            tf.default_download("http://example.invalid/x", self.work / "z")

    def test_full_fetch_with_local_bytes_builds_the_extension_layout(self):
        download = self.downloader()
        run = self.sdk_runner()
        code = tf.fetch_toolchain(
            self.env(), self.fake_pins(), download=download, run=run, out=self.out.append, tmp_dir=self.work
        )
        self.assertEqual(0, code, "\n".join(self.out))
        root = self.home / ".pico-sdk"
        self.assertEqual(b"gcc", (root / "toolchain" / "15_2_Rel1" / "bin" / "arm-none-eabi-gcc").read_bytes())
        self.assertTrue((root / "picotool" / "2.3.0" / "picotool" / "picotool").is_file())
        self.assertTrue((root / "sdk" / "2.3.0" / "pico_sdk_version.cmake").is_file())
        self.assertEqual(2, len(download.calls))
        self.assertTrue(all(url.startswith("https://") for url in download.calls))
        self.assertTrue(any("submodule" in cmd for cmd in run.commands))
        self.assertEqual([], list(root.rglob("*.partial")))

    def test_existing_installs_are_left_alone(self):
        (self.home / ".pico-sdk" / "toolchain" / "15_2_Rel1").mkdir(parents=True)
        download = self.downloader()
        tf.fetch_toolchain(
            self.env(),
            self.fake_pins(),
            download=download,
            run=self.sdk_runner(),
            out=self.out.append,
            tmp_dir=self.work,
        )
        self.assertEqual(1, len(download.calls))
        self.assertIn("already exists", "\n".join(self.out))

    def test_sdk_commit_mismatch_removes_the_checkout(self):
        code = tf.fetch_toolchain(
            self.env(),
            self.fake_pins(),
            download=self.downloader(),
            run=self.sdk_runner(head="b" * 40),
            out=self.out.append,
            tmp_dir=self.work,
        )
        self.assertEqual(1, code)
        self.assertIn("commit mismatch", "\n".join(self.out))
        self.assertFalse((self.home / ".pico-sdk" / "sdk" / "2.3.0").exists())

    def test_extract_strips_leading_folders_and_refuses_traversal(self):
        archive = self.work / "a.zip"
        make_zip(archive, {"top/bin/tool.exe": b"t", "top/readme": b"r"})
        tf.extract_archive(archive, self.work / "out", strip=1)
        self.assertEqual(b"t", (self.work / "out" / "bin" / "tool.exe").read_bytes())
        evil = self.work / "evil.zip"
        make_zip(evil, {"top/../../escaped.txt": b"x"})
        with self.assertRaises(tf.FetchError):
            tf.extract_archive(evil, self.work / "out2", strip=0)
        self.assertFalse((self.work / "escaped.txt").exists())
        evil_tar = self.work / "evil.tar.gz"
        make_tar(evil_tar, {"../escaped2.txt": b"x"})
        with self.assertRaises(tf.FetchError):
            tf.extract_archive(evil_tar, self.work / "out3", strip=0)
        self.assertFalse((self.work / "escaped2.txt").exists())

    def test_plan_urls_use_https_and_the_pinned_versions(self):
        steps = tf.plan(self.env(), self.fake_pins())
        self.assertEqual(["Pico SDK", "Arm toolchain", "picotool"], [s["name"] for s in steps])
        arm = steps[1]["url"]
        self.assertEqual(
            "https://developer.arm.com/-/media/Files/downloads/gnu/15.2.rel1/binrel/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-eabi.tar.xz",
            arm,
        )
        self.assertEqual(
            "https://github.com/raspberrypi/pico-sdk-tools/releases/download/v2.3.0-0/picotool-2.3.0-x86_64-lin.tar.gz",
            steps[2]["url"],
        )


if __name__ == "__main__":
    unittest.main()
