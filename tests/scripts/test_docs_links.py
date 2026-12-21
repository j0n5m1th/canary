#!/usr/bin/env python3
"""Every relative link in a tracked Markdown file must point at a file or directory that exists.

Only the file part of a link is checked (anchors are ignored). http(s), mailto and pure-anchor links
are skipped, as are links inside fenced code blocks and inline code.

The agent guides (CLAUDE.md and the skills under .claude/skills/) name files in backticks instead of
links. A backticked word that looks like a tracked repo path must exist too.
"""

import re
import subprocess
import unittest
from pathlib import Path
from urllib.parse import unquote

REPO_ROOT = Path(__file__).resolve().parents[2]

# (file, target) pairs that are known to dangle and are deliberately left alone.
ALLOWED_BROKEN: set = set()

# History is not rewritten when a doc moves, so old release notes keep their old paths.
SKIP_FILES = {"CHANGELOG.md"}

FENCE = re.compile(r"^\s*(```|~~~)")
INLINE_CODE = re.compile(r"`[^`\n]*`")
INLINE_LINK = re.compile(r"!?\[[^\]\n]*\]\(\s*(<[^>\n]*>|[^)\s]*)[^)\n]*\)")
REF_DEF = re.compile(r"^\s{0,3}\[[^\]\n]+\]:\s*(<[^>\n]*>|\S+)", re.M)
SKIP_SCHEME = re.compile(r"^(?:[a-zA-Z][a-zA-Z0-9+.-]*:|//)")


def tracked_markdown():
    out = subprocess.check_output(["git", "ls-files", "*.md"], cwd=REPO_ROOT, text=True)
    return [p for p in out.splitlines() if (REPO_ROOT / p).is_file()]


def link_targets(text):
    kept = []
    in_fence = False
    for line in text.splitlines():
        if FENCE.match(line):
            in_fence = not in_fence
            continue
        if not in_fence:
            kept.append(INLINE_CODE.sub("", line))
    body = "\n".join(kept)
    for m in INLINE_LINK.finditer(body):
        yield m.group(1)
    for m in REF_DEF.finditer(body):
        yield m.group(1)


def site_routes():
    """The URL paths the Astro site (site/) serves, worked out from its sources.

    A root-relative link in the site's own Markdown (site/src/content/docs/) is a route of the built
    site, not a path in the repository: "/builder/" is site/src/pages/builder.astro.
    """
    site = REPO_ROOT / "site"
    routes = {"/"}
    pages = site / "src" / "pages"
    for page in pages.rglob("*.astro"):
        rel = page.relative_to(pages).with_suffix("")
        if "[" in rel.name:  # the docs' [...slug].astro: its pages are the content ids below
            continue
        route = "/" + "/".join(p for p in rel.parts if p != "index")
        routes.add(route.rstrip("/") + "/" if route != "/" else "/")
    for doc in (site / "src" / "content" / "docs").glob("*.md"):
        routes.add(f"/docs/{doc.stem}/")
    # Repository documents the site serves as docs pages: repoDoc("<id>", "<file>", ...).
    config = (site / "src" / "content.config.ts").read_text(encoding="utf-8")
    for doc_id in re.findall(r'repoDoc\(\s*"([^"]+)"', config):
        routes.add(f"/docs/{doc_id}/")
    # Files copied to the site root: site/public/ as is, and the udev rule and the hardware/ print files
    # build.mjs adds.
    files = {f"/{p.relative_to(site / 'public').as_posix()}" for p in (site / "public").rglob("*") if p.is_file()}
    files |= {f"/{p.name}" for p in (site / "udev").glob("*") if p.is_file()}
    files |= {f"/hardware/{p.name}" for p in (REPO_ROOT / "hardware").glob("*") if p.suffix != ".md"}
    return routes | files


def broken_links():
    site = site_routes()
    broken = []
    for rel in tracked_markdown():
        if rel in SKIP_FILES:
            continue
        text = (REPO_ROOT / rel).read_text(encoding="utf-8", errors="replace")
        for target in link_targets(text):
            target = target.strip("<>")
            if not target or target.startswith("#") or SKIP_SCHEME.match(target):
                continue
            path = unquote(target.split("#", 1)[0].split("?", 1)[0])
            if not path:
                continue
            if rel.startswith("site/src/content/docs/") and path.startswith("/"):
                if path in site or path.rstrip("/") + "/" in site:
                    continue
                broken.append(f"{rel}: {target}")
                continue
            resolved = (REPO_ROOT / rel).parent / path if not path.startswith("/") else REPO_ROOT / path[1:]
            if resolved.exists() or (rel, path) in ALLOWED_BROKEN:
                continue
            broken.append(f"{rel}: {target}")
    return broken


PATH_EXTENSIONS = {
    "md", "py", "c", "cc", "cpp", "h", "hpp", "json", "yml", "yaml", "txt", "cmake", "incl", "ts",
    "mjs", "js", "sh", "ps1", "svg", "html", "toml", "ld",
}  # fmt: skip
# Words that look like paths but are generated, untracked or only examples.
GENERATED_ROOTS = {"build", "build-release", "dist", "node_modules", ".env", "~"}
# Placeholder names in examples, generated outputs and files of other projects (TinyUSB).
EXAMPLE_NAMES = {"page.json", "ShotCalc.json", "SHA256SUMS.txt", "rp2040_usb.c", "usbd.c"}
PATH_WORD = re.compile(r"^[A-Za-z0-9_./-]+$")
CODE_SPAN = re.compile(r"`([^`\n]+)`")
LINE_SUFFIX = re.compile(r":\d+(-\d+)?$")


def looks_like_repo_path(word):
    """The path a backticked word names, or None if it does not look like a tracked file."""
    word = LINE_SUFFIX.sub("", word.rstrip(".,;:)"))
    if word.startswith("./"):
        word = word[2:]
    if not word or word.startswith(("/", "-", "http")) or not PATH_WORD.match(word):
        return None
    parts = word.split("/")
    if parts[0] in GENERATED_ROOTS or "build" in parts or "dist" in parts or "." in parts[:-1]:
        return None
    name = parts[-1]
    extension = name.rsplit(".", 1)[-1] if "." in name else ""
    if name.startswith(".") or (extension not in PATH_EXTENSIONS and not (len(parts) > 1 and word.endswith("/"))):
        return None
    return word


def existing_paths():
    # Untracked files git would not ignore count too, so a guide updated in the same change as
    # the file it names passes (the rule test_comment_references.py already follows).
    out = subprocess.check_output(
        ["git", "ls-files", "--cached", "--others", "--exclude-standard"], cwd=REPO_ROOT, text=True
    )
    files = {p for p in out.splitlines() if (REPO_ROOT / p).is_file()}
    dirs = {"/".join(p.split("/")[:i]) for p in files for i in range(1, len(p.split("/")))}
    return files, dirs


def missing_agent_paths():
    # Only tracked guides are scanned, the same set broken_links() checks; untracked local drafts
    # would put their examples under a rule CI never applies to them.
    files, dirs = existing_paths()
    names = {p.rsplit("/", 1)[-1] for p in files}  # a bare file name may live in any directory
    missing = []
    for rel in tracked_markdown():
        if not (rel == "CLAUDE.md" or rel.startswith(".claude/skills/")):
            continue
        in_fence = False
        for line in (REPO_ROOT / rel).read_text(encoding="utf-8", errors="replace").splitlines():
            if FENCE.match(line):
                in_fence = not in_fence
                continue
            if in_fence:
                continue
            for span in CODE_SPAN.findall(line):
                for word in span.split():
                    path = looks_like_repo_path(word)
                    if path is None:
                        continue
                    beside = (Path(rel).parent / path).as_posix()
                    if path in EXAMPLE_NAMES or ("/" not in path and path in names):
                        continue
                    if not any(c.rstrip("/") in files | dirs for c in (path, beside)):
                        missing.append(f"{rel}: {path}")
    return sorted(set(missing))


class DocsLinks(unittest.TestCase):
    def test_relative_links_resolve(self):
        broken = broken_links()
        self.assertEqual(broken, [], "broken Markdown links:\n" + "\n".join(broken))

    def test_backticked_paths_in_the_agent_guides_exist(self):
        missing = missing_agent_paths()
        self.assertEqual(missing, [], "paths that do not exist:\n" + "\n".join(missing))


if __name__ == "__main__":
    unittest.main(verbosity=1)
