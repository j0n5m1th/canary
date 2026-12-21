"""`setup-dev.py --fetch-toolchain`: downloads the Pico SDK, Arm toolchain and picotool into ~/.pico-sdk/.

Opt-in only. Every archive is verified against the SHA-256 in versions.env before it is unpacked, the
SDK (a git checkout) against its pinned commit hash. While a pin is still the PENDING placeholder the
command refuses to start, before any connection is made. The layout is the Pico VS Code extension's:

    ~/.pico-sdk/sdk/<version>/
    ~/.pico-sdk/toolchain/<dir name>/bin/arm-none-eabi-gcc
    ~/.pico-sdk/picotool/<version>/picotool/picotool

Ninja is not fetched (see the doctor's fix line). The download and the subprocess runner are
parameters so tests can prove a hash mismatch is rejected with local bytes.
"""

import hashlib
import shutil
import tarfile
import zipfile
from pathlib import Path

from pins import is_git_commit, is_sha256
from toolchain_doctor import platform_key, toolchain_dir_name

SDK_URL = "https://github.com/raspberrypi/pico-sdk.git"

# Archive names per platform. LINUX_X86_64 is the form ci.yml downloads today; the others are the vendors'
# usual names and have NOT been exercised from this repo, so check each URL when its hash is pinned.
ARM_URL = "https://developer.arm.com/-/media/Files/downloads/gnu/{v}/binrel/arm-gnu-toolchain-{v}-{suffix}"
ARM_SUFFIX = {
    "WINDOWS_X86_64": "mingw-w64-x86_64-arm-none-eabi.zip",
    "LINUX_X86_64": "x86_64-arm-none-eabi.tar.xz",
    "LINUX_AARCH64": "aarch64-arm-none-eabi.tar.xz",
    "MACOS_ARM64": "darwin-arm64-arm-none-eabi.tar.xz",
    # No MACOS_X86_64: Arm publishes no darwin-x86_64 archive for the pinned release (it and its .sha256asc are
    # 404), so Intel macOS is unsupported here and --fetch-toolchain says so before downloading.
}
PICOTOOL_URL = "https://github.com/raspberrypi/pico-sdk-tools/releases/download/v{v}-0/picotool-{v}-{suffix}"
PICOTOOL_SUFFIX = {
    "WINDOWS_X86_64": "x64-win.zip",
    "LINUX_X86_64": "x86_64-lin.tar.gz",
    "LINUX_AARCH64": "aarch64-lin.tar.gz",
    # The release has one picotool-<v>-mac.zip, a universal (x86_64 + arm64) binary. Intel macOS is
    # unsupported only because the Arm toolchain has no archive for it (see ARM_SUFFIX).
    "MACOS_ARM64": "mac.zip",
}


class FetchError(Exception):
    pass


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def default_download(url, destination):
    """Streams `url` (https only) to `destination`. The only function here that touches the network."""
    import urllib.request

    if not url.startswith("https://"):
        raise FetchError(f"refusing a non-https download: {url}")
    with urllib.request.urlopen(url, timeout=60) as response, open(destination, "wb") as out:
        shutil.copyfileobj(response, out)


def default_run(cmd, cwd=None):
    """Runs a command; returns (returncode, combined output)."""
    import subprocess

    done = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors="replace")
    return done.returncode, (done.stdout or "") + (done.stderr or "")


def download_verified(url, destination, expected_sha256, download=default_download):
    """Downloads `url` to `destination`; deletes it and raises FetchError unless its SHA-256 matches."""
    if not is_sha256(expected_sha256):
        raise FetchError(f"hash not pinned yet for {url}")
    download(url, destination)
    actual = sha256_file(destination)
    if actual.lower() != expected_sha256.lower():
        Path(destination).unlink(missing_ok=True)
        raise FetchError(
            f"SHA-256 mismatch for {url}: expected {expected_sha256.lower()}, got {actual}; download discarded"
        )
    return actual


def _stripped(name, strip):
    parts = [part for part in name.replace("\\", "/").split("/") if part]
    return "/".join(parts[strip:])


def _inside(root, relative):
    target = (root / relative).resolve()
    return target == root.resolve() or root.resolve() in target.parents


def extract_archive(archive, destination, strip=0):
    """Unpacks a .zip, .tar.gz or .tar.xz into `destination`, dropping `strip` leading folders.
    Refuses an entry that would land outside `destination`, and (tar) unsafe links."""
    archive, destination = Path(archive), Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as zf:
            for info in zf.infolist():
                relative = _stripped(info.filename, strip)
                if not relative:
                    continue
                if not _inside(destination, relative):
                    raise FetchError(f"archive entry escapes the destination: {info.filename}")
                target = destination / relative
                if info.is_dir():
                    target.mkdir(parents=True, exist_ok=True)
                else:
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with zf.open(info) as src, open(target, "wb") as out:
                        shutil.copyfileobj(src, out)
                    # zipfile drops the Unix mode; keep the owner-execute bit (the mac picotool zip needs it).
                    if (info.external_attr >> 16) & 0o100:
                        target.chmod(target.stat().st_mode | 0o111)
        return
    with tarfile.open(archive) as tf:
        for member in tf:
            relative = _stripped(member.name, strip)
            if not relative:
                continue
            if not _inside(destination, relative):
                raise FetchError(f"archive entry escapes the destination: {member.name}")
            member.name = relative
            if member.islnk():
                member.linkname = _stripped(member.linkname, strip)
            try:
                # filter="data" also refuses absolute names, devices and links that leave the destination.
                tf.extract(member, destination, filter="data")
            except tarfile.FilterError as exc:
                raise FetchError(f"unsafe archive entry {relative}: {exc}") from exc


def _install_archive(archive, final_dir, strip):
    """Unpacks into a sibling .partial folder, then renames it into place, so a failure leaves no half install."""
    partial = final_dir.with_name(final_dir.name + ".partial")
    if partial.exists():
        shutil.rmtree(partial)
    try:
        extract_archive(archive, partial, strip)
        final_dir.parent.mkdir(parents=True, exist_ok=True)
        partial.replace(final_dir)
    finally:
        if partial.exists():
            shutil.rmtree(partial, ignore_errors=True)


def install_paths(env, pins):
    """Where --fetch-toolchain puts each tool, as the three build variables CI exports: PICO_SDK_PATH,
    ARM_TOOLCHAIN_DIR (its bin/ holds the compiler) and PICOTOOL_ROOT (CMAKE_PREFIX_PATH for picotool)."""
    root = env.pico_sdk_dir
    return {
        "PICO_SDK_PATH": root / "sdk" / pins["PICO_SDK_VERSION"],
        "ARM_TOOLCHAIN_DIR": root / "toolchain" / toolchain_dir_name(pins["ARM_TOOLCHAIN_VERSION"]),
        "PICOTOOL_ROOT": root / "picotool" / pins["PICOTOOL_VERSION"],
    }


def plan(env, pins):
    """What --fetch-toolchain would do on this machine: a list of dicts, or raises FetchError.

    Raises when the platform is unsupported or any needed pin is still a placeholder, naming the keys."""
    key = platform_key(env.system, env.machine)
    if key is None or key not in ARM_SUFFIX:
        raise FetchError(
            f"--fetch-toolchain does not support {env.system} {env.machine}; supported: "
            + ", ".join(k.lower().replace("_", " ") for k in ARM_SUFFIX)
            + ". Install the tools yourself (python scripts/setup-dev.py --doctor says how)."
        )
    sdk_version, arm_version, tool_version = (
        pins["PICO_SDK_VERSION"],
        pins["ARM_TOOLCHAIN_VERSION"],
        pins["PICOTOOL_VERSION"],
    )
    paths = install_paths(env, pins)
    steps = [
        {
            "name": "Pico SDK",
            "kind": "git",
            "url": SDK_URL,
            "tag": sdk_version,
            "pin_key": "PICO_SDK_COMMIT",
            "pin": pins.get("PICO_SDK_COMMIT", ""),
            "dest": paths["PICO_SDK_PATH"],
        },
        {
            "name": "Arm toolchain",
            "kind": "archive",
            "url": ARM_URL.format(v=arm_version, suffix=ARM_SUFFIX[key]),
            "pin_key": f"ARM_TOOLCHAIN_SHA256_{key}",
            "pin": pins.get(f"ARM_TOOLCHAIN_SHA256_{key}", ""),
            "dest": paths["ARM_TOOLCHAIN_DIR"],
            "strip": 1,
        },
        {
            "name": "picotool",
            "kind": "archive",
            "url": PICOTOOL_URL.format(v=tool_version, suffix=PICOTOOL_SUFFIX[key]),
            "pin_key": f"PICOTOOL_SHA256_{key}",
            "pin": pins.get(f"PICOTOOL_SHA256_{key}", ""),
            "dest": paths["PICOTOOL_ROOT"],
            "strip": 0,
        },
    ]
    unpinned = [
        s["pin_key"] for s in steps if not (is_git_commit(s["pin"]) if s["kind"] == "git" else is_sha256(s["pin"]))
    ]
    if unpinned:
        raise FetchError(
            "hash not pinned yet: versions.env still has a placeholder for "
            + ", ".join(unpinned)
            + ". Nothing was downloaded. The owner (or plan 4 task T9) must pin the vendor-published hashes first."
        )
    return steps


def fetch_toolchain(env, pins, download=default_download, run=default_run, dry_run=False, out=print, tmp_dir=None):
    """Downloads and installs whatever is missing under ~/.pico-sdk. Returns a process exit code."""
    try:
        steps = plan(env, pins)
    except FetchError as exc:
        out(f"!! fetch-toolchain: {exc}")
        return 1
    import tempfile

    for step in steps:
        out(f"{step['name']}: {step['url']} -> {step['dest']}")
    if dry_run:
        out("dry run: nothing was downloaded")
        return 0
    try:
        with tempfile.TemporaryDirectory(dir=tmp_dir) as scratch:
            for step in steps:
                dest = step["dest"]
                if dest.exists():
                    out(f"{step['name']}: {dest} already exists; leaving it alone")
                    continue
                if step["kind"] == "git":
                    _fetch_sdk(step, dest, run, out)
                else:
                    archive = Path(scratch) / step["url"].rsplit("/", 1)[1]
                    out(f"{step['name']}: downloading and verifying SHA-256")
                    download_verified(step["url"], archive, step["pin"], download)
                    _install_archive(archive, dest, step["strip"])
                    archive.unlink(missing_ok=True)
                out(f"{step['name']}: installed in {dest}")
    except FetchError as exc:
        out(f"!! fetch-toolchain: {exc}")
        return 1
    out("done. Re-run `python scripts/setup-dev.py --doctor`; put the toolchain's bin folder and Ninja on PATH.")
    return 0


def _fetch_sdk(step, dest, run, out):
    dest.parent.mkdir(parents=True, exist_ok=True)
    rc, text = run(["git", "clone", "--depth", "1", "--branch", step["tag"], step["url"], str(dest)])
    if rc != 0:
        shutil.rmtree(dest, ignore_errors=True)
        raise FetchError(f"git clone of the Pico SDK failed: {text.strip()[-300:]}")
    rc, head = run(["git", "-C", str(dest), "rev-parse", "HEAD"])
    if rc != 0 or head.strip().lower() != step["pin"].lower():
        shutil.rmtree(dest, ignore_errors=True)
        raise FetchError(
            f"Pico SDK commit mismatch: expected {step['pin'].lower()}, got {head.strip() or 'nothing'}; checkout discarded"
        )
    rc, text = run(["git", "-C", str(dest), "submodule", "update", "--init", "--depth", "1", "lib/tinyusb", "lib/lwip"])
    if rc != 0:
        shutil.rmtree(dest, ignore_errors=True)
        raise FetchError(f"Pico SDK submodule update failed: {text.strip()[-300:]}")
