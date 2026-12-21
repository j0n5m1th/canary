#!/usr/bin/env python3
"""One-command, verifiable release pipeline for the canary firmware (the AMOLED164 board by default).

    python scripts/release.py check [--skip-tests]
    python scripts/release.py bump <X.Y.Z|major|minor|patch> [--date YYYY-MM-DD]
    python scripts/release.py build [--board ID] [--key PATH] [--out DIR] [--skip-tests] [--no-check]
                                    [--allow-unsigned] [--reproducibility-check]
    python scripts/release.py verify DIR [--board ID] [--public-key HEX]
    python scripts/release.py notes [--version X.Y.Z]
    python scripts/release.py tag [--push] [--skip-tests]

Typical flow: write the changelog under "## [Unreleased]" in CHANGELOG.md, `bump`, review and
commit, `build --key <private key outside the repo>`, `verify dist/release --public-key <hex>`,
`tag --push`. The private key is never read from the repository (see scripts/release-sign.py).

`build` stages ONLY what users get into DIR (default dist/release): canary-<version>.uf2,
canary-<version>.bin (canary-<id>-<version> for a board other than the default), manifest.json, manifest.sig, SHA256SUMS and RELEASE_NOTES.md. The ELF,
map and bin that map a field crash back to source go to dist/release-private/<version>-<id>/
and are never staged for users. Nothing here commits, and only `tag` creates a git object.
"""

import argparse
import datetime
import functools
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Callable, NamedTuple, Optional

sys.path.insert(0, str(Path(__file__).resolve().parent))
import board_layout

REPO = Path(__file__).resolve().parent.parent


def _load(name, file):
    spec = importlib.util.spec_from_file_location(name, Path(__file__).resolve().parent / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rm = _load("release_manifest", "release_manifest.py")
signer = _load("release_sign", "release-sign.py")

SEMVER_RE = re.compile(r"^(\d+)\.(\d+)\.(\d+)(?:-rc\.(\d+))?$")
TAG_RE = re.compile(r"^v(\d+\.\d+\.\d+(?:-rc\.\d+)?)$")
UNRELEASED = "## [Unreleased]"
SECTION_RE = re.compile(r"^## \[(?P<name>[^\]]+)\](?: - (?P<date>\d{4}-\d{2}-\d{2}))?[ \t]*$", re.M)
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")


# ---------------------------------------------------------------- versions


def parse_semver(text: str):
    """(major, minor, patch, rc) with rc None for a final release, or None if not valid."""
    m = SEMVER_RE.match(text.strip()) if isinstance(text, str) else None
    if not m:
        return None
    major, minor, patch, rc = m.groups()
    return int(major), int(minor), int(patch), None if rc is None else int(rc)


def semver_key(text: str):
    """Sort key: 1.0.0-rc.2 < 1.0.0 < 1.0.1. Raises ValueError for an invalid version."""
    parsed = parse_semver(text)
    if parsed is None:
        raise ValueError(f"not a valid version (X.Y.Z or X.Y.Z-rc.N): {text!r}")
    major, minor, patch, rc = parsed
    return major, minor, patch, 1 if rc is None else 0, rc or 0


def bump_version(current: str, spec: str) -> str:
    """The version `bump` moves to: major/minor/patch or an explicit X.Y.Z[-rc.N] above current."""
    cur = parse_semver(current)
    if cur is None:
        raise ValueError(f"current VERSION {current!r} is not valid")
    major, minor, patch, rc = cur
    if spec == "major":
        new = f"{major + 1}.0.0"
    elif spec == "minor":
        new = f"{major}.{minor + 1}.0"
    elif spec == "patch":
        # Bumping a release candidate's patch finalizes it instead of skipping a number.
        new = f"{major}.{minor}.{patch}" if rc is not None else f"{major}.{minor}.{patch + 1}"
    else:
        new = spec
    if parse_semver(new) is None:
        raise ValueError(f"not a valid version (X.Y.Z or X.Y.Z-rc.N): {spec!r}")
    if semver_key(new) <= semver_key(current):
        raise ValueError(f"{new} is not greater than the current version {current}")
    return new


def read_version(repo: Path) -> str:
    return (repo / "VERSION").read_text().strip()


def read_epoch(repo: Path) -> int:
    text = (repo / "RELEASE_EPOCH").read_text().strip()
    if not re.fullmatch(r"\d+", text):
        raise ValueError(f"RELEASE_EPOCH is not an integer: {text!r}")
    return int(text)


# ---------------------------------------------------------------- changelog


def changelog_section(text: str, name: str) -> Optional[str]:
    """Body of `## [name]` (stripped), or None when there is no such section."""
    found = [m for m in SECTION_RE.finditer(text) if m.group("name") == name]
    if not found:
        return None
    start = found[0].end()
    following = SECTION_RE.search(text, start)
    body = text[start : following.start() if following else len(text)]
    # Keep-a-Changelog link definitions at the very end are not part of the last section.
    body = re.sub(r"(?:^\[[^\]]+\]: .*\n?)+\Z", "", body.strip() + "\n", flags=re.M)
    return body.strip()


def release_changelog(text: str, version: str, date: str) -> str:
    """CHANGELOG text with `[Unreleased]` renamed to `[version] - date` and a fresh empty
    `[Unreleased]` on top. Raises ValueError if Unreleased is missing or empty."""
    body = changelog_section(text, "Unreleased")
    if body is None:
        raise ValueError("CHANGELOG.md has no '## [Unreleased]' section")
    if not body:
        raise ValueError("the '## [Unreleased]' section of CHANGELOG.md is empty: nothing to release")
    if changelog_section(text, version) is not None:
        raise ValueError(f"CHANGELOG.md already has a section for {version}")
    m = next(m for m in SECTION_RE.finditer(text) if m.group("name") == "Unreleased")
    return text[: m.start()] + f"{UNRELEASED}\n\n## [{version}] - {date}" + text[m.end() :]


def write_text_lf(path: Path, text: str) -> None:
    path.write_bytes(text.replace("\r\n", "\n").encode("utf-8"))


def do_bump(repo: Path, spec: str, date: Optional[str] = None) -> str:
    date = date or datetime.date.today().isoformat()
    if not DATE_RE.match(date):
        raise ValueError(f"--date must be YYYY-MM-DD, got {date!r}")
    new = bump_version(read_version(repo), spec)
    changelog = release_changelog((repo / "CHANGELOG.md").read_text(encoding="utf-8"), new, date)
    epoch = read_epoch(repo) + 1
    # Everything is validated before the first write, so a refusal changes nothing.
    write_text_lf(repo / "VERSION", new + "\n")
    write_text_lf(repo / "RELEASE_EPOCH", f"{epoch}\n")
    write_text_lf(repo / "CHANGELOG.md", changelog)
    return new


# ---------------------------------------------------------------- git helpers


def git(repo: Path, *args, check=True) -> str:
    result = subprocess.run(["git", *args], cwd=repo, capture_output=True, text=True)
    if check and result.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)} failed: {result.stderr.strip()}")
    return result.stdout if result.returncode == 0 else ""


def release_tags(repo: Path):
    """Release tags (vX.Y.Z[-rc.N]) sorted ascending by version."""
    tags = [t for t in git(repo, "tag", "--list", "v*", check=False).split() if TAG_RE.match(t)]
    return sorted(tags, key=lambda t: semver_key(t[1:]))


def tag_epoch(repo: Path, tag: str) -> Optional[int]:
    text = git(repo, "show", f"{tag}:RELEASE_EPOCH", check=False).strip()
    return int(text) if re.fullmatch(r"\d+", text) else None


# ---------------------------------------------------------------- check


def run_command(cmd, cwd) -> int:
    return subprocess.run(cmd, cwd=cwd).returncode


def check(repo: Path, skip_tests=False, run: Optional[Callable] = None, at_tag=False) -> list:
    """Preflight. Returns the list of reasons the tree is not releasable (empty = ok).

    at_tag=True is for CI, which runs on the checkout of the release tag itself: the tag vVERSION
    must then exist and point at HEAD, and VERSION is compared with the tag BEFORE it, not with itself.
    """
    run = run or run_command
    problems = []
    status = git(repo, "status", "--porcelain", check=False).strip()
    if status:
        problems.append("git tree is not clean:\n    " + "\n    ".join(status.splitlines()[:20]))
    version = None
    try:
        version = read_version(repo)
    except OSError:
        problems.append("VERSION file is missing")
    previous = None
    if version is not None:
        if parse_semver(version) is None:
            problems.append(f"VERSION {version!r} is not valid semver (X.Y.Z or X.Y.Z-rc.N)")
        else:
            tags = release_tags(repo)
            if at_tag:
                if f"v{version}" not in tags:
                    problems.append(f"--at-tag: tag v{version} does not exist")
                elif (
                    git(repo, "rev-parse", f"v{version}^{{commit}}", check=False).strip()
                    != git(repo, "rev-parse", "HEAD").strip()
                ):
                    problems.append(f"--at-tag: tag v{version} does not point at HEAD")
                tags = [t for t in tags if t != f"v{version}"]
            previous = tags[-1] if tags else None
            if previous and semver_key(version) <= semver_key(previous[1:]):
                problems.append(f"VERSION {version} is not greater than the latest tag {previous}")
            if not at_tag and f"v{version}" in tags:
                problems.append(f"tag v{version} already exists")
            try:
                section = changelog_section((repo / "CHANGELOG.md").read_text(encoding="utf-8"), version)
            except OSError:
                problems.append("CHANGELOG.md is missing")
            else:
                if section is None:
                    problems.append(f"CHANGELOG.md has no '## [{version}] - YYYY-MM-DD' section for VERSION")
                elif not section:
                    problems.append(f"the CHANGELOG.md section for {version} is empty")
    try:
        epoch = read_epoch(repo)
    except OSError:
        problems.append("RELEASE_EPOCH file is missing")
    except ValueError as e:
        problems.append(str(e))
    else:
        before = tag_epoch(repo, previous) if previous else None
        if before is not None and epoch <= before:
            problems.append(f"RELEASE_EPOCH {epoch} is not greater than {previous}'s ({before})")
    if run([sys.executable, str(REPO / "scripts" / "format.py"), "--check"], repo) != 0:
        problems.append("scripts/format.py --check fails")
    if not skip_tests and run([sys.executable, str(REPO / "scripts" / "run-tests.py"), "--golden"], repo) != 0:
        problems.append("scripts/run-tests.py --golden fails")
    return problems


# ---------------------------------------------------------------- staging


class BuildResult(NamedTuple):
    uf2: Path
    elf: Optional[Path]
    map: Optional[Path]
    bin: Optional[Path]
    flash_bytes: Optional[int] = None  # canary-board.json's flash size; None: the board's board.cmake


def parse_build_id(readelf_output: str) -> Optional[str]:
    m = re.search(r"Build ID:\s*([0-9a-fA-F]+)", readelf_output)
    return m.group(1).lower() if m else None


def elf_build_id(elf: Path) -> Optional[str]:
    tool = shutil.which("arm-none-eabi-readelf")
    if not tool or not elf.exists():
        return None
    out = subprocess.run([tool, "-n", str(elf)], capture_output=True, text=True).stdout
    return parse_build_id(out)


def sha256sums_text(directory: Path) -> str:
    """`sha256sum`-format lines (two spaces) for every file here but SHA256SUMS."""
    lines = []
    for p in sorted(directory.iterdir(), key=lambda p: p.name):
        if p.is_file() and p.name != "SHA256SUMS":
            lines.append(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}")
    return "\n".join(lines) + "\n"


def parse_sha256sums(text: str) -> dict:
    sums = {}
    for n, line in enumerate(text.splitlines(), 1):
        m = re.fullmatch(r"([0-9a-f]{64})  ([^/\\\s][^/\\]*)", line)
        if not m:
            raise ValueError(f"SHA256SUMS line {n} is malformed: {line!r}")
        sums[m.group(2)] = m.group(1)
    return sums


def expected_names(version: str, board: str = rm.RELEASE_BOARD) -> set:
    prefix = board_layout.output_name(board)
    return {
        f"{prefix}-{version}.uf2",
        f"{prefix}-{version}.bin",
        "manifest.json",
        "manifest.sig",
        "SHA256SUMS",
        "RELEASE_NOTES.md",
    }


def load_key(key_path: Path):
    if REPO in key_path.resolve().parents:
        raise ValueError("the release key must live outside the repository")
    return signer.load(key_path)


def _force(func, path, _exc):
    os.chmod(path, 0o700)
    func(path)


def clear_directory(directory: Path, repo: Path) -> None:
    """Empties DIR so it is exactly one release; refuses anything that could be the repo itself."""
    resolved = directory.resolve()
    if resolved == repo.resolve() or resolved in repo.resolve().parents or resolved == resolved.parent:
        raise ValueError(f"refusing to clear {directory}: it is the repository or contains it")
    if directory.exists():
        for child in directory.iterdir():
            if child.is_dir():
                shutil.rmtree(child, onerror=_force)
            else:
                child.unlink()
    directory.mkdir(parents=True, exist_ok=True)


def stage(
    out: Path,
    uf2_bytes: bytes,
    version: str,
    git_sha: str,
    build_id: Optional[str],
    epoch: Optional[int],
    notes: str,
    key=None,
    repo: Path = REPO,
    board: str = rm.RELEASE_BOARD,
    flash_bytes: Optional[int] = None,
) -> dict:
    """Writes one complete release into `out` (emptied first). `key` is an Ed25519 private key
    or None for an unsigned directory. Returns the manifest dict."""
    image = rm.uf2_to_bin(uf2_bytes)
    if len(image) > rm.LICENSE_OFFSET:
        raise ValueError(f"image ({len(image)} B) reaches the license sector at 0x{rm.LICENSE_OFFSET:x}")
    manifest = rm.make_manifest(image, version, git_sha, build_id, epoch, board, flash_bytes)
    clear_directory(out, repo)
    (out / f"{board_layout.output_name(board)}-{version}.uf2").write_bytes(uf2_bytes)
    (out / manifest["file"]).write_bytes(image)
    # Canonical bytes: the signature covers exactly these (the web flasher re-checks them).
    manifest_bytes = json.dumps(manifest, sort_keys=True, separators=(",", ":")).encode()
    (out / "manifest.json").write_bytes(manifest_bytes)
    if key is not None:
        (out / "manifest.sig").write_bytes(key.sign(manifest_bytes))
    write_text_lf(out / "RELEASE_NOTES.md", notes.strip() + "\n")
    write_text_lf(out / "SHA256SUMS", sha256sums_text(out))
    return manifest


def archive_private(
    repo: Path, result: BuildResult, version: str, build_id, sha: str, board: str = rm.RELEASE_BOARD
) -> Path:
    """Symbol material for mapping a field crash back to source. Never part of a user download."""
    target = repo / "dist" / "release-private" / f"{version}-{build_id or sha[:12]}"
    if target.exists():
        shutil.rmtree(target, onerror=_force)
    target.mkdir(parents=True)
    prefix = board_layout.output_name(board)
    for source, name in (
        (result.elf, f"{prefix}.elf"),
        (result.map, f"{prefix}.elf.map"),
        (result.bin, f"{prefix}.bin"),
    ):
        if source and source.exists():
            shutil.copyfile(source, target / name)
    shutil.copyfile(result.uf2, target / f"{prefix}.uf2")
    return target


def firmware_build(repo: Path = REPO, board: str = rm.RELEASE_BOARD) -> BuildResult:
    """The real build: a clean release build of the board."""
    cmd = [sys.executable, str(repo / "scripts" / "build.py"), "--release", "--clean", "--board", board]
    if subprocess.run(cmd, cwd=repo).returncode != 0:
        raise RuntimeError("scripts/build.py --release failed")
    b = repo / board_layout.build_dir_name(board, True)
    info = board_layout.read_board_json(b)
    name = info["output_name"] if info else board_layout.output_name(board)
    return BuildResult(
        b / f"{name}.uf2",
        b / f"{name}.elf",
        b / f"{name}.elf.map",
        b / f"{name}.bin",
        info["flash_bytes"] if info else None,
    )


def do_build(
    repo: Path,
    out: Path,
    key_path: Optional[Path],
    build_fn: Callable[[], BuildResult],
    notes_fallback_ok=False,
    reproducibility=False,
    allow_unsigned=False,
    log=print,
    board: str = rm.RELEASE_BOARD,
) -> int:
    version = read_version(repo)
    if parse_semver(version) is None:
        log(f"!! VERSION {version!r} is not valid semver")
        return 1
    key = None
    if key_path is not None:
        key = load_key(key_path)
    elif not allow_unsigned:
        log("!! no release key: give --key (or CANARY_RELEASE_KEY), or --allow-unsigned for a test build")
        return 1
    notes = changelog_section((repo / "CHANGELOG.md").read_text(encoding="utf-8"), version)
    if not notes:
        if not notes_fallback_ok:
            log(f"!! CHANGELOG.md has no filled-in section for {version}")
            return 1
        log(f"warning: no changelog section for {version}; release notes are a placeholder")
        notes = f"## [{version}]\n\nNo changelog entry for this version."
    try:
        epoch = read_epoch(repo)
    except (OSError, ValueError) as e:
        log(f"!! {e}")
        return 1
    sha = rm.git_sha(repo)
    result = build_fn()
    uf2_bytes = result.uf2.read_bytes()
    if reproducibility:
        log("==> reproducibility check: second clean build")
        second = build_fn().uf2.read_bytes()
        if second != uf2_bytes:
            log("!! the two clean builds produced different UF2s: the build is not reproducible")
            return 1
        log("reproducible: both builds are byte-identical")
    build_id = elf_build_id(result.elf) if result.elf else None
    if build_id is None:
        log("warning: the ELF has no GNU build-id (or readelf is missing); manifest build_id is null")
    stage(out, uf2_bytes, version, sha, build_id, epoch, notes, key, repo, board, result.flash_bytes)
    private = archive_private(repo, result, version, build_id, sha, board)
    log(f"release {version} (epoch {epoch}, git {sha[:12]}, build-id {build_id}) staged in {out}")
    for p in sorted(out.iterdir()):
        log(f"  {p.name}  {p.stat().st_size} B")
    log(f"symbol material (NOT for users): {private}")
    if key is None:
        log("!! these artifacts are UNSIGNED: the web flasher will refuse them; never publish them")
    else:
        log(f"signed; public key (hex): {signer.public_hex(key)}")
    return 0


# ---------------------------------------------------------------- verify


def default_public_key(repo: Path) -> str:
    try:
        return json.loads((repo / "site" / "public" / "release-config.json").read_text())["publicKey"]
    except (OSError, ValueError, KeyError):
        return ""


def verify(directory: Path, public_key_hex: str, board: str = rm.RELEASE_BOARD) -> list:
    """Independent check of a release directory. Returns every failure found (empty = ok)."""
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

    bad = []
    if not directory.is_dir():
        return [f"{directory} is not a directory"]
    files = {p.name: p for p in directory.iterdir()}
    manifest = None
    manifest_bytes = b""
    if "manifest.json" not in files:
        bad.append("manifest.json is missing")
    else:
        manifest_bytes = files["manifest.json"].read_bytes()
        try:
            manifest = json.loads(manifest_bytes.decode("utf-8"))
            if not isinstance(manifest, dict):
                raise ValueError("not an object")
        except ValueError as e:
            manifest = None
            bad.append(f"manifest.json does not parse: {e}")
    if manifest is not None:
        canonical = json.dumps(manifest, sort_keys=True, separators=(",", ":")).encode()
        if canonical != manifest_bytes:
            bad.append("manifest.json is not in canonical form (sorted keys, compact, no trailing newline)")
    version = manifest.get("version") if manifest else None
    if manifest is not None and (not isinstance(version, str) or parse_semver(version) is None):
        bad.append(f"manifest version {version!r} is not valid semver")
        version = None

    # SHA256SUMS against every file.
    if "SHA256SUMS" not in files:
        bad.append("SHA256SUMS is missing")
    else:
        try:
            sums = parse_sha256sums(files["SHA256SUMS"].read_text(encoding="utf-8"))
        except ValueError as e:
            sums = {}
            bad.append(str(e))
        for name, digest in sums.items():
            if name not in files:
                bad.append(f"SHA256SUMS lists {name}, which is missing")
            elif hashlib.sha256(files[name].read_bytes()).hexdigest() != digest:
                bad.append(f"{name} does not match SHA256SUMS")
        for name in files:
            if name != "SHA256SUMS" and files[name].is_file() and name not in sums:
                bad.append(f"{name} is not covered by SHA256SUMS")

    if version:
        prefix = board_layout.output_name(board)
        for name in sorted(expected_names(version, board) - set(files)):
            if name not in ("manifest.json", "SHA256SUMS"):
                bad.append(f"{name} is missing")
        for name in sorted(set(files) - expected_names(version, board)):
            bad.append(f"unexpected file {name}")
        if manifest.get("file") != f"{prefix}-{version}.bin":
            bad.append(f"manifest file {manifest.get('file')!r} does not match version {version}")
        if manifest.get("product") != "display" or manifest.get("board_target") != board:
            bad.append(f"manifest is not for the {board} board")
        binfile, uf2file = files.get(f"{prefix}-{version}.bin"), files.get(f"{prefix}-{version}.uf2")
        image = binfile.read_bytes() if binfile else None
        if image is not None:
            if manifest.get("size") != len(image):
                bad.append(f"manifest size {manifest.get('size')} != .bin size {len(image)}")
            if manifest.get("sha256") != hashlib.sha256(image).hexdigest():
                bad.append("manifest sha256 does not match the .bin")
        if uf2file and image is not None:
            try:
                if rm.uf2_to_bin(uf2file.read_bytes()) != image:
                    bad.append("the .bin is not the UF2's flash image")
            except ValueError as e:
                bad.append(f"the UF2 is invalid: {e}")
    elif manifest is None:
        for name in sorted(files):
            if name not in ("manifest.json", "SHA256SUMS"):
                bad.append(f"cannot judge {name} without a valid manifest")

    # Signature last, over the exact manifest bytes.
    if "manifest.sig" in files and manifest_bytes:
        try:
            key = Ed25519PublicKey.from_public_bytes(bytes.fromhex(public_key_hex))
            key.verify(files["manifest.sig"].read_bytes(), manifest_bytes)
        except InvalidSignature:
            bad.append("manifest.sig does NOT verify against the public key")
        except ValueError:
            bad.append("the public key is not a valid 32-byte Ed25519 key in hex")
    return bad


# ---------------------------------------------------------------- commands


def _report(problems) -> int:
    print("release check FAILED:")
    for p in problems:
        print(f"  - {p}")
    return 1


def cmd_check(args) -> int:
    problems = check(REPO, args.skip_tests, at_tag=args.at_tag)
    if problems:
        return _report(problems)
    print(f"release check ok: {read_version(REPO)} (epoch {read_epoch(REPO)})")
    return 0


def cmd_bump(args) -> int:
    try:
        new = do_bump(REPO, args.target, args.date)
    except (ValueError, OSError) as e:
        print(f"bump refused: {e}", file=sys.stderr)
        return 1
    print(f"VERSION is now {new}, RELEASE_EPOCH {read_epoch(REPO)}, CHANGELOG.md has a [{new}] section.")
    print("Next: review `git diff`, commit, then `python scripts/release.py build --key <key>`,")
    print("`python scripts/release.py verify dist/release --public-key <hex>`, `python scripts/release.py tag --push`.")
    return 0


def cmd_build(args) -> int:
    if not args.no_check:
        problems = check(REPO, args.skip_tests)
        if problems:
            return _report(problems)
    env_key = os.environ.get("CANARY_RELEASE_KEY")
    key_path = args.key or (Path(env_key) if env_key else None)
    try:
        return do_build(
            REPO,
            args.out,
            key_path,
            functools.partial(firmware_build, REPO, args.board),
            notes_fallback_ok=args.no_check,
            reproducibility=args.reproducibility_check,
            allow_unsigned=args.allow_unsigned,
            board=args.board,
        )
    except (ValueError, RuntimeError, OSError) as e:
        print(f"!! {e}", file=sys.stderr)
        return 1


def cmd_verify(args) -> int:
    key = args.public_key or default_public_key(REPO)
    if not key:
        print("!! site/public/release-config.json has no publicKey yet: give --public-key HEX", file=sys.stderr)
        return 1
    failures = verify(args.dir, key, args.board)
    if failures:
        print(f"verify FAILED for {args.dir}:")
        for f in failures:
            print(f"  - {f}")
        return 1
    print(f"verify ok: {args.dir} (checksums, manifest, .bin == UF2, signature, file set)")
    return 0


def cmd_notes(args) -> int:
    version = args.version or read_version(REPO)
    section = changelog_section((REPO / "CHANGELOG.md").read_text(encoding="utf-8"), version)
    if not section:
        print(f"CHANGELOG.md has no filled-in section for {version}", file=sys.stderr)
        return 1
    print(section)
    return 0


def cmd_tag(args) -> int:
    problems = check(REPO, args.skip_tests)
    if problems:
        return _report(problems)
    version = read_version(REPO)
    notes = changelog_section((REPO / "CHANGELOG.md").read_text(encoding="utf-8"), version)
    git(REPO, "tag", "-a", f"v{version}", "-m", f"Canary {version}\n\n{notes}")
    print(f"created tag v{version}")
    if args.push:
        git(REPO, "push", "origin", f"v{version}")
        print(f"pushed v{version}")
    else:
        print(f"not pushed: `git push origin v{version}` (or rerun with --push)")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("check", help="preflight")
    p.add_argument("--skip-tests", action="store_true")
    p.add_argument("--at-tag", action="store_true", help="CI: HEAD is the release tag itself (tag must exist at HEAD)")
    p.set_defaults(fn=cmd_check)
    p = sub.add_parser("bump", help="bump VERSION, RELEASE_EPOCH and CHANGELOG.md")
    p.add_argument("target", help="X.Y.Z, X.Y.Z-rc.N, major, minor or patch")
    p.add_argument("--date", default=None, help="YYYY-MM-DD (default: today)")
    p.set_defaults(fn=cmd_bump)
    p = sub.add_parser("build", help="clean release build, staged and signed")
    p.add_argument("--board", default=rm.RELEASE_BOARD, choices=board_layout.known_boards())
    p.add_argument("--key", type=Path, default=None, help="Ed25519 PEM key outside the repo (or CANARY_RELEASE_KEY)")
    p.add_argument("--out", type=Path, default=REPO / "dist" / "release")
    p.add_argument("--skip-tests", action="store_true")
    p.add_argument("--no-check", action="store_true", help="skip the preflight entirely (test builds only)")
    p.add_argument("--allow-unsigned", action="store_true", help="permit a build with no key")
    p.add_argument("--reproducibility-check", action="store_true")
    p.set_defaults(fn=cmd_build)
    p = sub.add_parser("verify", help="independently verify a release directory")
    p.add_argument("--board", default=rm.RELEASE_BOARD, choices=board_layout.known_boards())
    p.add_argument("dir", type=Path)
    p.add_argument("--public-key", default=None, help="hex; default: site/public/release-config.json")
    p.set_defaults(fn=cmd_verify)
    p = sub.add_parser("notes", help="print a version's changelog section")
    p.add_argument("--version", default=None)
    p.set_defaults(fn=cmd_notes)
    p = sub.add_parser("tag", help="create the annotated vX.Y.Z tag")
    p.add_argument("--push", action="store_true")
    p.add_argument("--skip-tests", action="store_true")
    p.set_defaults(fn=cmd_tag)
    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
