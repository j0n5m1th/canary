#!/usr/bin/env python3
"""Render docs/nt4-api.md's generated reference tables from docs/nt4-pages.schema.json.

The page field table, the widget field table and the per-kind table sit between marker pairs in
docs/nt4-api.md:

    <!-- schema:page-fields:begin -->  ...  <!-- schema:page-fields:end -->
    <!-- schema:widget-fields:begin --> ...  <!-- schema:widget-fields:end -->
    <!-- schema:kinds:begin -->         ...  <!-- schema:kinds:end -->

so the documentation cannot drift from the schema (the schema itself is checked against the
firmware's constants by tests/scripts/test_page_schema.py). The numeric limits quoted in the
tables come from src/pages/page_def_json.h.

    python scripts/gen-api-docs.py            rewrite the tables in place
    python scripts/gen-api-docs.py --check    exit 1 if docs/nt4-api.md is out of date (CI, the unit test)
"""

import argparse
import json
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
SCHEMA = REPO_ROOT / "docs/nt4-pages.schema.json"
HEADER = REPO_ROOT / "src" / "pages" / "page_def_json.h"
DOC = REPO_ROOT / "docs/nt4-api.md"

BLOCKS = ("page-fields", "widget-fields", "kinds")


def header_limits():
    """The plain numeric #defines of page_def_json.h (PAGE_DEF_* name -> int)."""
    limits = {}
    for name, value in re.findall(
        r"^#define\s+(PAGE_DEF_[A-Z_]+)\s+\(?(-?\d+)\)?", HEADER.read_text(encoding="utf-8"), re.M
    ):
        limits[name] = int(value)
    return limits


def cell(text):
    """Escape a string for a Markdown table cell."""
    return " ".join(text.split()).replace("|", "\\|")


def table(header, rows):
    lines = ["| " + " | ".join(header) + " |", "|" + "|".join("---" for _ in header) + "|"]
    lines += ["| " + " | ".join(row) + " |" for row in rows]
    return lines


def kind_rules(schema):
    """{kind: {"required": set, "forbidden": set, "topic_max": int|None, "rows_max": int|None, "text": str}}"""
    rules = {}
    for branch in schema["$defs"]["widget"]["allOf"]:
        kind = branch["if"]["properties"]["type"]["const"]
        then = branch["then"]
        props = then.get("properties", {})
        forbidden = {name for name, value in props.items() if value is False}
        topic = props.get("topic")
        rows_max = None
        size = props.get("landscape", {}).get("properties", {}).get("size", {}).get("prefixItems")
        if size:
            rows_max = size[1].get("maximum")
        description = branch.get("description", "")
        text = description.split(": ", 1)[1] if ": " in description else description
        rules[kind] = {
            "required": set(then.get("required", [])),
            "forbidden": forbidden,
            "topic_max": topic.get("maxLength") if isinstance(topic, dict) else None,
            "rows_max": rows_max,
            "text": text,
        }
    return rules


def page_fields(schema, limits):
    required = set(schema["required"])
    rows = []
    for name, spec in schema["properties"].items():
        rows.append([f"`{name}`", "yes" if name in required else "no", cell(spec.get("description", ""))])
    lines = table(["Field", "Required", "Rule"], rows)
    lines += [
        "",
        f"The key is the topic's last segment, never part of the document: 1-{limits['PAGE_DEF_KEY_MAX']} bytes, no `/`, no `\"`, `\\` or control character, not a built-in page key, "
        f"not starting with `Cam:`. The whole value is at most {limits['PAGE_DEF_MAX_BYTES']:,} bytes "
        f"(whitespace included), at most {limits['PAGE_DEF_MAX_WIDGETS']} widgets, grids at most "
        f"{limits['PAGE_DEF_GRID_MAX']}x{limits['PAGE_DEF_GRID_MAX']}, `order` "
        f"{limits['PAGE_DEF_ORDER_MIN']}..{limits['PAGE_DEF_ORDER_MAX']}.",
    ]
    return lines


def widget_fields(schema, limits):
    widget = schema["$defs"]["widget"]
    required = set(widget["required"])
    rows = []
    for name, spec in widget["properties"].items():
        if name in required:
            need = "yes"
        elif name == "portrait":
            need = 'yes, unless the page says `"portrait": "same"`'
        else:
            need = "by kind"
        rows.append([f"`{name}`", need, cell(spec.get("description", ""))])
    lines = table(["Field", "Required", "Rule"], rows)
    lines += [
        "",
        f"Byte limits: `topic` {limits['PAGE_DEF_TOPIC_MAX']}, `label` {limits['PAGE_DEF_LABEL_MAX']}, "
        f"`unit` {limits['PAGE_DEF_UNIT_MAX']}; `decimals` 0..{limits['PAGE_DEF_DECIMALS_MAX']}. "
        '"By kind" fields are required, optional or forbidden depending on `type`: see the table below.',
    ]
    return lines


def kinds(schema, limits):
    rules = kind_rules(schema)
    fields = ["topic", "label", "min", "max", "decimals", "unit", "invert"]

    def mark(rule, name):
        if name in rule["required"]:
            return "R"
        if name in rule["forbidden"]:
            return "-"
        return "O"

    rows = []
    for kind in schema["$defs"]["widget"]["properties"]["type"]["enum"]:
        rule = rules[kind]
        topic = mark(rule, "topic")
        if topic == "R" and rule["topic_max"]:
            topic = f"R (at most {rule['topic_max']} B)"
        rows.append(
            [f"`{kind}`"]
            + [topic if name == "topic" else mark(rule, name) for name in fields]
            + [f"1-8 x 1-{rule['rows_max'] or 8}"]
        )
    lines = table(["`type`"] + [f"`{name}`" for name in fields] + ["Span (cols x rows)"], rows)
    lines += [
        "",
        "R = required, O = optional (leaving it out means off or none), - = forbidden (present is an error). "
        "What each kind shows is described below.",
        "",
        "Every kind with `-` under `topic` and `O` under `label` is a preset (see Presets below): "
        "it takes no `topic`, because the board knows its data source, and its `label` is optional "
        "(the default is the kind's own name for it).",
    ]
    return lines


def render(schema):
    limits = header_limits()
    return {
        "page-fields": page_fields(schema, limits),
        "widget-fields": widget_fields(schema, limits),
        "kinds": kinds(schema, limits),
    }


def splice(text, blocks):
    for name, lines in blocks.items():
        begin, end = f"<!-- schema:{name}:begin -->", f"<!-- schema:{name}:end -->"
        if begin not in text or end not in text:
            raise SystemExit(f"docs/nt4-api.md has no {begin} ... {end} markers")
        head, rest = text.split(begin, 1)
        _, tail = rest.split(end, 1)
        text = head + begin + "\n" + "\n".join(lines) + "\n" + end + tail
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--check", action="store_true", help="exit 1 if docs/nt4-api.md is out of date")
    args = parser.parse_args()

    schema = json.loads(SCHEMA.read_text(encoding="utf-8"))
    with open(DOC, encoding="utf-8", newline="") as f:
        current = f.read()
    # Work in LF whatever the file has, then put its own line ending back.
    eol = "\r\n" if "\r\n" in current else "\n"
    updated = splice(current.replace("\r\n", "\n"), render(schema))
    if eol == "\r\n":
        updated = updated.replace("\n", "\r\n")

    if updated == current:
        return 0
    if args.check:
        print("docs/nt4-api.md is out of date: run python scripts/gen-api-docs.py", file=sys.stderr)
        return 1
    with open(DOC, "w", encoding="utf-8", newline="") as f:
        f.write(updated)
    print("updated docs/nt4-api.md")
    return 0


if __name__ == "__main__":
    sys.exit(main())
