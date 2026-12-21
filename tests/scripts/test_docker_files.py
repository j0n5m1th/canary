#!/usr/bin/env python3
"""The build container files (docker/, docker-compose.yml, .dockerignore) agree with each other.

They cannot be built here (that needs a Docker daemon), so these tests pin the cross-file facts a later edit can
silently break:

  * every file the Dockerfile COPYs from the build context is let through by .dockerignore (which excludes
    everything else), or the build fails only on the next person's machine;
  * every named volume laid over /workspace is handed to the dev user by the entrypoint (CANARY_VOLUME_DIRS), and
    nothing else is listed there;
  * the `wasm` service uses the Emscripten version scripts/build-pagebuilder-wasm.py is tested with;
  * every service is in a profile, so a plain `docker compose up` starts nothing.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def read(rel):
    return (REPO_ROOT / rel).read_text(encoding="utf-8")


def compose_services():
    """{service name: its text} from docker-compose.yml's top-level `services:` block."""
    block = read("docker-compose.yml").split("\nservices:\n", 1)[1].split("\nvolumes:\n", 1)[0]
    parts = re.split(r"^  ([A-Za-z0-9_-]+):\n", block, flags=re.MULTILINE)
    return {parts[i]: parts[i + 1] for i in range(1, len(parts), 2)}


class DockerFiles(unittest.TestCase):
    def test_every_copied_file_passes_the_dockerignore(self):
        allowed = {line[1:].strip() for line in read(".dockerignore").splitlines() if line.startswith("!")}
        copied = set()
        for line in read("docker/Dockerfile").splitlines():
            match = re.match(r"COPY\s+(?!--from)(.+)", line)
            if match:
                *sources, _destination = match.group(1).split()
                copied.update(sources)
        self.assertTrue(copied)
        self.assertEqual(set(), copied - allowed, "COPY sources that .dockerignore excludes")
        self.assertEqual(set(), allowed - copied, "files .dockerignore lets in that no COPY uses")

    def test_the_dockerignore_excludes_everything_else(self):
        first = [line for line in read(".dockerignore").splitlines() if line and not line.startswith("#")][0]
        self.assertEqual("**", first)

    def test_volumes_over_the_workspace_are_chowned_by_the_entrypoint(self):
        text = read("docker-compose.yml")
        dev = text.split("x-dev:", 1)[1].split("\nservices:\n", 1)[0]
        mounted = set(re.findall(r"^\s+- [a-z-]+:(/[^\s]+)$", dev, flags=re.MULTILINE))
        listed_block = re.search(r"CANARY_VOLUME_DIRS: >-\n((?:\s+/[^\n]+\n)+)", dev)
        self.assertIsNotNone(listed_block)
        listed = set(listed_block.group(1).split())
        self.assertEqual(mounted, listed, "named volumes in `volumes:` vs CANARY_VOLUME_DIRS")
        self.assertIn("CANARY_VOLUME_DIRS", read("docker/entrypoint.sh"))

    def test_the_named_volumes_are_declared(self):
        text = read("docker-compose.yml")
        used = set(re.findall(r"^\s+- ([a-z-]+):/", text, flags=re.MULTILINE))
        declared = set(re.findall(r"^  ([a-z-]+):$", text.split("\nvolumes:\n")[-1], flags=re.MULTILINE))
        self.assertEqual(used, declared)

    def test_the_wasm_service_uses_the_emscripten_version_the_build_script_pins(self):
        script = read("scripts/build-pagebuilder-wasm.py")
        version = re.search(r'EMSDK_VERSION = "([^"]+)"', script).group(1)
        self.assertIn(f"image: emscripten/emsdk:{version}", compose_services()["wasm"])

    def test_every_service_is_in_a_profile(self):
        for name, body in compose_services().items():
            self.assertIn("profiles:", body, name)

    def test_the_entrypoint_uses_unix_line_endings(self):
        self.assertNotIn(b"\r", (REPO_ROOT / "docker/entrypoint.sh").read_bytes())


if __name__ == "__main__":
    unittest.main()
