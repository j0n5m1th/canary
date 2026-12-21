"""Detects what a Canary build needs (python, CMake, Ninja, Arm toolchain, Pico SDK, ...).

Shared by `scripts/setup-dev.py --doctor` (the full report) and `scripts/build.py` (a preflight that
points at the doctor). Versions come from versions.env through scripts/pins.py. Every probe goes
through an `Env`, so tests feed fake `--version` output and fake directory layouts instead of the
machine they run on.
"""

import dataclasses
import importlib.metadata
import os
import platform
import re
import shutil
import subprocess
import sys
from pathlib import Path

from pins import REPO_ROOT, load_pins

REQUIRED = "required"  # a firmware build cannot work without it: the doctor exits non-zero
RECOMMENDED = "recommended"  # host tests, formatting, the commit hook: reported, never fails the exit code
OPTIONAL = "optional"  # only some scripts use it

OK, WARN, FAIL = "ok", "warn", "missing"


@dataclasses.dataclass
class Check:
    name: str
    level: str
    status: str  # OK, WARN (usable, but check the note) or FAIL
    detail: str = ""
    fix: str = ""

    @property
    def blocking(self):
        return self.level == REQUIRED and self.status == FAIL


def parse_version(text):
    """The first dotted version (at least major.minor) in `text` as a tuple of ints, or None."""
    match = re.search(r"(\d+)\.(\d+)(?:\.(\d+))?", text or "")
    if not match:
        return None
    return tuple(int(part) for part in match.groups() if part is not None)


def version_str(version):
    return ".".join(str(part) for part in version)


def at_least(found, minimum):
    """Compares version tuples, padding the shorter with zeros."""
    width = max(len(found), len(minimum))
    return tuple(found) + (0,) * (width - len(found)) >= tuple(minimum) + (0,) * (width - len(minimum))


def toolchain_dir_name(version):
    """The Arm release name (dots, lowercase 'rel') -> the Pico extension's folder name (underscores, 'Rel')."""
    return version.replace(".", "_").replace("rel", "Rel")


def platform_key(system, machine):
    """The versions.env platform suffix for this machine (WINDOWS_X86_64, LINUX_AARCH64, ...), or None."""
    machine = machine.lower()
    arch = {"amd64": "X86_64", "x86_64": "X86_64", "x64": "X86_64", "arm64": "ARM64", "aarch64": "ARM64"}.get(machine)
    if arch is None:
        return None
    if system == "Windows":
        return "WINDOWS_X86_64" if arch == "X86_64" else None
    if system == "Linux":
        return "LINUX_X86_64" if arch == "X86_64" else "LINUX_AARCH64"
    if system == "Darwin":
        return f"MACOS_{arch}"
    return None


def _run(cmd):
    try:
        done = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=30)
    except (OSError, subprocess.SubprocessError):
        return 127, ""
    return done.returncode, (done.stdout or "") + (done.stderr or "")


@dataclasses.dataclass
class Env:
    """Everything the checks read from the machine; tests replace the fields."""

    system: str = dataclasses.field(default_factory=platform.system)
    machine: str = dataclasses.field(default_factory=platform.machine)
    home: Path = dataclasses.field(default_factory=Path.home)
    environ: dict = dataclasses.field(default_factory=lambda: dict(os.environ))
    python_version: tuple = dataclasses.field(default_factory=lambda: tuple(sys.version_info[:3]))
    which: object = shutil.which  # name -> path or None
    run: object = _run  # [cmd...] -> (returncode, combined output)
    installed_version: object = None  # distribution name -> version string or None

    def __post_init__(self):
        if self.installed_version is None:
            self.installed_version = _installed_version

    @property
    def pico_sdk_dir(self):
        return self.home / ".pico-sdk"

    def exe(self, name):
        return name + ".exe" if self.system == "Windows" else name


def _installed_version(name):
    try:
        return importlib.metadata.version(name)
    except importlib.metadata.PackageNotFoundError:
        return None


# What to run or install for each tool, per OS. The wording names a command where one exists.
FIXES = {
    "python": {
        "Windows": "install Python {v} from https://www.python.org/downloads/",
        "Linux": "install Python {v} (your package manager, or https://www.python.org/downloads/)",
        "Darwin": "brew install python@{v}, or https://www.python.org/downloads/",
    },
    "cmake": {
        "Windows": "install CMake {v} or newer from https://cmake.org/download/ (or `winget install Kitware.CMake`)",
        "Linux": "install CMake {v} or newer (https://cmake.org/download/, or `pip install cmake`)",
        "Darwin": "brew install cmake",
    },
    "ninja": {
        "Windows": "install Ninja (`winget install Ninja-build.Ninja`, or the Pico VS Code extension) and put it on PATH",
        "Linux": "sudo apt-get install ninja-build (or your package manager's ninja)",
        "Darwin": "brew install ninja",
    },
    "host compiler": {
        "Windows": "install Visual Studio Build Tools with the 'Desktop development with C++' workload",
        "Linux": "sudo apt-get install build-essential (or install clang)",
        "Darwin": "xcode-select --install",
    },
    "arm gcc": {
        "Windows": "python scripts/setup-dev.py --fetch-toolchain, or install the Pico VS Code extension; "
        "then put the toolchain's bin folder on PATH",
        "Linux": "python scripts/setup-dev.py --fetch-toolchain, then put the toolchain's bin folder on PATH",
        "Darwin": "python scripts/setup-dev.py --fetch-toolchain, then put the toolchain's bin folder on PATH",
    },
    "pico sdk": {
        "Windows": "python scripts/setup-dev.py --fetch-toolchain, or install the Pico VS Code extension; "
        "or set PICO_SDK_PATH to a Pico SDK {v} checkout with its submodules",
        "Linux": "python scripts/setup-dev.py --fetch-toolchain, or set PICO_SDK_PATH to a Pico SDK {v} checkout "
        "(git submodule update --init lib/tinyusb lib/lwip)",
        "Darwin": "python scripts/setup-dev.py --fetch-toolchain, or set PICO_SDK_PATH to a Pico SDK {v} checkout "
        "(git submodule update --init lib/tinyusb lib/lwip)",
    },
    "picotool": {
        "Windows": "python scripts/setup-dev.py --fetch-toolchain, or install the Pico VS Code extension",
        "Linux": "python scripts/setup-dev.py --fetch-toolchain, or build/install picotool {v}",
        "Darwin": "python scripts/setup-dev.py --fetch-toolchain, or `brew install picotool`",
    },
}


def fix_for(env, key, pins=None):
    version = {
        "python": (pins or {}).get("PYTHON_VERSION", ""),
        "cmake": (pins or {}).get("CMAKE_MIN_VERSION", ""),
        "pico sdk": (pins or {}).get("PICO_SDK_VERSION", ""),
        "picotool": (pins or {}).get("PICOTOOL_VERSION", ""),
    }.get(key, "")
    return FIXES[key].get(env.system, FIXES[key]["Linux"]).format(v=version)


def check_python(env, pins):
    wanted = parse_version(pins["PYTHON_VERSION"])
    found = env.python_version
    ok = at_least(found, wanted)
    return Check(
        "Python",
        REQUIRED,
        OK if ok else FAIL,
        f"{version_str(found)} (CI uses {pins['PYTHON_VERSION']}; need {pins['PYTHON_VERSION']} or newer)",
        "" if ok else fix_for(env, "python", pins),
    )


def check_cmake(env, pins):
    minimum = parse_version(pins["CMAKE_MIN_VERSION"])
    path = env.which("cmake")
    if not path:
        return Check(
            "CMake", REQUIRED, FAIL, f"missing (need {pins['CMAKE_MIN_VERSION']} or newer)", fix_for(env, "cmake", pins)
        )
    found = parse_version(env.run([path, "--version"])[1])
    need = f"need {pins['CMAKE_MIN_VERSION']} or newer, for CMakePresets.json"
    if found is None:
        return Check("CMake", REQUIRED, FAIL, f"{path} printed no version ({need})", fix_for(env, "cmake", pins))
    if not at_least(found, minimum):
        return Check(
            "CMake", REQUIRED, FAIL, f"{version_str(found)} at {path} is too old ({need})", fix_for(env, "cmake", pins)
        )
    return Check("CMake", REQUIRED, OK, f"{version_str(found)} ({path})")


def _extension_ninjas(env, pins):
    root = env.pico_sdk_dir / "ninja"
    if not root.is_dir():
        return []
    pinned = f"v{pins.get('NINJA_VERSION', '')}"
    folders = sorted((d for d in root.iterdir() if d.is_dir()), key=lambda d: (d.name != pinned, d.name))
    return [d / env.exe("ninja") for d in folders if (d / env.exe("ninja")).is_file()]


def check_ninja(env, pins):
    path = env.which("ninja")
    if path:
        found = parse_version(env.run([path, "--version"])[1])
        return Check("Ninja", REQUIRED, OK, f"{version_str(found) if found else 'version unknown'} ({path})")
    off_path = _extension_ninjas(env, pins)
    if off_path:
        return Check(
            "Ninja",
            REQUIRED,
            FAIL,
            f"found at {off_path[0]} but not on PATH (the presets use the Ninja generator)",
            f"put {off_path[0].parent} on PATH",
        )
    return Check("Ninja", REQUIRED, FAIL, "missing", fix_for(env, "ninja", pins))


def check_host_compiler(env, pins):
    """A compiler for the host tests: cl/gcc/clang on PATH, or on Windows a Visual Studio with the C++ tools."""
    for name in ("cl", "gcc", "clang", "cc"):
        path = env.which(name)
        if path:
            first = (env.run([path, "--version"])[1].strip().splitlines() or [""])[0] if name != "cl" else "MSVC"
            return Check("Host C/C++ compiler", RECOMMENDED, OK, f"{name}: {first} ({path})")
    if env.system == "Windows":
        vswhere = (
            Path(env.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
            / "Microsoft Visual Studio"
            / "Installer"
            / "vswhere.exe"
        )
        if vswhere.is_file():
            rc, out = env.run(
                [
                    str(vswhere),
                    "-latest",
                    "-products",
                    "*",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                ]
            )
            if rc == 0 and out.strip():
                return Check(
                    "Host C/C++ compiler",
                    RECOMMENDED,
                    OK,
                    f"MSVC in {out.strip().splitlines()[0]} (run-tests.py needs no PATH entry)",
                )
    return Check(
        "Host C/C++ compiler",
        RECOMMENDED,
        FAIL,
        "none found (the host tests need one)",
        fix_for(env, "host compiler", pins),
    )


def _toolchain_candidates(env, pins):
    """(gcc path, where it was found) for every arm-none-eabi-gcc this machine has."""
    gcc = env.exe("arm-none-eabi-gcc")
    found = []
    on_path = env.which("arm-none-eabi-gcc")
    if on_path:
        found.append((Path(on_path), "PATH"))
    for var in ("PICO_TOOLCHAIN_PATH", "ARM_TOOLCHAIN_DIR"):
        base = env.environ.get(var)
        if base and (Path(base) / "bin" / gcc).is_file():
            found.append((Path(base) / "bin" / gcc, var))
    root = env.pico_sdk_dir / "toolchain"
    if root.is_dir():
        pinned = toolchain_dir_name(pins["ARM_TOOLCHAIN_VERSION"])
        for folder in sorted((d for d in root.iterdir() if d.is_dir()), key=lambda d: (d.name != pinned, d.name)):
            if (folder / "bin" / gcc).is_file():
                found.append((folder / "bin" / gcc, "extension"))
    return found


def check_arm_gcc(env, pins):
    found = _toolchain_candidates(env, pins)
    if not found:
        return Check("Arm toolchain (arm-none-eabi-gcc)", REQUIRED, FAIL, "missing", fix_for(env, "arm gcc", pins))
    path, where = found[0]
    out = env.run([str(path), "--version"])[1]
    release = re.search(r"(\d+\.\d+)\.Rel(\d+)", out, re.IGNORECASE)
    release_name = f"{release.group(1)}.rel{release.group(2)}" if release else None
    gcc_version = parse_version(out.splitlines()[0] if out.strip() else "")
    label = f"{release_name or ('gcc ' + version_str(gcc_version) if gcc_version else 'version unknown')} ({path})"
    # The build finds the compiler from PATH, from PICO_TOOLCHAIN_PATH (which the SDK reads), or from the
    # Pico VS Code extension's pico-vscode.cmake, which sets PICO_TOOLCHAIN_PATH itself.
    extension_cmake = (env.pico_sdk_dir / "cmake" / "pico-vscode.cmake").is_file()
    reachable = where in ("PATH", "PICO_TOOLCHAIN_PATH") or (where == "extension" and extension_cmake)
    if not reachable:
        return Check(
            "Arm toolchain (arm-none-eabi-gcc)",
            REQUIRED,
            FAIL,
            f"found at {path} but the build cannot see it ({where}, and ~/.pico-sdk/cmake/pico-vscode.cmake is absent)",
            f"put {path.parent} on PATH",
        )
    if release_name and release_name.lower() != pins["ARM_TOOLCHAIN_VERSION"].lower():
        return Check(
            "Arm toolchain (arm-none-eabi-gcc)",
            REQUIRED,
            WARN,
            f"{label}; the repo pins {pins['ARM_TOOLCHAIN_VERSION']}, so images may differ from CI's",
            fix_for(env, "arm gcc", pins),
        )
    return Check("Arm toolchain (arm-none-eabi-gcc)", REQUIRED, OK, label)


def _sdk_version(sdk_dir):
    """The version in <sdk>/pico_sdk_version.cmake as a tuple, or None."""
    try:
        text = (sdk_dir / "pico_sdk_version.cmake").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None
    parts = []
    for part in ("MAJOR", "MINOR", "REVISION"):
        match = re.search(rf"set\(PICO_SDK_VERSION_{part}\s+(\d+)\)", text)
        if not match:
            return None
        parts.append(int(match.group(1)))
    return tuple(parts)


def check_pico_sdk(env, pins):
    wanted = pins["PICO_SDK_VERSION"]
    from_env = env.environ.get("PICO_SDK_PATH")
    sdk_dir = Path(from_env) if from_env else env.pico_sdk_dir / "sdk" / wanted
    where = "PICO_SDK_PATH" if from_env else "~/.pico-sdk"
    name = "Pico SDK"
    if not sdk_dir.is_dir():
        return Check(name, REQUIRED, FAIL, f"missing: no {sdk_dir} (expects {wanted})", fix_for(env, "pico sdk", pins))
    found = _sdk_version(sdk_dir)
    if found is None:
        return Check(
            name,
            REQUIRED,
            FAIL,
            f"{sdk_dir} is not a Pico SDK (no pico_sdk_version.cmake)",
            fix_for(env, "pico sdk", pins),
        )
    if found != parse_version(wanted):
        return Check(
            name,
            REQUIRED,
            FAIL,
            f"{version_str(found)} at {sdk_dir} ({where}); CMakeLists.txt expects {wanted}",
            fix_for(env, "pico sdk", pins),
        )
    empty = [
        sub for sub in ("lib/tinyusb", "lib/lwip") if not (sdk_dir / sub).is_dir() or not any((sdk_dir / sub).iterdir())
    ]
    if empty:
        return Check(
            name,
            REQUIRED,
            FAIL,
            f"{wanted} at {sdk_dir}, but submodule(s) {', '.join(empty)} are empty",
            f"git -C {sdk_dir} submodule update --init lib/tinyusb lib/lwip",
        )
    return Check(name, REQUIRED, OK, f"{wanted} ({sdk_dir})")


def check_picotool(env, pins):
    name = "picotool"
    path = env.which("picotool")
    if not path:
        candidate = env.pico_sdk_dir / "picotool" / pins["PICOTOOL_VERSION"] / "picotool" / env.exe("picotool")
        path = str(candidate) if candidate.is_file() else None
    if not path:
        return Check(
            name,
            OPTIONAL,
            FAIL,
            "not found (only for flashing without a BOOTSEL drive)",
            fix_for(env, "picotool", pins),
        )
    found = parse_version(env.run([path, "version"])[1])
    note = (
        ""
        if found is None or version_str(found) == pins["PICOTOOL_VERSION"]
        else f"; the repo pins {pins['PICOTOOL_VERSION']}"
    )
    return Check(
        name, OPTIONAL, WARN if note else OK, f"{version_str(found) if found else 'version unknown'} ({path}){note}"
    )


def parse_requirements(text):
    """[(distribution name, operator or '', version or '')] for each requirement line in a requirements.txt."""
    parsed = []
    for raw in text.splitlines():
        line = raw.split("#", 1)[0].strip()
        match = re.fullmatch(r"([A-Za-z0-9_.\-]+)\s*(==|>=)?\s*([0-9][0-9A-Za-z.\-]*)?", line)
        if match:
            parsed.append((match.group(1), match.group(2) or "", match.group(3) or ""))
    return parsed


# Packages that only some scripts use; everything else in the requirements files is RECOMMENDED.
OPTIONAL_PACKAGES = {"paramiko": "the Systemcore SSH scripts only"}


def check_packages(env, requirements_text, group, level=RECOMMENDED):
    """One Check per requirement: installed at the pinned (==) or minimum (>=) version, or not."""
    checks = []
    for name, op, wanted in parse_requirements(requirements_text):
        this_level = OPTIONAL if name.lower() in OPTIONAL_PACKAGES else level
        installed = env.installed_version(name)
        label = f"Python package {name}"
        why = f" ({OPTIONAL_PACKAGES[name.lower()]})" if name.lower() in OPTIONAL_PACKAGES else ""
        fix = f"pip install -r scripts/{group}"
        if installed is None:
            checks.append(Check(label, this_level, FAIL, f"not installed{why}", fix))
        elif op == "==" and installed != wanted:
            checks.append(Check(label, this_level, FAIL, f"{installed} installed, {group} pins {wanted}{why}", fix))
        elif op == ">=" and not at_least(parse_version(installed) or (0, 0), parse_version(wanted) or (0, 0)):
            checks.append(
                Check(label, this_level, FAIL, f"{installed} installed, {group} needs {wanted} or newer{why}", fix)
            )
        else:
            checks.append(Check(label, this_level, OK, f"{installed}{why}"))
    return checks


def collect_checks(env=None, pins=None, repo_root=None):
    """Every check except the git hook (setup-dev.py adds that one), in report order."""
    env = env or Env()
    pins = pins or load_pins()
    root = Path(repo_root or REPO_ROOT)
    checks = [
        check_python(env, pins),
        check_cmake(env, pins),
        check_ninja(env, pins),
        check_arm_gcc(env, pins),
        check_pico_sdk(env, pins),
        check_host_compiler(env, pins),
        check_picotool(env, pins),
    ]
    for group in ("requirements.txt", "requirements-dev.txt"):
        path = root / "scripts" / group
        if path.is_file():
            checks += check_packages(env, path.read_text(encoding="utf-8"), group)
    return checks


def build_prerequisites(env=None, pins=None):
    """The blocking failures among the tools scripts/build.py needs to start (CMake, Ninja, the Arm compiler)."""
    env = env or Env()
    pins = pins or load_pins()
    return [c for c in (check_cmake(env, pins), check_ninja(env, pins), check_arm_gcc(env, pins)) if c.blocking]


def format_check(check):
    tag = {OK: "ok", WARN: "warn", FAIL: "MISSING" if check.level == REQUIRED else "missing"}[check.status]
    line = f"[{tag:^7}] {check.name}: {check.detail}"
    if check.status != OK and check.level != REQUIRED:
        line += f"  [{check.level}]"
    if check.status != OK and check.fix:
        line += f"\n          fix: {check.fix}"
    return line


def report(checks, out=print):
    """Prints one line per check and a summary; returns the exit code (1 if a required check failed)."""
    for check in checks:
        out(format_check(check))
    blocking = [c for c in checks if c.blocking]
    lesser = [c for c in checks if c.status != OK and not c.blocking]
    if blocking:
        out(f"\ndoctor: NOT ready to build the firmware; missing: {', '.join(c.name for c in blocking)}")
    else:
        out("\ndoctor: everything required for a firmware build is in place")
    if lesser:
        out(f"doctor: {len(lesser)} recommended/optional item(s) need attention (lines above)")
    return 1 if blocking else 0
