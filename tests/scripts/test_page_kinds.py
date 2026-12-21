#!/usr/bin/env python3
"""The custom-page kinds are listed once, in src/pages/page_kinds.def; every other list of them agrees.

The firmware generates its enum and tables from the .def. The copies that cannot be generated (the JSON
schema, scripts/publish-page.py, the web page builder's palette) must name exactly the same kinds, and the
board-only kinds the parser refuses (kBuiltinOnlyKinds in page_def_json.c) must be the same set
publish-page.py reports as built-in only, and none of them a custom-page kind.
"""

import importlib.util
import json
import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
KINDS_DEF = REPO_ROOT / "src" / "pages" / "page_kinds.def"
PARSER = REPO_ROOT / "src" / "pages" / "page_def_json.c"
SCHEMA = REPO_ROOT / "docs" / "nt4-pages.schema.json"
PUBLISH = REPO_ROOT / "scripts" / "publish-page.py"
CATALOG = REPO_ROOT / "site" / "src" / "lib" / "builder" / "catalog.ts"

SPEC = importlib.util.spec_from_file_location("publish_page", PUBLISH)
assert SPEC is not None and SPEC.loader is not None
publish = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(publish)


def def_kinds():
    """[(enumerator id, wire name)] in the .def's order."""
    text = KINDS_DEF.read_text(encoding="utf-8")
    text = re.sub(r"//[^\n]*", "", text)
    return re.findall(r'\bPAGE_KIND\(\s*([A-Z0-9_]+)\s*,\s*"([a-z0-9_]+)"', text)


def parser_builtin_only():
    block = re.search(r"kBuiltinOnlyKinds\[\] = \{(.*?)\};", PARSER.read_text(encoding="utf-8"), re.DOTALL)
    return re.findall(r'"([a-z0-9_]+)"', block.group(1))


def catalog_kinds():
    text = CATALOG.read_text(encoding="utf-8")
    return re.findall(r'\bkind: "([a-z0-9_]+)"', text) + re.findall(r'\bpreset\("([a-z0-9_]+)"', text)


class PageKindsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pairs = def_kinds()
        cls.names = [name for _, name in cls.pairs]

    def test_the_list_parses(self):
        self.assertGreater(len(self.names), 40)
        self.assertEqual(len(set(self.names)), len(self.names), "a kind is listed twice")
        self.assertEqual(len({i for i, _ in self.pairs}), len(self.pairs), "an enumerator is listed twice")

    def test_every_enumerator_is_its_wire_name_upper_cased(self):
        for ident, name in self.pairs:
            self.assertEqual(ident.lower(), name)

    def test_the_schema_names_the_same_kinds_in_the_same_order(self):
        schema = json.loads(SCHEMA.read_text(encoding="utf-8"))
        self.assertEqual(schema["$defs"]["widget"]["properties"]["type"]["enum"], self.names)

    def test_publish_page_names_the_same_kinds_in_the_same_order(self):
        self.assertEqual(publish.KINDS, self.names)

    def test_the_page_builder_palette_names_the_same_kinds(self):
        found = catalog_kinds()
        self.assertEqual(len(set(found)), len(found), "the palette lists a kind twice")
        self.assertEqual(sorted(found), sorted(self.names))

    def test_the_built_in_only_kinds_agree_and_are_not_custom_kinds(self):
        board_only = parser_builtin_only()
        self.assertTrue(board_only)
        self.assertEqual(sorted(board_only), sorted(publish.BUILTIN_ONLY_KINDS))
        self.assertEqual(set(board_only) & set(self.names), set())


if __name__ == "__main__":
    unittest.main()
