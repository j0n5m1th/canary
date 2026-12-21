#!/usr/bin/env python3
"""The built-in page table (src/pages/page_registry.cpp) must be exactly what
scripts/gen-builtin-pages.py generates from src/pages/builtin/*.json, and the generator must refuse
a broken page."""

import importlib.util
import json
import subprocess
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
GENERATOR = REPO_ROOT / "scripts" / "gen-builtin-pages.py"
SPEC = importlib.util.spec_from_file_location("gen_builtin_pages", GENERATOR)
assert SPEC is not None and SPEC.loader is not None
gen = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(gen)


class BuiltinPagesTests(unittest.TestCase):
    def test_the_committed_table_is_current(self):
        result = subprocess.run([sys.executable, str(GENERATOR), "--check"], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_manifest_lists_every_file_once(self):
        manifest = json.loads((gen.PAGES_DIR / "pages.json").read_text(encoding="utf-8"))["pages"]
        self.assertEqual(sorted(manifest), sorted(p.stem for p in gen.PAGES_DIR.glob("*.json") if p.stem != "pages"))
        self.assertEqual(len(manifest), len(set(manifest)))

    def load(self, doc, key="T"):
        path = Path(self.id() + ".json")
        functions, defines = gen.header_names()
        text = json.dumps(doc)
        original = Path.read_text
        Path.read_text = lambda self, *a, **k: text if self == path else original(self, *a, **k)
        try:
            return gen.load_page(path, key, functions, defines)
        finally:
            Path.read_text = original

    def page(self, **widget):
        w = {"type": "boolean", "topic": "/A", "label": "A", "landscape": {"at": [0, 0], "size": [1, 1]}}
        w.update(widget)
        return {"key": "T", "landscape": {"grid": [2, 2]}, "portrait": "same", "widgets": [w]}

    def test_a_valid_page_loads(self):
        self.assertEqual(self.load(self.page())["key"], "T")

    def test_each_mistake_is_refused(self):
        bad = {
            "cell outside the grid": self.page(landscape={"at": [2, 0], "size": [1, 1]}),
            "unknown provider": self.page(type="local_text", source="no_such_provider", topic=None),
            "kind needs a topic": {
                **self.page(),
                "widgets": [{"type": "boolean", "label": "A", "landscape": {"at": [0, 0], "size": [1, 1]}}],
            },
            "unknown kind": self.page(type="nope"),
            "portrait cell on a same page": self.page(portrait={"at": [0, 0], "size": [1, 1]}),
        }
        bad["unknown provider"]["widgets"][0].pop("topic")
        for name, doc in bad.items():
            with self.subTest(name), self.assertRaises(gen.Problem):
                self.load(doc)

    def test_overlap_is_refused(self):
        doc = self.page()
        doc["widgets"].append(dict(doc["widgets"][0]))
        with self.assertRaises(gen.Problem):
            self.load(doc)


if __name__ == "__main__":
    unittest.main()
