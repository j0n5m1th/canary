#!/usr/bin/env python3
"""Generates src/pages/page_registry.cpp (the built-in page table) from src/pages/builtin/*.json.

The built-in pages are authored as JSON, one file per page, in the same shape as a custom page
(docs/nt4-api.md "Custom pages": a `landscape` and a `portrait` layout, widgets with `type`, `label`,
`at` and `size`) plus what only firmware pages can say:

  - `comment`: why the page is the way it is; emitted as a comment above the page's tables.
  - `hidden`: not a swipe target (diagnostics, SafeAreaCalib, Connecting).
  - widget kinds a robot cannot publish: `local_text` (+ `source`, a value provider function),
    `controlword_bool` (+ `topic` and `field`, a wpilib/control_word.h accessor), `can_status`
    (+ `source`), `auto_selectable`, `alert_count`, `alerts_list`, `chassis_velocities`,
    `swerve_chassis`, `bandwidth_view`, `field_map`, `connection_splash`,
    `safe_area_calibration`.
  - `topic_const`: a topic named by a header's #define instead of a literal.
  - `wrap` / `compact` for `local_text`.

src/pages/builtin/pages.json lists the pages in table order. The output is committed; the table is
`const` data in flash (no runtime parse, no SRAM). `--check` regenerates it in memory and fails if
the committed file differs (tests/scripts/test_builtin_pages.py runs that). The golden images are the
pixel gate: a change in them after editing a page's JSON is intended or a bug in the JSON, never a
reason to hand-edit the generated file.
"""

import argparse
import json
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
PAGES_DIR = REPO_ROOT / "src" / "pages" / "builtin"
OUTPUT = REPO_ROOT / "src" / "pages" / "page_registry.cpp"
SRC = REPO_ROOT / "src"

PAGE_MAX_WIDGETS = 9
GRID_MAX = 8

# JSON kind -> WidgetType, and which members each takes (besides type, label, landscape, portrait).
KINDS = {
    "boolean": ("kNT4BooleanBox", {"topic", "topic_const", "source"}),
    "pose2d": ("kNT4Pose2d", {"topic", "topic_const"}),
    "chassis_velocities": ("kNT4ChassisVelocities", {"topic", "topic_const"}),
    "swerve_chassis": ("kNT4SwerveChassis", {"topic", "topic_const"}),
    "controlword_bool": ("kNT4ControlWordBoolBox", {"topic", "topic_const", "field"}),
    "voltage_view": ("kNT4VoltageView", {"topic", "topic_const", "source"}),
    "bandwidth_view": ("kNT4BandwidthView", {"topic", "topic_const", "source"}),
    "field_map": ("kNT4Field", {"topic", "topic_const"}),
    "local_text": ("kLocalKeyValue", {"source", "wrap", "compact"}),
    "can_status": ("kLocalCanStatus", {"source"}),
    "channel_status": ("kLocalChannelStatus", {"source"}),
    "auto_selectable": ("kNT4AutoSelectable", set()),
    "alert_count": ("kAlertCount", set()),
    "alerts_list": ("kAlertsList", set()),
    "safe_area_calibration": ("kSafeAreaCalibration", set()),
    "connection_splash": ("kConnectionSplash", set()),
}
REQUIRED = {
    "boolean": {"topic|topic_const|source"},
    "pose2d": {"topic|topic_const"},
    "chassis_velocities": {"topic|topic_const"},
    "swerve_chassis": {"topic|topic_const"},
    "controlword_bool": {"topic|topic_const", "field"},
    "voltage_view": {"topic|topic_const|source"},
    "bandwidth_view": {"topic|topic_const|source"},
    "field_map": {"topic|topic_const"},
    "local_text": {"source"},
    "can_status": {"source"},
    "channel_status": {"source"},
}
HEADERS = [
    "diagnostics/diagnostics.h",
    "radio/radio_client.h",
    "systemcore_diag/systemcore_diag_client.h",
    "systemcore_status/hwmon_client.h",
    "systemcore_status/wifi_ap_client.h",
    "wpilib/control_word.h",
]
PAGE_KEYS = {"page", "key", "comment", "hidden", "landscape", "portrait", "widgets"}
WIDGET_KEYS = {"type", "label", "landscape", "portrait"} | {k for _, (_, extra) in KINDS.items() for k in extra}


class Problem(Exception):
    pass


def header_names():
    """Function names and #define names the pages may refer to, from the headers they come from."""
    text = "\n".join((SRC / h).read_text(encoding="utf-8") for h in HEADERS)
    functions = set(re.findall(r"\b(\w+)\s*\(", text))
    defines = set(re.findall(r"^\s*#define\s+(\w+)", text, re.M))
    return functions, defines


def ident(key):
    return re.sub(r"[^0-9A-Za-z]", "", key[:1].upper() + key[1:])


def c_string(text):
    return json.dumps(text, ensure_ascii=True)


def cell(path, c, grid):
    if not isinstance(c, dict) or set(c) != {"at", "size"}:
        raise Problem(f'{path}: expected {{"at": [c, r], "size": [w, h]}}')
    (col, row), (w, h) = c["at"], c["size"]
    if min(col, row) < 0 or min(w, h) < 1 or col + w > grid[0] or row + h > grid[1]:
        raise Problem(f"{path}: cell at {c['at']} size {c['size']} is outside the {grid[0]}x{grid[1]} grid")
    return col, row, w, h


def overlap(a, b):
    return a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] < b[1] + b[3] and b[1] < a[1] + a[3]


def load_page(path, key, functions, defines):
    doc = json.loads(path.read_text(encoding="utf-8"))
    name = path.name
    unknown = set(doc) - PAGE_KEYS
    if unknown:
        raise Problem(f"{name}: unknown member(s) {sorted(unknown)}")
    if doc.get("key") != key:
        raise Problem(f"{name}: key {doc.get('key')!r} must be {key!r}")
    grid = doc["landscape"]["grid"]
    portrait = doc["portrait"]
    pgrid = None if portrait == "same" else portrait["grid"]
    for g in [grid] + ([pgrid] if pgrid else []):
        if not (1 <= g[0] <= GRID_MAX and 1 <= g[1] <= GRID_MAX):
            raise Problem(f"{name}: grid {g} outside 1..{GRID_MAX}")
    widgets = doc["widgets"]
    if not 1 <= len(widgets) <= PAGE_MAX_WIDGETS:
        raise Problem(f"{name}: {len(widgets)} widgets, 1..{PAGE_MAX_WIDGETS} allowed")
    out = []
    lcells, pcells = [], []
    for i, w in enumerate(widgets):
        path_ = f"{name}: widgets[{i}]"
        kind = w.get("type")
        if kind not in KINDS:
            raise Problem(f"{path_}.type: unknown kind {kind!r}")
        allowed = {"type", "label", "landscape", "portrait"} | KINDS[kind][1]
        extra = set(w) - allowed
        if extra:
            raise Problem(f"{path_}: {sorted(extra)} not allowed for {kind}")
        for req in REQUIRED.get(kind, ()):
            if not any(opt in w for opt in req.split("|")):
                raise Problem(f"{path_}: {req} required for {kind}")
        if "topic" in w and "topic_const" in w:
            raise Problem(f"{path_}: topic and topic_const are exclusive")
        if "topic_const" in w and w["topic_const"] not in defines:
            raise Problem(f"{path_}.topic_const: {w['topic_const']} is not #defined in {HEADERS}")
        for member in ("source", "field"):
            if member in w and w[member] not in functions:
                raise Problem(f"{path_}.{member}: {w[member]} is not declared in {HEADERS}")
        lcells.append(cell(f"{path_}.landscape", w["landscape"], grid))
        if pgrid:
            if "portrait" not in w:
                raise Problem(f"{path_}: portrait cell required (the page has a portrait grid)")
            pcells.append(cell(f"{path_}.portrait", w["portrait"], pgrid))
        elif "portrait" in w:
            raise Problem(f'{path_}: portrait cell on a page whose portrait is "same"')
        out.append(w)
    for cells, label in ((lcells, "landscape"), (pcells, "portrait")):
        for i in range(len(cells)):
            for j in range(i + 1, len(cells)):
                if overlap(cells[i], cells[j]):
                    raise Problem(f"{name}: widgets[{i}] and widgets[{j}] overlap in {label}")
    return {
        "key": key,
        "comment": doc.get("comment", ""),
        "hidden": bool(doc.get("hidden", False)),
        "grid": grid,
        "pgrid": pgrid,
        "widgets": out,
        "lcells": lcells,
        "pcells": pcells,
    }


def widget_initializer(w, lcell):
    wtype, _ = KINDS[w["type"]]
    topic = c_string(w["topic"]) if "topic" in w else w.get("topic_const", "nullptr")
    label = c_string(w["label"]) if "label" in w else "nullptr"
    head = f"{topic}, {label}, WidgetType::{wtype}, {lcell[0]}, {lcell[1]}, {lcell[2]}, {lcell[3]}"
    tail = [
        ("nullptr", w.get("source") if w["type"] == "local_text" else None),  # provider
        ("nullptr", w.get("field")),  # control_word_field
        ("0.0", None),  # min_value
        ("100.0", None),  # max_value
        ("nullptr", w.get("source") if w["type"] == "can_status" else None),  # can_status_provider
        ("false", "true" if w.get("wrap") else None),  # wrap_value
        ("false", "true" if w.get("compact") else None),  # compact_text
        ("-1", None),  # decimals
        ("false", None),  # invert
        ("nullptr", None),  # unit
        ("nullptr", w.get("source") if w["type"] in ("voltage_view", "bandwidth_view") else None),  # double_provider
        ("nullptr", w.get("source") if w["type"] == "boolean" else None),  # bool_provider
        ("nullptr", None),  # live_text
        ("nullptr", w.get("source") if w["type"] == "channel_status" else None),  # channel_status_provider
    ]
    comments = [
        None,
        None,
        None,
        None,
        None,
        "/*wrap_value=*/",
        "/*compact_text=*/",
        None,
        None,
        None,
        "/*double_provider=*/",
        "/*bool_provider=*/",
        None,
        "/*channel_status_provider=*/",
    ]
    last = max((i for i, (_, v) in enumerate(tail) if v is not None), default=-1)
    parts = []
    for i in range(last + 1):
        default, value = tail[i]
        text = value if value is not None else default
        parts.append((comments[i] or "") + text)
    return "{" + ", ".join([head] + parts) + "}"


def comment_block(text, indent=""):
    return "".join(f"{indent}// {line}".rstrip() + "\n" for line in text.split("\n")) if text else ""


def render(pages):
    out = [
        "// GENERATED by scripts/gen-builtin-pages.py from src/pages/builtin/*.json: do not edit by hand.\n",
        "// Edit the page's JSON and run `python scripts/gen-builtin-pages.py`; the golden images are the\n",
        "// pixel gate for any change (python scripts/golden-images.py check).\n",
        "// clang-format off\n\n",
        '#include "pages/page_registry.h"\n\n',
        '#include "diagnostics/diagnostics.h"\n',
        '#include "radio/radio_client.h"\n',
        '#include "systemcore_diag/systemcore_diag_client.h"\n',
        '#include "systemcore_status/hwmon_client.h"\n',
        '#include "systemcore_status/wifi_ap_client.h"\n',
        '#include "wpilib/control_word.h"\n\n',
        "namespace {\n\n",
    ]
    for p in pages:
        n = ident(p["key"])
        out.append(comment_block(p["comment"]))
        out.append(f"const WidgetDescriptor k{n}Widgets[] = {{\n")
        for w, c in zip(p["widgets"], p["lcells"]):
            out.append("    " + widget_initializer(w, c) + ",\n")
        out.append("};\n\n")
        if p["pgrid"]:
            out.append(f"const GridCell k{n}PortraitCells[] = {{\n")
            for c in p["pcells"]:
                out.append("    {%d, %d, %d, %d},\n" % c)
            out.append("};\n")
            out.append(
                f"static_assert(sizeof(k{n}PortraitCells) / sizeof(k{n}PortraitCells[0]) ==\n"
                f"                  sizeof(k{n}Widgets) / sizeof(k{n}Widgets[0]),\n"
                f'              "one portrait cell per {p["key"]} widget");\n\n'
            )
    out.append("}  // namespace\n\n")
    out.append("const PageDescriptor kBuiltinPages[] = {\n")
    for p in pages:
        n = ident(p["key"])
        row = f"    {{{c_string(p['key'])}, {p['grid'][0]}, {p['grid'][1]}, k{n}Widgets, {len(p['widgets'])}"
        if p["pgrid"]:
            row += f", {p['pgrid'][0]}, {p['pgrid'][1]}, k{n}PortraitCells"
            row += ", /*hidden=*/true" if p["hidden"] else ""
        elif p["hidden"]:
            row += ", 0, 0, nullptr, /*hidden=*/true"
        out.append(row + "},\n")
    out.append("};\n\n")
    out.append("const size_t kBuiltinPageCount = sizeof(kBuiltinPages) / sizeof(kBuiltinPages[0]);\n")
    return "".join(out)


def generate():
    manifest = json.loads((PAGES_DIR / "pages.json").read_text(encoding="utf-8"))["pages"]
    if len(set(manifest)) != len(manifest):
        raise Problem("pages.json lists a key twice")
    on_disk = {p.stem for p in PAGES_DIR.glob("*.json")} - {"pages"}
    if on_disk != set(manifest):
        raise Problem(f"pages.json and the files differ: {sorted(on_disk ^ set(manifest))}")
    functions, defines = header_names()
    pages = [load_page(PAGES_DIR / f"{key}.json", key, functions, defines) for key in manifest]
    return render(pages)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--check", action="store_true", help="fail if the committed output is out of date")
    args = parser.parse_args()
    try:
        text = generate()
    except (Problem, KeyError, ValueError) as error:
        print(f"gen-builtin-pages: {error}", file=sys.stderr)
        return 1
    current = OUTPUT.read_text(encoding="utf-8") if OUTPUT.exists() else ""
    if current == text:
        return 0
    if args.check:
        print("src/pages/page_registry.cpp is out of date: run python scripts/gen-builtin-pages.py", file=sys.stderr)
        return 1
    OUTPUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {OUTPUT.relative_to(REPO_ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
