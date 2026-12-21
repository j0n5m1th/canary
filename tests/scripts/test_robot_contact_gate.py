#!/usr/bin/env python3
"""Enforcement test: every connection to the Systemcore goes through the Robot-contact gate.

ADR 0007: while the Robot is enabled, or cannot be told apart from enabled, the Board starts nothing
new toward the Robot or the Systemcore. The gate is src/robot_contact/robot_contact.h
(may_contact_robot(), may_use_port_1740()). Enforcement is central where a choke point exists (the HTTP
poller) and one call to the module everywhere else, so a client that forgets the call would fail
open. This test scans src/ and fails when a file opens a connection (tcp_connect, udp_sendto,
http_get_start) and neither asks the gate nor is on the exempt list below. The check is per file: a
gate call anywhere in a file that opens a connection satisfies it, so it catches a client that
forgets the gate entirely, not one that gates only one of several openers in the same file.

It also checks that nothing under src/nt4/ includes robot_contact/: the NetworkTables client does
not know about the lock, so the Board's own NT4 values keep flowing while locked (DISP-021).

The exempt list is taken from the ADR: the connections that only carry traffic the protocol already
owes, which run locked or not. A new entry needs the same justification.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SRC_ROOT = REPO_ROOT / "src"

# The calls that open a connection (or send a datagram) to another host.
OPENER = re.compile(r"\b(?:tcp_connect|udp_sendto|http_get_start)\s*\(")
# The gate an initiating client asks before it starts one.
GATE = re.compile(r"\brobot_contact::(?:may_contact_robot|may_use_port_1740)\s*\(")

HTTP_POLLER = "src/network/http_poller.cpp"
HTTP_PRIMITIVE = "src/network/http_get.cpp"

# file -> why it may open a connection with no gate call of its own.
EXEMPT = {
    "src/nt4/networktables_ws.c": "the main NetworkTables connection (its subscribes, pongs, clock sync "
    "and the publish path): telemetry the protocol already owes",
    "src/systemcore_diag/systemcore_diag_client.cpp": "the Hub's own connection (its subscribes and time "
    "pings: telemetry the protocol already owes); the phone-home query next to it asks the gate, in "
    "systemcore_diag_phonehome.cpp",
    "src/camera/camera_stream.cpp": "the camera's MJPEG GETs: taking a stream already being sent asks "
    "nothing of an enabled Robot",
    "src/debug_log_udp.cpp": "the development debug log to a host, compiled out of release images; sends "
    "nothing to the Robot",
    HTTP_PRIMITIVE: "the HTTP primitive: reached only through HttpPoller, which holds the gate (checked below)",
}

# Files that must ask the module for the lock itself, beyond the openers: each is a piece of the
# policy that is not a connection (the touch drop, the widget write gate, the menu, the dev triggers).
MUST_ASK = (
    "src/input/robot_contact_touch.cpp",
    "src/nt4_widgets/nt4_tap_gate.h",
    "src/system_menu/system_menu.cpp",
    "src/bootsel/bootsel_trigger.cpp",
    "src/log_store/log_export.cpp",
    "src/log_store/log_triggers.cpp",
    "src/systemcore_diag/systemcore_diag_pkg_alert.cpp",
)
ANY_ASK = re.compile(r"\brobot_contact::(?:may_contact_robot|may_use_port_1740|locked)\s*\(")


# String and character literals match first and are kept, so "http://" is not taken for a comment.
_TOKENS = re.compile(r"\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'|/\*.*?\*/|//[^\n]*", re.S)


def strip_comments(text: str) -> str:
    return _TOKENS.sub(lambda m: m.group(0) if m.group(0)[0] in "\"'" else " ", text)


def sources(patterns=("*.c", "*.cpp", "*.h", "*.hpp")):
    for pattern in patterns:
        for path in SRC_ROOT.rglob(pattern):
            rel = str(path.relative_to(REPO_ROOT)).replace("\\", "/")
            yield rel, strip_comments(path.read_text(encoding="utf-8", errors="ignore"))


class RobotContactGateTest(unittest.TestCase):
    def test_every_connection_opener_asks_the_gate_or_is_exempt(self):
        offenders = []
        # Implementation files only: a header that declares http_get_start() opens nothing.
        for rel, text in sources(("*.c", "*.cpp")):
            if rel in EXEMPT or not OPENER.search(text):
                continue
            if not GATE.search(text):
                offenders.append(rel)
        self.assertEqual(
            offenders,
            [],
            "these files open a connection to the Systemcore without asking "
            "robot_contact::may_contact_robot() / may_use_port_1740() (ADR 0007), and are not on the "
            "exempt list in this test: " + ", ".join(offenders),
        )

    def test_the_http_primitive_is_reached_only_through_the_poller(self):
        users = [
            rel
            for rel, text in sources()
            if re.search(r"\bhttp_get_start\s*\(", text) and rel != HTTP_PRIMITIVE and not rel.endswith(".h")
        ]
        self.assertEqual(
            users,
            [HTTP_POLLER],
            "http_get_start() is the HTTP choke point's own call (HttpPoller holds the gate); a client "
            "that starts an HTTP request itself would bypass the Robot-contact lock",
        )

    def test_the_exempt_list_has_no_dead_entries(self):
        for rel in EXEMPT:
            path = REPO_ROOT / rel
            self.assertTrue(path.exists(), f"exempt file is gone, drop it from the list: {rel}")
            self.assertTrue(
                OPENER.search(strip_comments(path.read_text(encoding="utf-8", errors="ignore"))),
                f"{rel} no longer opens a connection: drop it from the exempt list",
            )

    def test_the_non_connection_pieces_of_the_policy_ask_the_module(self):
        missing = []
        for rel in MUST_ASK:
            text = strip_comments((REPO_ROOT / rel).read_text(encoding="utf-8"))
            if not ANY_ASK.search(text):
                missing.append(rel)
        self.assertEqual(missing, [], "these no longer ask the Robot-contact module: " + ", ".join(missing))

    def test_the_nt4_client_does_not_include_the_lock_module(self):
        include = re.compile(r'^\s*#\s*include\s+"robot_contact/', re.M)
        offenders = [
            rel
            for rel in (str(p.relative_to(REPO_ROOT)).replace("\\", "/") for p in SRC_ROOT.rglob("*"))
            if rel.startswith("src/nt4/")
            and rel.endswith((".c", ".cpp", ".h"))
            and include.search((REPO_ROOT / rel).read_text(encoding="utf-8", errors="ignore"))
        ]
        self.assertEqual(offenders, [], "src/nt4/ must not know about the lock: " + ", ".join(offenders))

    def test_nothing_else_hosts_the_lock(self):
        # The NetworkTables client and display_power are readers, not owners (ADR 0007).
        hosts = [rel for rel, text in sources() if re.search(r"\bnt4_(?:set_contact_lock|contact_locked)\b", text)]
        self.assertEqual(hosts, [], "the NT4 client no longer hosts the lock: " + ", ".join(hosts))


if __name__ == "__main__":
    unittest.main()
