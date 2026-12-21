#!/usr/bin/env python3
"""docs/nt4-pages.schema.json, the shared page corpus (tests/data/pages) and src/pages/page_def_json.h must agree.

# BEHAVIOR: PAGEDEF-009

The C parser (tests/pages) runs the same corpus against the same .expect files, so a case is judged by
both implementations. Here the JSON Schema must accept every valid/*.json and reject every invalid/*.json
except the ones its .expect marks `schema-accepts` (rules JSON Schema cannot express: cell placement,
overlap, min < max, byte-versus-character lengths, duplicate member names, the 8000-byte limit, ...).
A file that is not even JSON (or not UTF-8) counts as rejected.
"""

import json
import re
import unittest
from pathlib import Path

try:
    from jsonschema import Draft202012Validator
except ImportError as error:  # pragma: no cover
    raise SystemExit(
        "test_page_schema.py needs the jsonschema package: pip install -r scripts/requirements.txt"
    ) from error

REPO_ROOT = Path(__file__).resolve().parents[2]
SCHEMA = REPO_ROOT / "docs/nt4-pages.schema.json"
HEADER = REPO_ROOT / "src" / "pages" / "page_def_json.h"
KINDS_DEF = REPO_ROOT / "src" / "pages" / "page_kinds.def"
CORPUS = REPO_ROOT / "tests" / "data" / "pages"
VALID = sorted((CORPUS / "valid").glob("*.json"))
INVALID = sorted((CORPUS / "invalid").glob("*.json"))
BOM = b"\xef\xbb\xbf"
ACCEPTS = "schema-accepts"


def load_schema():
    return json.loads(SCHEMA.read_text(encoding="utf-8"))


def header_text():
    return HEADER.read_text(encoding="utf-8")


def decode(data):
    """Bytes -> JSON value the way the firmware sees them (one leading BOM skipped, strict UTF-8, strict JSON)."""
    if data.startswith(BOM):
        data = data[3:]

    def refuse(token):
        raise ValueError("not JSON: " + token)

    return json.loads(data.decode("utf-8"), parse_constant=refuse)


def header_defines():
    """Every `#define NAME (expr)` in the header with an integer value, evaluated."""
    values = {}
    for name, expr in re.findall(r"^#define\s+(PAGE_DEF_\w+)\s+([^/\n]+?)\s*(?://.*)?$", header_text(), re.MULTILINE):
        for known, value in values.items():
            expr = re.sub(rf"\b{known}\b", str(value), expr)
        if re.fullmatch(r"[\d\s()+\-*]+", expr):
            values[name] = eval(expr, {"__builtins__": {}})  # noqa: S307 (digits, + - * and parentheses only)
    return values


def header_error_codes():
    """{enumerator suffix: code name from the `// "name"` comment}, COUNT excluded."""
    block = re.search(r"typedef enum \{\s*PAGE_DEF_OK = 0,(.*?)\} page_def_error_code_t;", header_text(), re.DOTALL)
    names = dict(re.findall(r"PAGE_DEF_ERR_([A-Z_]+),\s*//\s*\"([a-z_]+)\"", block.group(1)))
    enumerators = re.findall(r"^\s*PAGE_DEF_ERR_([A-Z_]+),", block.group(1), re.MULTILINE)
    return names, enumerators


def header_kinds():
    """The kind enumerators in order, lower-cased (the enum is generated from page_kinds.def)."""
    return [
        k.lower()
        for k in re.findall(r"^PAGE_KIND\(\s*([A-Z0-9_]+),", KINDS_DEF.read_text(encoding="utf-8"), re.MULTILINE)
    ]


def parse_expect(path):
    text = path.read_bytes().decode("utf-8")
    assert text.endswith("\n") and text.count("\n") == 1, f"{path.name}: must be exactly one newline-terminated line"
    parts = text[:-1].split(" ")
    assert len(parts) in (2, 3), f"{path.name}: expected '<code> <path> [{ACCEPTS}]'"
    if len(parts) == 3:
        assert parts[2] == ACCEPTS, f"{path.name}: unknown flag {parts[2]!r}"
    return parts[0], parts[1], len(parts) == 3


def kind_rule(schema, kind):
    for rule in schema["$defs"]["widget"]["allOf"]:
        if rule["if"]["properties"]["type"]["const"] == kind:
            return rule["then"]
    raise AssertionError("no rule for " + kind)


class PageSchemaTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.schema = load_schema()
        cls.validator = Draft202012Validator(cls.schema)
        cls.codes = list(header_error_codes()[0].values())

    def test_the_schema_is_a_valid_draft_2020_12_schema(self):
        Draft202012Validator.check_schema(self.schema)
        self.assertEqual(self.schema["$schema"], "https://json-schema.org/draft/2020-12/schema")

    def test_every_property_and_def_has_a_description(self):
        missing = []

        def walk(node, where):
            if not isinstance(node, dict):
                return
            for key in ("properties", "$defs"):
                for name, sub in node.get(key, {}).items():
                    if isinstance(sub, dict):
                        if not sub.get("description"):
                            missing.append(f"{where}/{key}/{name}")
                        walk(sub, f"{where}/{key}/{name}")

        walk(self.schema, "")
        self.assertEqual(missing, [])
        self.assertTrue(self.schema["description"] and self.schema["title"])

    def test_the_corpus_is_present(self):
        self.assertGreaterEqual(len(VALID), 25)
        self.assertGreaterEqual(len(INVALID), 80)
        for path in INVALID:
            self.assertTrue(path.with_suffix(".expect").exists(), f"{path.name} has no .expect")
        for path in (CORPUS / "invalid").glob("*.expect"):
            self.assertTrue(path.with_suffix(".json").exists(), f"{path.name} has no .json")

    def test_every_valid_file_validates(self):
        for path in VALID:
            with self.subTest(path.name):
                errors = list(self.validator.iter_errors(decode(path.read_bytes())))
                self.assertEqual(errors, [], [e.message for e in errors][:3])

    def test_every_invalid_file_is_rejected_unless_marked_schema_accepts(self):
        for path in INVALID:
            with self.subTest(path.name):
                code, _, accepts = parse_expect(path.with_suffix(".expect"))
                try:
                    document = decode(path.read_bytes())
                except ValueError:
                    self.assertFalse(accepts, "marked schema-accepts but is not even JSON")
                    continue
                rejected = not self.validator.is_valid(document)
                if accepts:
                    self.assertFalse(rejected, f"marked schema-accepts ({code}) but the schema rejects it")
                else:
                    self.assertTrue(rejected, f"the schema accepts an invalid document ({code}); express it or mark it")

    def test_expect_files_are_well_formed(self):
        for path in sorted((CORPUS / "invalid").glob("*.expect")):
            with self.subTest(path.name):
                code, where, _ = parse_expect(path)
                self.assertIn(code, self.codes)
                if where == "*":
                    self.assertIn(code, ("syntax", "bad_string"), "'*' is only for syntax and bad_string")
                else:
                    self.assertTrue(
                        where == "(root)" or re.fullmatch(r"[^\s\[\]]+(\[\d+\])?(\.[^\s\[\]]+(\[\d+\])?)*", where),
                        where,
                    )

    def test_the_header_error_code_names_are_the_lowercased_enumerators(self):
        names, enumerators = header_error_codes()
        self.assertEqual(sorted(names), sorted(enumerators), 'every enumerator needs a // "name" comment')
        for suffix, name in names.items():
            self.assertEqual(name, suffix.lower())

    def test_every_error_code_is_exercised_by_the_corpus(self):
        seen = {parse_expect(p)[0] for p in (CORPUS / "invalid").glob("*.expect")}
        self.assertEqual(sorted(set(self.codes) - seen - {"bad_key"}), [])
        self.assertNotIn("bad_key", seen, "bad_key is for page keys, not documents")

    def test_every_kind_is_exercised_by_a_valid_file(self):
        seen = set()
        for path in VALID:
            for widget in decode(path.read_bytes())["widgets"]:
                seen.add(widget["type"])
        self.assertEqual(sorted(set(header_kinds()) - seen), [])

    def test_a_valid_file_reaches_every_limit(self):
        documents = [decode(p.read_bytes()) for p in VALID]
        widgets = [w for d in documents for w in d["widgets"]]
        self.assertTrue(any(len(d["widgets"]) == 8 for d in documents))
        self.assertTrue(any(d["landscape"]["grid"] == [8, 8] for d in documents))
        self.assertTrue(any(d["order"] == -1000 for d in documents))
        self.assertTrue(any(d["order"] == 1000 for d in documents))
        self.assertTrue(any(d["portrait"] == "same" for d in documents))
        self.assertTrue(any(w.get("decimals") == 6 for w in widgets))
        self.assertTrue(any(w.get("decimals") == 0 for w in widgets))
        self.assertTrue(any(len(w.get("label", "").encode()) == 31 for w in widgets))
        self.assertTrue(any(len(w.get("topic", "").encode()) == 63 for w in widgets))
        self.assertTrue(any(w["type"] == "command_button" and len(w["topic"].encode()) == 55 for w in widgets))
        self.assertTrue(any(w["type"] == "selectable" and len(w["topic"].encode()) == 48 for w in widgets))
        self.assertTrue(any(w["type"] == "button_group" and w["landscape"]["size"][1] == 4 for w in widgets))
        self.assertTrue(any(len(w.get("unit", "").encode()) == 7 for w in widgets))
        self.assertTrue(any(len(p.read_bytes()) == 8000 for p in VALID))
        self.assertTrue(any(p.read_bytes().startswith(BOM) for p in VALID))


class LimitsMatchHeaderTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.schema = load_schema()
        cls.defines = header_defines()
        cls.widget = cls.schema["$defs"]["widget"]["properties"]

    def test_the_header_defines_were_found(self):
        for name in (
            "PAGE_DEF_VERSION",
            "PAGE_DEF_MAX_WIDGETS",
            "PAGE_DEF_GRID_MAX",
            "PAGE_DEF_ORDER_MIN",
            "PAGE_DEF_ORDER_MAX",
            "PAGE_DEF_TOPIC_MAX",
            "PAGE_DEF_LABEL_MAX",
            "PAGE_DEF_UNIT_MAX",
            "PAGE_DEF_DECIMALS_MAX",
            "PAGE_DEF_COMMAND_BASE_MAX",
            "PAGE_DEF_SELECTABLE_BASE_MAX",
        ):
            self.assertIn(name, self.defines)
        self.assertEqual(self.defines["PAGE_DEF_COMMAND_BASE_MAX"], 55)
        self.assertEqual(self.defines["PAGE_DEF_SELECTABLE_BASE_MAX"], 48)

    def test_version_and_page_limits(self):
        props = self.schema["properties"]
        self.assertEqual(props["version"]["const"], self.defines["PAGE_DEF_VERSION"])
        self.assertEqual(props["order"]["minimum"], self.defines["PAGE_DEF_ORDER_MIN"])
        self.assertEqual(props["order"]["maximum"], self.defines["PAGE_DEF_ORDER_MAX"])
        self.assertEqual(props["widgets"]["minItems"], 1)
        self.assertEqual(props["widgets"]["maxItems"], self.defines["PAGE_DEF_MAX_WIDGETS"])

    def test_grid_and_cell_limits(self):
        grid_max = self.defines["PAGE_DEF_GRID_MAX"]
        defs = self.schema["$defs"]
        for element in defs["grid"]["prefixItems"] + defs["cell"]["properties"]["size"]["prefixItems"]:
            self.assertEqual((element["minimum"], element["maximum"]), (1, grid_max))
        for element in defs["cell"]["properties"]["at"]["prefixItems"]:
            self.assertEqual((element["minimum"], element["maximum"]), (0, grid_max - 1))

    def test_string_and_decimals_limits(self):
        self.assertEqual(self.widget["topic"]["maxLength"], self.defines["PAGE_DEF_TOPIC_MAX"])
        self.assertEqual(self.widget["label"]["maxLength"], self.defines["PAGE_DEF_LABEL_MAX"])
        self.assertEqual(self.widget["unit"]["maxLength"], self.defines["PAGE_DEF_UNIT_MAX"])
        for name in ("topic", "label", "unit"):
            self.assertEqual(self.widget[name]["minLength"], 1)
        self.assertEqual(self.widget["decimals"]["minimum"], 0)
        self.assertEqual(self.widget["decimals"]["maximum"], self.defines["PAGE_DEF_DECIMALS_MAX"])

    def test_base_path_limits(self):
        command = self.defines["PAGE_DEF_COMMAND_BASE_MAX"]
        selectable = self.defines["PAGE_DEF_SELECTABLE_BASE_MAX"]
        self.assertEqual(kind_rule(self.schema, "command_button")["properties"]["topic"]["maxLength"], command)
        self.assertEqual(kind_rule(self.schema, "selectable")["properties"]["topic"]["maxLength"], selectable)
        self.assertEqual(kind_rule(self.schema, "button_group")["properties"]["topic"]["maxLength"], selectable)

    def test_kind_enum_matches_the_header(self):
        self.assertEqual(self.widget["type"]["enum"], header_kinds())
        rules = [r["if"]["properties"]["type"]["const"] for r in self.schema["$defs"]["widget"]["allOf"]]
        self.assertEqual(rules, header_kinds())

    def test_kinds_without_a_topic_forbid_it(self):
        self.assertIs(kind_rule(self.schema, "can_status")["properties"]["topic"], False)
        self.assertNotIn("topic", kind_rule(self.schema, "can_status")["required"])


if __name__ == "__main__":
    unittest.main()
