#!/usr/bin/env python3
"""Tests for scripts/release.py: versions, bump, changelog, preflight, staging and verify.

Everything runs in temp directories (a throw-away git repo, a throw-away Ed25519 key); the real
firmware build is an injected callable, so no hardware, network or build is needed."""

import hashlib
import importlib.util
import json
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

REPO_ROOT = Path(__file__).resolve().parents[2]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, REPO_ROOT / "scripts" / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rel = load("release_under_test", "release.py")
rm = rel.rm


def make_uf2(image: bytes) -> bytes:
    out = b""
    blocks = [image[i : i + 256] for i in range(0, len(image), 256)]
    for n, payload in enumerate(blocks):
        header = struct.pack(
            "<8I", rm.UF2_MAGIC0, rm.UF2_MAGIC1, rm.UF2_FLAG_FAMILY, rm.XIP_BASE + n * 256, len(payload), n,
            len(blocks), rm.FAMILY_RP2350_ARM_S,
        )  # fmt: skip
        out += header + payload.ljust(476, b"\0") + struct.pack("<I", rm.UF2_MAGIC_END)
    return out


CHANGELOG = """# Changelog

Intro text.

## [Unreleased]

### Added
- A thing.

## [0.1.0] - 2026-01-01

- First.
"""

IMAGE = bytes(range(256)) * 4


class RepoCase(unittest.TestCase):
    """A temp directory with files and a temp git repo helper."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)
        self.repo = self.tmp / "repo"
        self.repo.mkdir()

    def write(self, name, text):
        (self.repo / name).write_bytes(text.encode())

    def git(self, *args):
        return subprocess.run(["git", *args], cwd=self.repo, capture_output=True, text=True, check=True).stdout

    def init_repo(self, version="0.1.0", epoch=1, changelog=CHANGELOG):
        self.git("init", "-q")
        self.git("config", "user.email", "t@example.com")
        self.git("config", "user.name", "T")
        self.git("config", "commit.gpgsign", "false")
        self.git("config", "tag.gpgsign", "false")
        self.write("VERSION", version + "\n")
        self.write("RELEASE_EPOCH", f"{epoch}\n")
        self.write("CHANGELOG.md", changelog)
        self.commit("init")

    def commit(self, msg):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", msg)


class SemverTests(unittest.TestCase):
    def test_validation(self):
        for good in ("0.0.1", "1.2.3", "10.20.30", "1.0.0-rc.1"):
            self.assertIsNotNone(rel.parse_semver(good), good)
        for bad in ("1.2", "v1.2.3", "1.2.3.4", "01.2.3x", "1.2.3-beta", "1.2.3-rc", "", "1.2.3-rc.1.2", "a.b.c"):
            self.assertIsNone(rel.parse_semver(bad), bad)

    def test_ordering(self):
        order = ["0.9.9", "1.0.0-rc.1", "1.0.0-rc.2", "1.0.0", "1.0.1", "1.1.0", "2.0.0", "10.0.0"]
        self.assertEqual(sorted(reversed(order), key=rel.semver_key), order)
        with self.assertRaises(ValueError):
            rel.semver_key("nope")

    def test_bump_version(self):
        self.assertEqual(rel.bump_version("1.2.3", "patch"), "1.2.4")
        self.assertEqual(rel.bump_version("1.2.3", "minor"), "1.3.0")
        self.assertEqual(rel.bump_version("1.2.3", "major"), "2.0.0")
        self.assertEqual(rel.bump_version("1.2.3", "1.5.0"), "1.5.0")
        self.assertEqual(rel.bump_version("1.2.3", "1.3.0-rc.1"), "1.3.0-rc.1")
        self.assertEqual(rel.bump_version("1.3.0-rc.1", "patch"), "1.3.0")
        for bad in ("1.2.3", "1.2.2", "x", "1.2"):
            with self.assertRaises(ValueError, msg=bad):
                rel.bump_version("1.2.3", bad)


class ChangelogTests(unittest.TestCase):
    def test_section_extraction(self):
        self.assertEqual(rel.changelog_section(CHANGELOG, "0.1.0"), "- First.")
        self.assertEqual(rel.changelog_section(CHANGELOG, "Unreleased"), "### Added\n- A thing.")
        self.assertIsNone(rel.changelog_section(CHANGELOG, "9.9.9"))

    def test_link_definitions_are_not_notes(self):
        text = CHANGELOG + "\n[Unreleased]: https://example.com/a\n[0.1.0]: https://example.com/b\n"
        self.assertEqual(rel.changelog_section(text, "0.1.0"), "- First.")

    def test_release_rewrite_is_exact(self):
        out = rel.release_changelog(CHANGELOG, "0.2.0", "2026-02-03")
        self.assertEqual(
            out,
            CHANGELOG.replace("## [Unreleased]", "## [Unreleased]\n\n## [0.2.0] - 2026-02-03"),
        )
        self.assertEqual(rel.changelog_section(out, "Unreleased"), "")
        self.assertEqual(rel.changelog_section(out, "0.2.0"), "### Added\n- A thing.")

    def test_refuses_empty_or_missing_unreleased(self):
        empty = CHANGELOG.replace("### Added\n- A thing.\n", "")
        with self.assertRaisesRegex(ValueError, "empty"):
            rel.release_changelog(empty, "0.2.0", "2026-02-03")
        with self.assertRaisesRegex(ValueError, "no '## \\[Unreleased\\]'"):
            rel.release_changelog("# Changelog\n", "0.2.0", "2026-02-03")
        with self.assertRaisesRegex(ValueError, "already"):
            rel.release_changelog(CHANGELOG.replace("[0.1.0]", "[0.2.0]"), "0.2.0", "2026-02-03")


class BumpTests(RepoCase):
    def test_bump_edits_the_three_files(self):
        self.init_repo()
        self.assertEqual(rel.do_bump(self.repo, "minor", "2026-03-04"), "0.2.0")
        self.assertEqual((self.repo / "VERSION").read_bytes(), b"0.2.0\n")
        self.assertEqual((self.repo / "RELEASE_EPOCH").read_bytes(), b"2\n")
        text = (self.repo / "CHANGELOG.md").read_text()
        self.assertEqual(text, rel.release_changelog(CHANGELOG, "0.2.0", "2026-03-04"))
        self.assertNotIn(b"\r", (self.repo / "CHANGELOG.md").read_bytes())

    def test_bump_refusal_changes_nothing(self):
        self.init_repo(changelog=CHANGELOG.replace("### Added\n- A thing.\n", ""))
        with self.assertRaises(ValueError):
            rel.do_bump(self.repo, "patch", "2026-03-04")
        self.assertEqual(self.git("status", "--porcelain"), "")
        with self.assertRaises(ValueError):
            rel.do_bump(self.repo, "patch", "03/04/2026")

    def test_explicit_and_lower_versions(self):
        self.init_repo()
        with self.assertRaises(ValueError):
            rel.do_bump(self.repo, "0.0.9", "2026-03-04")
        self.assertEqual(rel.do_bump(self.repo, "1.0.0", "2026-03-04"), "1.0.0")


class CheckTests(RepoCase):
    def ok(self, cmd, cwd):
        return 0

    def run_check(self, **kw):
        return rel.check(
            self.repo,
            skip_tests=kw.pop("skip_tests", False),
            run=kw.pop("run", self.ok),
            at_tag=kw.pop("at_tag", False),
        )

    def released_repo(self):
        """0.2.0 bumped and committed on top of a v0.1.0 tag."""
        self.init_repo()
        self.git("tag", "-a", "v0.1.0", "-m", "x")
        rel.do_bump(self.repo, "minor", "2026-03-04")
        self.commit("bump")

    def test_passes_when_everything_is_in_order(self):
        self.released_repo()
        self.assertEqual(self.run_check(), [])

    def test_at_tag_mode_is_for_the_ci_checkout_of_the_release_tag_itself(self):
        # CI runs `check --at-tag` on the checkout of v0.2.0: the tag exists and points at HEAD, and
        # VERSION must be compared with the tag BEFORE it (v0.1.0), not with itself.
        self.released_repo()
        self.git("tag", "-a", "v0.2.0", "-m", "x")
        plain = self.run_check()
        self.assertTrue(any("already exists" in p for p in plain), plain)
        self.assertTrue(any("not greater than the latest tag v0.2.0" in p for p in plain), plain)
        self.assertEqual(self.run_check(at_tag=True), [])

    def test_at_tag_mode_still_enforces_the_version_order_and_the_tag_position(self):
        self.released_repo()
        # No tag yet: --at-tag insists it exists.
        self.assertTrue(any("tag v0.2.0 does not exist" in p for p in self.run_check(at_tag=True)))
        # A tag that is not at HEAD.
        self.git("tag", "-a", "v0.2.0", "-m", "x")
        self.write("later.txt", "x")
        self.commit("later")
        self.assertTrue(any("does not point at HEAD" in p for p in self.run_check(at_tag=True)))
        # A VERSION that is not greater than the previous tag still fails: a v0.5.0 already exists,
        # and v0.2.0 is now the tag at HEAD.
        self.git("tag", "-d", "v0.2.0")
        self.git("tag", "-a", "v0.5.0", "-m", "x", "HEAD~1")
        self.git("tag", "-f", "-a", "v0.2.0", "-m", "x")
        problems = self.run_check(at_tag=True)
        self.assertTrue(any("not greater than the latest tag v0.5.0" in p for p in problems), problems)

    def test_dirty_tree(self):
        self.released_repo()
        self.write("stray.txt", "x")
        self.assertTrue(any("not clean" in p for p in self.run_check()))

    def test_version_not_greater_than_tag(self):
        self.init_repo()
        self.git("tag", "-a", "v0.1.0", "-m", "x")
        problems = self.run_check()
        self.assertTrue(any("not greater than the latest tag v0.1.0" in p for p in problems))
        self.assertTrue(any("already exists" in p for p in problems))

    def test_invalid_version(self):
        self.init_repo(version="1.2")
        self.assertTrue(any("not valid semver" in p for p in self.run_check()))

    def test_changelog_section_missing_or_only_unreleased(self):
        self.init_repo(version="0.2.0", epoch=2)
        self.assertTrue(any("no '## [0.2.0]" in p for p in self.run_check()))

    def test_epoch_must_increase(self):
        self.init_repo()
        self.git("tag", "-a", "v0.1.0", "-m", "x")
        self.write("VERSION", "0.2.0\n")
        self.write("CHANGELOG.md", CHANGELOG.replace("## [0.1.0]", "## [0.2.0] - 2026-02-02\n\n- n\n\n## [0.1.0]"))
        self.commit("v2")
        problems = self.run_check()
        self.assertTrue(any("RELEASE_EPOCH 1 is not greater" in p for p in problems), problems)
        self.write("RELEASE_EPOCH", "abc\n")
        self.commit("bad epoch")
        self.assertTrue(any("not an integer" in p for p in self.run_check()))

    def test_every_reason_is_listed_at_once(self):
        self.init_repo()
        self.git("tag", "-a", "v0.1.0", "-m", "x")
        self.write("stray.txt", "x")
        problems = self.run_check(run=lambda cmd, cwd: 1)
        text = "\n".join(problems)
        for needle in ("not clean", "latest tag", "format.py --check", "run-tests.py --golden"):
            self.assertIn(needle, text)

    def test_skip_tests_skips_only_the_tests(self):
        self.released_repo()
        seen = []
        self.run_check(skip_tests=True, run=lambda cmd, cwd: seen.append(cmd[1]) or 0)
        self.assertEqual([Path(s).name for s in seen], ["format.py"])

    def test_tags_prefer_the_highest_version_not_the_latest_created(self):
        self.init_repo()
        for t in ("v0.10.0", "v0.9.0", "v1.0.0-rc.1", "notatag"):
            self.git("tag", t)
        self.assertEqual(rel.release_tags(self.repo), ["v0.9.0", "v0.10.0", "v1.0.0-rc.1"])


class SyntheticRelease(RepoCase):
    """A staged release from a tiny fake UF2 and a throw-away key."""

    def setUp(self):
        super().setUp()
        self.key = Ed25519PrivateKey.generate()
        self.pub = rel.signer.public_hex(self.key)
        self.uf2 = make_uf2(IMAGE)
        self.out = self.tmp / "release"
        self.manifest = rel.stage(
            self.out, self.uf2, "1.2.3", "a" * 40, "ab" * 20, 7, "## [1.2.3]\n\n- notes", self.key, self.repo
        )

    def verify(self):
        return rel.verify(self.out, self.pub)

    def test_valid_release_verifies(self):
        self.assertEqual(self.verify(), [])
        self.assertEqual(sorted(p.name for p in self.out.iterdir()), sorted(rel.expected_names("1.2.3")))
        self.assertEqual(self.manifest["build_id"], "ab" * 20)
        self.assertEqual(self.manifest["release_epoch"], 7)
        data = (self.out / "manifest.json").read_bytes()
        self.assertEqual(data, json.dumps(json.loads(data), sort_keys=True, separators=(",", ":")).encode())

    def test_sha256sums_format_matches_sha256sum(self):
        lines = (self.out / "SHA256SUMS").read_text().splitlines()
        self.assertEqual(len(lines), 5)
        for line in lines:
            digest, name = line.split("  ")
            self.assertEqual(hashlib.sha256((self.out / name).read_bytes()).hexdigest(), digest)
        self.assertEqual([line.split("  ")[1] for line in lines], sorted(line.split("  ")[1] for line in lines))
        self.assertNotIn("SHA256SUMS", (self.out / "SHA256SUMS").read_text())

    def test_stale_files_are_removed(self):
        (self.out / "stale.bin").write_bytes(b"old")
        (self.out / "sub").mkdir()
        rel.stage(self.out, self.uf2, "1.2.3", "a" * 40, None, 7, "n", self.key, self.repo)
        self.assertEqual(sorted(p.name for p in self.out.iterdir()), sorted(rel.expected_names("1.2.3")))
        self.assertEqual(self.verify(), [])

    def test_wrong_key(self):
        other = rel.signer.public_hex(Ed25519PrivateKey.generate())
        self.assertTrue(any("does NOT verify" in f for f in rel.verify(self.out, other)))
        self.assertTrue(any("32-byte" in f for f in rel.verify(self.out, "zz")))

    def test_tampered_manifest(self):
        path = self.out / "manifest.json"
        path.write_bytes(path.read_bytes().replace(b'"release_epoch":7', b'"release_epoch":8'))
        failures = self.verify()
        self.assertTrue(any("manifest.json does not match SHA256SUMS" in f for f in failures), failures)
        self.assertTrue(any("does NOT verify" in f for f in failures), failures)

    def test_tampered_bin_even_with_sums_rewritten(self):
        path = self.out / "canary-1.2.3.bin"
        path.write_bytes(b"\xff" + path.read_bytes()[1:])
        (self.out / "SHA256SUMS").write_text(rel.sha256sums_text(self.out))
        failures = self.verify()
        self.assertTrue(any("sha256 does not match the .bin" in f for f in failures), failures)
        self.assertTrue(any("not the UF2's flash image" in f for f in failures), failures)

    def test_uf2_bin_mismatch(self):
        other = make_uf2(bytes(reversed(IMAGE)))
        (self.out / "canary-1.2.3.uf2").write_bytes(other)
        (self.out / "SHA256SUMS").write_text(rel.sha256sums_text(self.out))
        self.assertTrue(any("not the UF2's flash image" in f for f in self.verify()))

    def test_checksum_failures(self):
        (self.out / "RELEASE_NOTES.md").write_text("changed")
        self.assertTrue(any("RELEASE_NOTES.md does not match SHA256SUMS" in f for f in self.verify()))
        (self.out / "RELEASE_NOTES.md").unlink()
        failures = self.verify()
        self.assertTrue(any("lists RELEASE_NOTES.md, which is missing" in f for f in failures), failures)
        self.assertTrue(any("RELEASE_NOTES.md is missing" in f for f in failures), failures)

    def test_extra_file(self):
        (self.out / "extra.txt").write_text("x")
        failures = self.verify()
        self.assertTrue(any("unexpected file extra.txt" in f for f in failures), failures)
        self.assertTrue(any("extra.txt is not covered" in f for f in failures), failures)

    def test_missing_signature_and_manifest(self):
        (self.out / "manifest.sig").unlink()
        self.assertTrue(any("manifest.sig is missing" in f for f in self.verify()))
        (self.out / "manifest.json").unlink()
        failures = self.verify()
        self.assertTrue(any("manifest.json is missing" in f for f in failures), failures)

    def test_version_mismatch_with_file_names(self):
        for suffix in ("uf2", "bin"):
            (self.out / f"canary-1.2.3.{suffix}").rename(self.out / f"canary-1.2.4.{suffix}")
        (self.out / "SHA256SUMS").write_text(rel.sha256sums_text(self.out))
        failures = self.verify()
        self.assertTrue(any("canary-1.2.3.bin is missing" in f for f in failures), failures)
        self.assertTrue(any("unexpected file canary-1.2.4.bin" in f for f in failures), failures)

    def test_non_canonical_manifest(self):
        path = self.out / "manifest.json"
        path.write_bytes(path.read_bytes() + b"\n")
        self.assertTrue(any("canonical" in f for f in self.verify()))

    def test_a_release_for_another_board_uses_its_names_and_verifies_for_it_only(self):
        out = self.tmp / "other"
        rel.stage(out, self.uf2, "1.2.3", "a" * 40, None, 7, "n", self.key, self.repo, "lcd147", 4 * 1024 * 1024)
        self.assertEqual(sorted(p.name for p in out.iterdir()), sorted(rel.expected_names("1.2.3", "lcd147")))
        self.assertIn("canary-lcd147-1.2.3.uf2", {p.name for p in out.iterdir()})
        self.assertEqual(rel.verify(out, self.pub, "lcd147"), [])
        self.assertTrue(any("not for the amoled164 board" in f for f in rel.verify(out, self.pub)))

    def test_unsigned_stage_fails_verify(self):
        rel.stage(self.out, self.uf2, "1.2.3", "a" * 40, None, 7, "n", None, self.repo)
        self.assertFalse((self.out / "manifest.sig").exists())
        self.assertTrue(any("manifest.sig is missing" in f for f in self.verify()))

    def test_refuses_to_clear_the_repo(self):
        with self.assertRaises(ValueError):
            rel.stage(self.repo, self.uf2, "1.2.3", "a" * 40, None, 7, "n", None, self.repo)
        with self.assertRaises(ValueError):
            rel.stage(self.tmp, self.uf2, "1.2.3", "a" * 40, None, 7, "n", None, self.repo)


class BuildOrchestration(RepoCase):
    def setUp(self):
        super().setUp()
        self.init_repo(
            version="0.2.0",
            epoch=2,
            changelog=CHANGELOG.replace("## [0.1.0]", "## [0.2.0] - 2026-02-02\n\n- n\n\n## [0.1.0]"),
        )
        self.key_path = self.tmp / "key.pem"
        self.key = Ed25519PrivateKey.generate()
        self.key_path.write_bytes(
            self.key.private_bytes(
                serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()
            )
        )
        self.builds = 0
        self.logs = []

    def fake_build(self, content=IMAGE, vary=False):
        def build():
            self.builds += 1
            b = self.tmp / f"b{self.builds}"
            b.mkdir()
            data = content + (bytes([self.builds]) * 4 if vary else b"")
            (b / "canary.uf2").write_bytes(make_uf2(data))
            (b / "canary.elf").write_bytes(b"ELF")
            (b / "canary.elf.map").write_bytes(b"MAP")
            (b / "canary.bin").write_bytes(data)
            return rel.BuildResult(b / "canary.uf2", b / "canary.elf", b / "canary.elf.map", b / "canary.bin")

        return build

    def run_build(self, **kw):
        kw.setdefault("key_path", self.key_path)
        return rel.do_build(
            self.repo, self.tmp / "out", build_fn=kw.pop("build_fn", self.fake_build()), log=self.logs.append, **kw
        )

    def test_build_stages_and_verifies(self):
        self.assertEqual(self.run_build(), 0, self.logs)
        pub = rel.signer.public_hex(self.key)
        self.assertEqual(rel.verify(self.tmp / "out", pub), [])
        manifest = json.loads((self.tmp / "out" / "manifest.json").read_text())
        self.assertEqual((manifest["version"], manifest["release_epoch"]), ("0.2.0", 2))
        self.assertEqual(manifest["git_sha"], self.git("rev-parse", "HEAD").strip())
        self.assertIn("- n", (self.tmp / "out" / "RELEASE_NOTES.md").read_text())
        private = list((self.repo / "dist" / "release-private").iterdir())
        self.assertEqual(len(private), 1)
        self.assertEqual(
            sorted(p.name for p in private[0].iterdir()),
            ["canary.bin", "canary.elf", "canary.elf.map", "canary.uf2"],
        )

    def test_unsigned_needs_the_flag(self):
        self.assertEqual(self.run_build(key_path=None), 1)
        self.assertEqual(self.builds, 0)
        self.assertEqual(self.run_build(key_path=None, allow_unsigned=True), 0)
        self.assertFalse((self.tmp / "out" / "manifest.sig").exists())
        self.assertTrue(any("UNSIGNED" in line for line in self.logs))

    def test_key_inside_the_repo_is_refused(self):
        inside = rel.REPO / "tests" / "scripts" / "never-written.pem"
        with self.assertRaises(ValueError):
            rel.load_key(inside)

    def test_reproducibility_check(self):
        self.assertEqual(self.run_build(reproducibility=True), 0, self.logs)
        self.assertEqual(self.builds, 2)
        self.assertEqual(self.run_build(reproducibility=True, build_fn=self.fake_build(vary=True)), 1)
        self.assertTrue(any("not reproducible" in line for line in self.logs))

    def test_missing_changelog_section(self):
        self.write("CHANGELOG.md", CHANGELOG)
        self.assertEqual(self.run_build(), 1)
        self.assertEqual(self.run_build(notes_fallback_ok=True), 0)

    def test_dist_is_ignored_by_git_in_the_repo(self):
        ignored = subprocess.run(["git", "check-ignore", "dist/release-private/x"], cwd=REPO_ROOT, capture_output=True)
        self.assertEqual(ignored.returncode, 0)


class BuildIdAndNotes(unittest.TestCase):
    def test_parse_build_id(self):
        text = "Displaying notes found in: .note.gnu.build-id\n  GNU  0x00000014  NT_GNU_BUILD_ID (unique build ID bitstring)\n    Build ID: 0123ABCDef\n"
        self.assertEqual(rel.parse_build_id(text), "0123abcdef")
        self.assertIsNone(rel.parse_build_id("no notes"))


class CliTests(RepoCase):
    def test_tag_creates_annotated_tag_but_does_not_push(self):
        changelog = CHANGELOG.replace("## [0.1.0]", "## [0.2.0] - 2026-02-02\n\n- n\n\n## [0.1.0]")
        self.init_repo(version="0.2.0", epoch=2, changelog=changelog)
        args = type("A", (), {"skip_tests": True, "push": False})()
        saved = rel.REPO, rel.run_command
        rel.REPO, rel.run_command = self.repo, lambda cmd, cwd: 0
        try:
            self.assertEqual(rel.cmd_tag(args), 0)
            self.assertEqual(rel.cmd_tag(args), 1)  # the tag now exists: check refuses
        finally:
            rel.REPO, rel.run_command = saved
        self.assertEqual(self.git("tag", "--list").strip(), "v0.2.0")
        self.assertIn("- n", self.git("tag", "-l", "-n9", "v0.2.0"))

    def test_bad_commands_exit_nonzero(self):
        self.assertEqual(rel.main(["notes", "--version", "99.0.0"]), 1)
        self.assertEqual(rel.main(["verify", str(self.tmp / "nope"), "--public-key", "00" * 32]), 1)


PRIVATE = REPO_ROOT / "dist" / "release-private"
_private_before = sorted(PRIVATE.iterdir()) if PRIVATE.exists() else []


def tearDownModule():
    # The tests write only inside temp directories, never into the real repo's dist/.
    after = sorted(PRIVATE.iterdir()) if PRIVATE.exists() else []
    assert after == _private_before, "tests wrote into dist/release-private of the real repo"


if __name__ == "__main__":
    unittest.main()
