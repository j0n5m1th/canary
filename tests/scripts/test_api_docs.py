#!/usr/bin/env python3
"""docs/nt4-api.md's generated tables (page fields, widget fields, per-kind rules) must be current:
scripts/gen-api-docs.py renders them from docs/nt4-pages.schema.json.

Every JSON block in docs/custom-pages.md is either a complete page that passes
`scripts/publish-page.py --check`, or sits directly under a `<!-- fragment -->` comment."""

import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
GENERATOR = REPO_ROOT / "scripts" / "gen-api-docs.py"
DOC = REPO_ROOT / "docs/nt4-api.md"
TUTORIAL = REPO_ROOT / "docs/custom-pages.md"
README = REPO_ROOT / "README.md"
PUBLISH_PAGE = REPO_ROOT / "scripts" / "publish-page.py"
FRAGMENT_MARK = "<!-- fragment -->"


def load_generator():
    spec = importlib.util.spec_from_file_location("gen_api_docs", GENERATOR)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ApiDocsTest(unittest.TestCase):
    def test_the_generated_tables_are_current(self):
        result = subprocess.run(
            [sys.executable, str(GENERATOR), "--check"], capture_output=True, text=True, cwd=REPO_ROOT
        )
        self.assertEqual(result.returncode, 0, result.stderr or "docs/nt4-api.md is out of date")

    def test_every_marker_pair_is_in_the_doc(self):
        text = DOC.read_text(encoding="utf-8")
        for name in load_generator().BLOCKS:
            self.assertEqual(text.count(f"<!-- schema:{name}:begin -->"), 1, name)
            self.assertEqual(text.count(f"<!-- schema:{name}:end -->"), 1, name)

    def test_every_kind_in_the_schema_has_a_row(self):
        generator = load_generator()
        import json

        schema = json.loads(generator.SCHEMA.read_text(encoding="utf-8"))
        rendered = "\n".join(generator.render(schema)["kinds"])
        for kind in schema["$defs"]["widget"]["properties"]["type"]["enum"]:
            self.assertIn(f"| `{kind}` |", rendered)


def json_blocks(text):
    """(1-based line of the opening fence, body, is_fragment) for every ```json block."""
    lines = text.splitlines()
    blocks = []
    i = 0
    while i < len(lines):
        if lines[i].strip() == "```json":
            start = i
            body = []
            i += 1
            while i < len(lines) and lines[i].strip() != "```":
                body.append(lines[i])
                i += 1
            previous = lines[start - 1].strip() if start else ""
            blocks.append((start + 1, "\n".join(body), previous == FRAGMENT_MARK))
        i += 1
    return blocks


class CustomPagesDocTest(unittest.TestCase):
    def test_the_tutorial_has_complete_pages(self):
        blocks = json_blocks(TUTORIAL.read_text(encoding="utf-8"))
        complete = [b for b in blocks if not b[2]]
        self.assertGreaterEqual(len(complete), 2, "the tutorial lost its complete example pages")

    def test_every_complete_page_passes_the_offline_check(self):
        for line, body, fragment in json_blocks(TUTORIAL.read_text(encoding="utf-8")):
            if fragment:
                continue
            where = f"docs/custom-pages.md line {line}"
            try:
                page = json.loads(body)
            except ValueError as error:
                self.fail(f"{where}: not valid JSON ({error}); mark a fragment with {FRAGMENT_MARK}")
            self.assertIn("widgets", page, f"{where}: not a page; mark a fragment with {FRAGMENT_MARK}")
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "Example.json"
                path.write_text(body, encoding="utf-8")
                result = subprocess.run(
                    [sys.executable, str(PUBLISH_PAGE), "--check", str(path)],
                    capture_output=True,
                    text=True,
                    cwd=REPO_ROOT,
                )
            self.assertEqual(result.returncode, 0, f"{where}: {result.stdout}{result.stderr}")

    def test_the_readme_page_is_the_tutorials_first_page_and_passes_the_check(self):
        readme_blocks = [b for b in json_blocks(README.read_text(encoding="utf-8")) if not b[2]]
        self.assertEqual(len(readme_blocks), 1, "README.md should show exactly one complete page")
        _, body, _ = readme_blocks[0]
        tutorial_first = next(b for b in json_blocks(TUTORIAL.read_text(encoding="utf-8")) if not b[2])
        self.assertEqual(
            json.loads(body), json.loads(tutorial_first[1]), "README.md's page differs from docs/custom-pages.md"
        )
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "Shot.json"
            path.write_text(body, encoding="utf-8")
            result = subprocess.run(
                [sys.executable, str(PUBLISH_PAGE), "--check", str(path)],
                capture_output=True,
                text=True,
                cwd=REPO_ROOT,
            )
        self.assertEqual(result.returncode, 0, f"README.md: {result.stdout}{result.stderr}")

    def test_the_readme_java_is_taken_from_the_tutorial(self):
        def java_lines(text):
            lines = text.splitlines()
            start = lines.index("```java")
            end = lines.index("```", start + 1)
            return [line.strip() for line in lines[start + 1 : end] if line.strip()]

        tutorial = set(java_lines(TUTORIAL.read_text(encoding="utf-8")))
        for line in java_lines(README.read_text(encoding="utf-8")):
            self.assertIn(line, tutorial, f"README.md Java line not in docs/custom-pages.md: {line}")


if __name__ == "__main__":
    unittest.main()
