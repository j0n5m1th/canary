#!/usr/bin/env python3
"""Validates and publishes Canary custom pages (NT4 API version 2) to a live NT4 server.

A custom page is ONE NT4 string topic, /Canary/Pages/<key>, whose value is a strict JSON document
(page schema version 1: docs/nt4-api.md "Custom pages", docs/nt4-pages.schema.json). This script takes page
files, checks them against exactly the rules the board applies, publishes them, and reports what
each board says about each one (/Canary/Devices/<ID>/Status/Pages).

With several boards on one robot, a page published to /Canary/Pages/<key> goes to all of them.
--device ID publishes to /Canary/Devices/<ID>/Pages/<key> instead, for that board alone (and
--activate, --remove and --status then act on it too). The ID is on the board's diagnostics page.

Each FILE is a page document; its key is the file's stem (drive.json -> /Canary/Pages/drive), or
--key when there is exactly one FILE. A page is only published when it is valid: the key rules, the
8000-byte limit, docs/nt4-pages.schema.json (JSON Schema, Draft 2020-12) and the cross-field rules only
the board checks (cells inside their grid, no overlap within a layout, min < max, string limits in
UTF-8 bytes, duplicate member names). Problems print one per line as `<file>: <path>: <reason>`,
the same shape as the board's own status text. `--check` validates and stops there (no network).

A page topic only exists while its publisher is connected, so after publishing the script holds
the connection open (Ctrl-C to stop; --hold SECONDS for a fixed time) and the page disappears when
it exits. With --retained the topic is published with the NT4 property {"retained": true}, so the
server keeps the page after the script exits (and across reconnects); a retained page stays until
it is removed with --remove KEY, which publishes "" (an empty value removes a page from the board).

Examples:
  python scripts/publish-page.py --check examples/pages/*.json
  python scripts/publish-page.py --host 127.0.0.1 examples/pages/DriveTelemetry.json --activate
  python scripts/publish-page.py --host 127.0.0.1 --device 3FA9C2 intake.json --activate
  python scripts/publish-page.py --host 127.0.0.1 --watch my_page.json
  python scripts/publish-page.py --host 127.0.0.1 --status
  python scripts/publish-page.py --host 127.0.0.1 --remove drive
"""

import argparse
import json
import math
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from canary_devices import DEVICES_PREFIX, device_topic, find_devices, parse_device_id

try:
    from jsonschema import Draft202012Validator
except ImportError:  # reported by main(); the module stays importable
    Draft202012Validator = None

REPO_ROOT = Path(__file__).resolve().parent.parent
SCHEMA_PATH = REPO_ROOT / "docs/nt4-pages.schema.json"
HEADER_PATH = REPO_ROOT / "src" / "pages" / "page_def_json.h"

DEFAULT_PORT = 5810
PAGES_PREFIX = "/Canary/Pages/"
ACTIVE_PAGE_TOPIC = "/Canary/ActivePage"

# Every key in src/pages/page_registry.cpp's kBuiltinPages (the board refuses a custom page under
# any of them).
BUILTIN_KEYS = {
    "diagnostics",
    "Pre-Match",
    "FMS",
    "Swerve",
    "Field",
    "Alerts",
    "Radio",
    "Overview",
    "System",
    "SafeAreaCalib",
    "Connecting",
}
BOM = b"\xef\xbb\xbf"

# Widget kinds in the header's order, which fields each requires / may add (page_def_json.c).
KINDS = [
    "boolean",
    "numeric",
    "string",
    "pose2d",
    "voltage_view",
    "number_bar",
    "radial_gauge",
    "match_time",
    "color_view",
    "command_button",
    "selectable",
    "button_group",
    "toggle_switch",
    "number_slider",
    "can_status",
    "canivore",
    "battery",
    "eth0_ip",
    "wifi_ip",
    "team_number",
    "radio_ssid",
    "code_running",
    "ds_connected",
    "fms_connected",
    "alert_count",
    "usb_ok",
    "rsl_ok",
    "io_ok",
    "i2c_ok",
    "display_ok",
    "imu_ok",
    "io_status",
    "usb_status",
    "i2c_status",
    "brownout_ok",
    "io_link_ok",
    "code_ready",
    "watchdog_active",
    "rail_3v3",
    "io_rate",
    "console_line",
    "console_error",
    "crash_info",
    "fault_counts",
    "imu_attitude",
    "imu_motion",
    "net_wlan0",
    "net_eth0",
    "can_fps",
    "robot_info",
    "mc_banks",
]
# Presets: a value the board reads from its own sources, so no topic, and the label is optional.
PRESET_KINDS = {
    "battery",
    "eth0_ip",
    "wifi_ip",
    "team_number",
    "radio_ssid",
    "code_running",
    "ds_connected",
    "fms_connected",
    "alert_count",
    "usb_ok",
    "rsl_ok",
    "io_ok",
    "i2c_ok",
    "display_ok",
    "imu_ok",
    "io_status",
    "usb_status",
    "i2c_status",
    "brownout_ok",
    "io_link_ok",
    "code_ready",
    "watchdog_active",
    "rail_3v3",
    "io_rate",
    "console_line",
    "console_error",
    "crash_info",
    "fault_counts",
    "imu_attitude",
    "imu_motion",
    "net_wlan0",
    "net_eth0",
    "can_fps",
    "robot_info",
    "mc_banks",
}
BUILTIN_ONLY_KINDS = {
    "local_text",
    "controlword_bool",
    "double_key_value",
    "auto_selectable",
    "alerts_list",
    "chassis_velocities",
    "swerve_chassis",
    "field_map",
    "bandwidth_view",
    "connection_splash",
    "safe_area_calibration",
    "camera_stream",
}
_TL = {"topic", "label"}
_RANGE = _TL | {"min", "max", "decimals"}
REQUIRED = {k: _TL for k in KINDS}
REQUIRED.update(
    {
        "numeric": _TL | {"decimals"},
        "number_bar": _RANGE,
        "radial_gauge": _RANGE,
        "number_slider": _RANGE,
        "can_status": {"label"},
        "canivore": {"label"},
    }
)
REQUIRED.update({k: set() for k in PRESET_KINDS})
OPTIONAL = {k: set() for k in KINDS}
OPTIONAL.update({k: {"label"} for k in PRESET_KINDS})
OPTIONAL.update(
    {
        "boolean": {"invert"},
        "numeric": {"unit"},
        "number_bar": {"unit"},
        "radial_gauge": {"unit"},
        "number_slider": {"unit"},
    }
)
FIELD_ORDER = ["topic", "label", "min", "max", "decimals", "unit", "invert"]
RANGE_KINDS = {"number_bar", "radial_gauge", "number_slider"}
WIDGET_KEYS = {"type", "topic", "label", "min", "max", "decimals", "unit", "invert", "landscape", "portrait"}
ROOT_KEYS = {"version", "order", "hidden", "landscape", "portrait", "widgets"}


def load_limits():
    """The numeric limits, read from the firmware's own header so they cannot drift."""
    values = {}
    text = HEADER_PATH.read_text(encoding="utf-8")
    for name, expr in re.findall(r"^#define\s+(PAGE_DEF_\w+)\s+([^/\n]+?)\s*(?://.*)?$", text, re.MULTILINE):
        for known, value in values.items():
            expr = re.sub(rf"\b{known}\b", str(value), expr)
        if re.fullmatch(r"[\d\s()+\-*]+", expr):
            values[name] = eval(expr, {"__builtins__": {}})  # noqa: S307 (digits, + - * and parentheses only)
    return values


LIMITS = load_limits()
MAX_BYTES = LIMITS["PAGE_DEF_MAX_BYTES"]
MAX_WIDGETS = LIMITS["PAGE_DEF_MAX_WIDGETS"]
GRID_MAX = LIMITS["PAGE_DEF_GRID_MAX"]
KEY_MAX = LIMITS["PAGE_DEF_KEY_MAX"]
TOPIC_MAX = LIMITS["PAGE_DEF_TOPIC_MAX"]
LABEL_MAX = LIMITS["PAGE_DEF_LABEL_MAX"]
UNIT_MAX = LIMITS["PAGE_DEF_UNIT_MAX"]
DECIMALS_MAX = LIMITS["PAGE_DEF_DECIMALS_MAX"]
ORDER_MIN = LIMITS["PAGE_DEF_ORDER_MIN"]
ORDER_MAX = LIMITS["PAGE_DEF_ORDER_MAX"]
VERSION = LIMITS["PAGE_DEF_VERSION"]
COMMAND_BASE_MAX = LIMITS["PAGE_DEF_COMMAND_BASE_MAX"]
SELECTABLE_BASE_MAX = LIMITS["PAGE_DEF_SELECTABLE_BASE_MAX"]
CAMERA_PREFIX = "Cam:"


# --- keys ---------------------------------------------------------------------------------


def check_key(key):
    """Problems with a page key (the topic's last segment), as a list of reasons."""
    try:
        raw = key.encode("utf-8")
    except UnicodeEncodeError:
        return ["invalid UTF-8"]
    if not raw:
        return ["empty, at least 1 byte"]
    if len(raw) > KEY_MAX:
        return [f"{len(raw)} bytes, at most {KEY_MAX}"]
    for ch in key:
        if ch == "/":
            return ["contains '/'"]
        if ch == '"':
            return ["contains '\"'"]
        if ch == "\\":
            return ["contains '\\'"]
        if ord(ch) < 0x20 or ord(ch) == 0x7F:
            return ["contains a control character"]
    if key.startswith(CAMERA_PREFIX):
        return ['starts with "Cam:", which is reserved for cameras']
    if key in BUILTIN_KEYS:
        return [f'"{key}" is the key of a built-in page']
    return []


# --- the document -------------------------------------------------------------------------


class _Members(dict):
    """A JSON object that remembers member names that occurred more than once."""

    def __init__(self, pairs):
        super().__init__()
        self.duplicates = []
        for name, value in pairs:
            if name in self:
                self.duplicates.append(name)
            self[name] = value


def _refuse_constant(token):
    raise ValueError(f"{token} is not JSON")


def _join(path, name):
    return f"{path}.{name}" if path else name


def _bad_strings(value, path=""):
    """Path of the first string a page may not contain (a lone surrogate, U+0000), or None."""
    if isinstance(value, str):
        if "\x00" in value or any(0xD800 <= ord(c) <= 0xDFFF for c in value):
            return path or "(root)"
    elif isinstance(value, dict):
        for name, item in value.items():
            found = _bad_strings(name, _join(path, name)) or _bad_strings(item, _join(path, name))
            if found:
                return found
    elif isinstance(value, list):
        for i, item in enumerate(value):
            found = _bad_strings(item, f"{path}[{i}]")
            if found:
                return found
    return None


def _utf8_len(text):
    return len(text.encode("utf-8", "surrogatepass"))


def _is_int(v):
    return isinstance(v, int) and not isinstance(v, bool)


def _is_number(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _finite(v):
    try:
        return math.isfinite(float(v))
    except OverflowError:
        return False


class _Checker:
    def __init__(self):
        self.problems = []  # (path, reason)

    def add(self, path, reason):
        self.problems.append((path or "(root)", reason))

    def members(self, path, obj, allowed):
        """The member-level rules of one object: duplicates and unknown names."""
        for name in obj.duplicates:
            self.add(_join(path, name), "duplicate key")
        for name in obj:
            if name not in allowed:
                self.add(_join(path, name), "unknown key")

    def integer(self, path, v, lo, hi):
        if not _is_number(v):
            self.add(path, "expected an integer")
        elif not _is_int(v):
            self.add(path, "must be an integer, not a fraction or exponent")
        elif not lo <= v <= hi:
            self.add(path, f"{v} is out of range {lo}..{hi}")
        else:
            return True
        return False

    def pair(self, path, v, lo, hi):
        """[a, b] of two integers in lo..hi; the pair, or None."""
        if not isinstance(v, list):
            self.add(path, "expected an array of 2 integers")
            return None
        if len(v) != 2:
            self.add(path, f"{len(v)} elements, expected 2")
            return None
        ok = [self.integer(f"{path}[{i}]", v[i], lo, hi) for i in range(2)]
        return (v[0], v[1]) if all(ok) else None

    def text(self, path, v, max_bytes):
        if not isinstance(v, str):
            self.add(path, "expected a string")
            return None
        n = _utf8_len(v)
        if n == 0:
            self.add(path, "empty, at least 1 byte")
        elif n > max_bytes:
            self.add(path, f"{n} bytes, at most {max_bytes}")
        else:
            return v
        return None

    def layout(self, path, v):
        """{"grid": [cols, rows]}; the grid, or None."""
        if not isinstance(v, dict):
            self.add(path, "expected an object")
            return None
        self.members(path, v, {"grid"})
        if "grid" not in v:
            self.add(_join(path, "grid"), "required")
            return None
        return self.pair(_join(path, "grid"), v["grid"], 1, GRID_MAX)

    def cell(self, path, v):
        """{"at": [c, r], "size": [w, h]}; (c, r, w, h) or None."""
        if not isinstance(v, dict):
            self.add(path, "expected an object")
            return None
        self.members(path, v, {"at", "size"})
        at = self.pair(_join(path, "at"), v["at"], 0, GRID_MAX - 1) if "at" in v else None
        size = self.pair(_join(path, "size"), v["size"], 1, GRID_MAX) if "size" in v else None
        for name in ("at", "size"):
            if name not in v:
                self.add(_join(path, name), "required")
        return (at[0], at[1], size[0], size[1]) if at and size else None

    def widget(self, path, w, same):
        """One widget; (kind, landscape cell, portrait cell) with None for the unparsed."""
        if not isinstance(w, dict):
            self.add(path, "expected an object")
            return None
        self.members(path, w, WIDGET_KEYS)
        kind = None
        if "type" not in w:
            self.add(_join(path, "type"), "required")
        elif not isinstance(w["type"], str):
            self.add(_join(path, "type"), "expected a string")
        elif w["type"] in KINDS:
            kind = w["type"]
        elif w["type"] in BUILTIN_ONLY_KINDS:
            self.add(_join(path, "type"), f'"{w["type"]}" is only for built-in pages')
        else:
            self.add(_join(path, "type"), f'unknown widget type "{w["type"]}"')

        for name, limit in (("topic", TOPIC_MAX), ("label", LABEL_MAX), ("unit", UNIT_MAX)):
            if name in w:
                value = self.text(_join(path, name), w[name], limit)
                if name == "topic" and value is not None:
                    for ch, what in (('"', "'\"'"), ("\\", "'\\'")):
                        if ch in value:
                            self.add(_join(path, name), f"contains {what}")
                    if any(ord(c) < 0x20 or ord(c) == 0x7F for c in value):
                        self.add(_join(path, name), "contains a control character")
        for name in ("min", "max"):
            if name in w and not _is_number(w[name]):
                self.add(_join(path, name), "expected a number")
        if "decimals" in w:
            self.integer(_join(path, "decimals"), w["decimals"], 0, DECIMALS_MAX)
        if "invert" in w and not isinstance(w["invert"], bool):
            self.add(_join(path, "invert"), "expected true or false")

        if kind:
            for name in FIELD_ORDER:
                if name not in w and name in REQUIRED[kind]:
                    self.add(_join(path, name), f"required for {kind}")
                elif name in w and name not in REQUIRED[kind] | OPTIONAL[kind]:
                    self.add(_join(path, name), f"not used by {kind}")
            topic = w.get("topic")
            if isinstance(topic, str) and topic:
                base_max = {"command_button": COMMAND_BASE_MAX, "selectable": SELECTABLE_BASE_MAX}.get(
                    kind, SELECTABLE_BASE_MAX if kind == "button_group" else TOPIC_MAX
                )
                n = _utf8_len(topic)
                if TOPIC_MAX >= n > base_max:
                    what = "command button" if kind == "command_button" else "selectable"
                    self.add(_join(path, "topic"), f"{n} bytes: a {what}'s base path is at most {base_max}")
            if kind in RANGE_KINDS and _is_number(w.get("min")) and _is_number(w.get("max")):
                if not _finite(w["min"]):
                    self.add(_join(path, "min"), "not a finite number")
                elif not _finite(w["max"]):
                    self.add(_join(path, "max"), "not a finite number")
                elif not float(w["min"]) < float(w["max"]):
                    self.add(_join(path, "max"), "min must be less than max")

        landscape = portrait = None
        if "landscape" not in w:
            self.add(_join(path, "landscape"), "required")
        else:
            landscape = self.cell(_join(path, "landscape"), w["landscape"])
        if "portrait" in w:
            if same:
                self.add(_join(path, "portrait"), 'not allowed with "portrait": "same"')
            else:
                portrait = self.cell(_join(path, "portrait"), w["portrait"])
        elif not same:
            self.add(_join(path, "portrait"), "required")
        if kind == "button_group":
            for name, cell in (("landscape", landscape), ("portrait", portrait)):
                if cell and cell[3] > 4:
                    self.add(_join(_join(path, name), "size"), f"{cell[3]} rows; a button group allows 1..4")
        return kind, landscape, portrait


def _overlap(a, b):
    return a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] < b[1] + b[3] and b[1] < a[1] + a[3]


def validate_document(doc):
    """Every problem in a parsed page document, as (path, reason) in firmware style."""
    chk = _Checker()
    if not isinstance(doc, dict):
        chk.add("", "expected an object")
        return chk.problems
    chk.members("", doc, ROOT_KEYS)

    if "version" in doc:
        v = doc["version"]
        if not _is_number(v):
            chk.add("version", "expected an integer")
        elif not _is_int(v):
            chk.add("version", "must be an integer, not a fraction or exponent")
        elif v != VERSION:
            chk.add("version", f"version {v}; this board reads version {VERSION}")
    if "order" in doc:
        chk.integer("order", doc["order"], ORDER_MIN, ORDER_MAX)
    if "hidden" in doc and not isinstance(doc["hidden"], bool):
        chk.add("hidden", "expected true or false")

    landscape_grid = portrait_grid = None
    if "landscape" in doc:
        landscape_grid = chk.layout("landscape", doc["landscape"])
    same = False
    if "portrait" in doc:
        p = doc["portrait"]
        if isinstance(p, str):
            if p == "same":
                same = True
            else:
                chk.add("portrait", 'only "same" is allowed')
        elif isinstance(p, dict):
            portrait_grid = chk.layout("portrait", p)
        else:
            chk.add("portrait", 'expected an object or "same"')

    cells = []
    if "widgets" in doc:
        widgets = doc["widgets"]
        if not isinstance(widgets, list):
            chk.add("widgets", "expected an array")
        else:
            if not widgets:
                chk.add("widgets", "no widgets, at least 1")
            elif len(widgets) > MAX_WIDGETS:
                chk.add("widgets", f"{len(widgets)} widgets, at most {MAX_WIDGETS}")
            for i, w in enumerate(widgets[:MAX_WIDGETS]):
                cells.append(chk.widget(f"widgets[{i}]", w, same))
    for name in ("version", "order", "landscape", "portrait", "widgets"):
        if name not in doc:
            chk.add(name, "required")

    if chk.problems:
        return chk.problems
    # Cross-field rules, only once everything else is well-formed (as the board does).
    layouts = [("landscape", landscape_grid, [c[1] for c in cells])]
    if not same:
        layouts.append(("portrait", portrait_grid, [c[2] for c in cells]))
    for name, grid, cs in layouts:
        for i, c in enumerate(cs):
            if c[0] + c[2] > grid[0]:
                chk.add(f"widgets[{i}].{name}", f"columns {c[0]}..{c[0] + c[2]} run past the {grid[0]}-column grid")
                return chk.problems
            if c[1] + c[3] > grid[1]:
                chk.add(f"widgets[{i}].{name}", f"rows {c[1]}..{c[1] + c[3]} run past the {grid[1]}-row grid")
                return chk.problems
    for name, _, cs in layouts:
        for j in range(1, len(cs)):
            for i in range(j):
                if _overlap(cs[i], cs[j]):
                    chk.add(f"widgets[{j}].{name}", f"overlaps widgets[{i}]")
                    return chk.problems
    return chk.problems


def _schema_path(error):
    path = ""
    for part in error.absolute_path:
        path = f"{path}[{part}]" if isinstance(part, int) else _join(path, part)
    return path or "(root)"


def check_page_bytes(data):
    """All problems with one page document's bytes, as a list of (path, reason)."""
    if len(data) > MAX_BYTES:
        return [("(root)", f"{len(data)} bytes, at most {MAX_BYTES}")]
    if data.startswith(BOM):
        data = data[3:]
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        return [("(root)", "invalid UTF-8")]
    try:
        doc = json.loads(text, object_pairs_hook=_Members, parse_constant=_refuse_constant)
    except json.JSONDecodeError as error:
        return [("(root)", f"not well-formed JSON: {error.msg} (line {error.lineno}, column {error.colno})")]
    except (ValueError, RecursionError) as error:
        return [("(root)", f"not well-formed JSON: {error}")]
    bad = _bad_strings(doc)
    if bad:
        return [(bad, "a string holds a lone surrogate or U+0000")]
    problems = validate_document(doc)
    if problems:
        return problems
    # The rules above mirror the firmware; the schema is the published contract, so a document
    # it rejects that they accept means one of the two has drifted: report it, never publish.
    if Draft202012Validator is not None:
        schema = json.loads(SCHEMA_PATH.read_text(encoding="utf-8"))
        errors = sorted(Draft202012Validator(schema).iter_errors(doc), key=lambda e: list(map(str, e.absolute_path)))
        return [(_schema_path(e), "schema: " + e.message) for e in errors[:5]]
    return []


def check_file(path, key):
    """Lines `<file>: <path>: <reason>` for every problem with a page file (key included)."""
    name = str(path)
    lines = [f"{name}: (key): {reason}" for reason in check_key(key)]
    try:
        data = Path(path).read_bytes()
    except OSError as error:
        return lines + [f"{name}: (root): cannot read: {error.strerror or error}"]
    return lines + [f"{name}: {p}: {reason}" for p, reason in check_page_bytes(data)]


# --- NT4 ----------------------------------------------------------------------------------


def _load_ntcore():
    from ntcore_import import require_ntcore

    return require_ntcore()


def pages_for(raw, device_only):
    """The `pages` map of one board's Status/Pages text, keyed by page key: its own pages
    (published as "device/<key>") if `device_only`, else the common ones."""
    try:
        pages = json.loads(raw).get("pages", {})
    except (ValueError, AttributeError):
        return {}
    if device_only:
        return {k[len("device/") :]: v for k, v in pages.items() if k.startswith("device/")}
    return {k: v for k, v in pages.items() if "/" not in k}


class Server:
    """The NT4 server, and the boards reporting to it (all of them, or the one --device names)."""

    def __init__(self, args):
        ntcore = _load_ntcore()
        self.inst = ntcore.NetworkTableInstance.getDefault()
        self.inst.setServer(args.host, args.port)
        self.inst.startClient4(args.identity)
        deadline = time.time() + args.connect_timeout
        while time.time() < deadline and not self.inst.isConnected():
            time.sleep(0.05)
        if not self.inst.isConnected():
            self.inst.stopClient()
            print(
                f"ERROR: cannot connect to the NT4 server at {args.host}:{args.port} within "
                f"{args.connect_timeout}s (is the board plugged in and its NT4 server running?)",
                file=sys.stderr,
            )
            raise SystemExit(1)
        self.device = args.device
        self.ntcore = ntcore
        found = find_devices(ntcore, self.inst)
        if self.device:
            if self.device not in found:
                print(f"WARNING: no board {self.device} is reporting (found: {', '.join(found) or 'none'})")
            self.devices = [self.device]
        else:
            self.devices = found
            if not found:
                print(f"WARNING: no board is reporting (no {DEVICES_PREFIX}<ID>/Status/ topics)")
        self.status_subs = {}
        self.watch_status()
        self.publishers = {}

    def close(self):
        self.inst.stopClient()

    def watch_status(self):
        for device in self.devices:
            if device not in self.status_subs:
                topic = self.inst.getStringTopic(device_topic(device, "Status/Pages"))
                self.status_subs[device] = topic.subscribe("")

    def refresh(self):
        """Looks for the boards again: one may have connected, or been replaced, since the start."""
        if self.device:
            return
        found = find_devices(self.ntcore, self.inst)
        if found:
            self.devices = found
            self.status_subs = {d: s for d, s in self.status_subs.items() if d in found}
            self.watch_status()

    def topic(self, leaf):
        """/Canary/<leaf>, or the --device board's own."""
        return device_topic(self.device, leaf) if self.device else f"/Canary/{leaf}"

    def status(self):
        """{device: (pages map, the raw text it came from)}."""
        result = {}
        for device, sub in self.status_subs.items():
            raw = sub.get()
            result[device] = (pages_for(raw, self.device is not None), raw)
        return result

    def publish(self, key, text, retained=False):
        pub = self.publishers.get(key)
        if pub is None:
            topic = self.inst.getStringTopic(self.topic("Pages/" + key))
            pub = topic.publishEx("string", '{"retained": true}') if retained else topic.publish()
            self.publishers[key] = pub
        pub.set(text)
        self.inst.flush()

    def wait_status(self, keys, before, timeout, removed=False):
        """Waits for every board to report on each key; {(device, key): status text or None}."""
        wanted = [(device, key) for device in self.devices for key in keys]
        deadline = time.time() + timeout
        result = {}
        while time.time() < deadline and len(result) < len(wanted):
            now = self.status()
            for device, key in wanted:
                pages, raw = now[device]
                if removed:
                    if key not in pages:
                        result[device, key] = "removed"
                elif key in pages and (raw != before[device][1] or pages[key] != before[device][0].get(key)):
                    result[device, key] = pages[key]
            if len(result) < len(wanted):
                time.sleep(0.1)
        now = self.status()
        for device, key in wanted:
            if (device, key) not in result:
                result[device, key] = None if removed else now[device][0].get(key)
        return result

    def name(self, device, key):
        return f"{key} [{device}]" if len(self.devices) > 1 else key

    def report(self, keys, before, timeout=5.0):
        """Prints what every board says about each key; True if all are "ok"."""
        before_refresh = set(self.devices)
        self.refresh()
        for device in set(self.devices) - before_refresh:
            before[device] = ({}, "")
        if not self.devices:
            for key in keys:
                print(f"{key}: no status reported by any board", flush=True)
            return False
        ok = True
        for (device, key), status in self.wait_status(keys, before, timeout).items():
            print(f"{self.name(device, key)}: {status or 'no status reported by the board'}", flush=True)
            ok = ok and status == "ok"
        return ok

    def set_active(self, key):
        pub = self.inst.getStringTopic(self.topic("ActivePage")).publish()
        pub.set(key)
        self.inst.flush()
        self.publishers["\0active"] = pub

    def print_status(self, wait=3.0):
        self.refresh()
        if not self.devices:
            print("no board is connected")
        for device in self.devices:
            print(f"device {device}:")
            subs = {
                "Info": self.inst.getStringTopic(device_topic(device, "Status/Info")).subscribe(""),
                "PageKeys": self.inst.getStringArrayTopic(device_topic(device, "Status/PageKeys")).subscribe([]),
                "CurrentPage": self.inst.getStringTopic(device_topic(device, "Status/CurrentPage")).subscribe(""),
                "Pages": self.status_subs[device],
            }
            deadline = time.time() + wait
            while time.time() < deadline and not all(s.exists() for s in subs.values()):
                time.sleep(0.1)
            for name, sub in subs.items():
                if not sub.exists():
                    print(f"{name}: <not published>")
                    continue
                value = sub.get()
                if isinstance(value, str) and value[:1] in "{[":
                    try:
                        value = json.dumps(json.loads(value), indent=2, ensure_ascii=False)
                    except ValueError:
                        pass
                elif isinstance(value, list):
                    value = json.dumps(list(value), ensure_ascii=False)
                print(f"{name}: {value}")


# --- command line -------------------------------------------------------------------------


def parse_args(argv=None):
    parser = argparse.ArgumentParser(
        description="Validate and publish Canary custom pages (one JSON string topic per page).",
        epilog=__doc__.split("Each FILE", 1)[1].join(["Each FILE", ""]),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("files", nargs="*", metavar="FILE", help="page JSON files; the key is the file stem")
    parser.add_argument("--host", help="NT4 server address (the board's IP, a robot, or a simulation)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"NT4 port (default: {DEFAULT_PORT})")
    parser.add_argument("--key", help="page key to publish under instead of the file stem (exactly one FILE)")
    parser.add_argument(
        "--device",
        type=parse_device_id,
        metavar="ID",
        help="act on one board only (/Canary/Devices/ID/...), not on every board",
    )
    parser.add_argument("--activate", action="store_true", help="make the first page the active one (ActivePage)")
    parser.add_argument("--watch", action="store_true", help="while holding, republish a file when it changes")
    parser.add_argument(
        "--hold",
        type=float,
        metavar="SECONDS",
        help="seconds to stay connected after publishing (default: until Ctrl-C; a page that is not "
        "--retained disappears when the script exits)",
    )
    parser.add_argument(
        "--retained",
        action="store_true",
        help='publish with the NT4 property {"retained": true}: the server keeps the page after this script '
        "exits; remove it later with --remove KEY",
    )
    parser.add_argument("--check", action="store_true", help="validate only (no network) and exit 0/1")
    parser.add_argument("--status", action="store_true", help="print each board's Info, PageKeys, CurrentPage, Pages")
    parser.add_argument("--remove", nargs="+", metavar="KEY", default=[], help='remove pages (publishes "")')
    parser.add_argument("--identity", default="publish-page", help="NT4 client identity (default: publish-page)")
    parser.add_argument(
        "--connect-timeout",
        type=float,
        default=5.0,
        metavar="S",
        help="seconds to wait for the connection (default: 5)",
    )
    args = parser.parse_args(argv)
    if args.key is not None and len(args.files) != 1:
        parser.error("--key needs exactly one FILE")
    if not (args.files or args.status or args.remove):
        parser.error("nothing to do: give page FILEs, --status or --remove")
    if not args.check and not args.host:
        parser.error("--host is required (except with --check)")
    if args.watch and not args.files:
        parser.error("--watch needs FILEs")
    return args


def main(argv=None):
    args = parse_args(argv)
    if Draft202012Validator is None:
        print("ERROR: jsonschema is not installed. Run: pip install -r scripts/requirements.txt", file=sys.stderr)
        return 1

    pages = {}  # key -> Path, in publish order
    for name in args.files:
        path = Path(name)
        key = args.key if args.key is not None else path.stem
        if key in pages:
            print(f"ERROR: {path}: the key {key!r} is used by two files", file=sys.stderr)
            return 1
        pages[key] = path
    problems = []
    for key, path in pages.items():
        problems += check_file(path, key)
    for line in problems:
        print(line)
    if problems:
        return 1
    if args.check:
        return 0

    board = Server(args)
    ok = True
    try:
        if args.remove:
            before = board.status()
            for key in args.remove:
                board.publish(key, "")
            for (device, key), status in board.wait_status(args.remove, before, 4.0, removed=True).items():
                if status is None:
                    print(f"{board.name(device, key)}: still reported by the board", flush=True)
                    ok = False
                else:
                    print(f"{board.name(device, key)}: removed", flush=True)
            if not pages and not args.status:
                return 0 if ok else 1

        if pages:
            before = board.status()
            for key, path in pages.items():
                board.publish(key, path.read_text(encoding="utf-8-sig"), args.retained)
            ok = board.report(list(pages), before) and ok
            if args.activate:
                first = next(iter(pages))
                board.set_active(first)
                print(f"active page: {first}", flush=True)
        if args.status:
            board.print_status()
        if not pages:
            return 0 if ok else 1
        if not ok and args.hold is None and not args.watch:
            pass  # still hold: the board may be fixed by an edit, and Ctrl-C ends it

        mtimes = {key: path.stat().st_mtime_ns for key, path in pages.items()}
        end = None if args.hold is None else time.time() + max(args.hold, 0.0)
        if end is None:
            print("holding (Ctrl-C to unpublish and exit)", flush=True)
        while end is None or time.time() < end:
            time.sleep(0.25)
            if not args.watch:
                continue
            for key, path in pages.items():
                try:
                    mtime = path.stat().st_mtime_ns
                except OSError:
                    continue
                if mtime == mtimes[key]:
                    continue
                mtimes[key] = mtime
                lines = check_file(path, key)
                if lines:
                    print("\n".join(lines), flush=True)
                    continue
                before = board.status()
                board.publish(key, path.read_text(encoding="utf-8-sig"), args.retained)
                board.report([key], before)
    except KeyboardInterrupt:
        print()
    finally:
        board.close()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
