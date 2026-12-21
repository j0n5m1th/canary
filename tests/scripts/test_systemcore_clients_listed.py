#!/usr/bin/env python3
"""Every Systemcore client is in the one list the boot and the main loop use.

src/systemcore_clients/systemcore_clients.def lists the Systemcore clients once (init and poll both
expand that list). A client that owns an HttpPoller, or the Hub client, left out of it would
build and never run. This test fails when a source file in src/ defines an HttpPoller whose
client is not in the list.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SRC = REPO_ROOT / "src"
LIST = SRC / "systemcore_clients" / "systemcore_clients.def"

# log_fetch keeps its own pcb (ADR 0002) and is not an HttpPoller client; the Hub client is listed
# by hand because it is a WebSocket client with no HttpPoller.
HUB_CLIENT = "systemcore_diag"

# `HttpPoller s_poller(&kClient);` as the clients write it, also static / constinit, indented, or
# brace-initialised.
POLLER_DECL = r"^\s*(?:static\s+)?(?:constinit\s+)?HttpPoller\s+\w+\s*[({]"
HEADER = LIST.with_name("systemcore_clients.h")


class SystemcoreClientsListed(unittest.TestCase):
    def listed(self):
        text = re.sub(r"//[^\n]*", "", LIST.read_text())
        return re.findall(r"SYSTEMCORE_CLIENT\((\w+)\)", text)

    def test_the_list_has_each_client_once(self):
        names = self.listed()
        self.assertGreaterEqual(len(names), 5)
        self.assertEqual(len(names), len(set(names)), "a client is listed twice")

    def test_every_http_poller_client_and_the_hub_client_is_listed(self):
        listed = set(self.listed())
        owners = set()
        for path in sorted(SRC.rglob("*.cpp")):
            if re.search(POLLER_DECL, path.read_text(errors="ignore"), re.M):
                m = re.search(r"^void (\w+)_client_init\(\)", path.read_text(errors="ignore"), re.M)
                self.assertIsNotNone(m, f"{path.name} owns an HttpPoller but no <name>_client_init()")
                owners.add(m.group(1) + "_client")
        self.assertGreaterEqual(len(owners), 4)
        self.assertFalse(owners - listed, f"add these clients to systemcore_clients.def: {sorted(owners - listed)}")
        self.assertIn(HUB_CLIENT + "_client", listed)

    def test_the_header_expands_the_list_in_both_init_and_poll(self):
        text = HEADER.read_text()
        for fn, suffix in (("init", "_init();"), ("poll", "_poll();")):
            m = re.search(r"inline void " + fn + r"\(\) \{(.*?)^\}", text, re.S | re.M)
            self.assertIsNotNone(m, f"systemcore_clients.h has no inline {fn}()")
            body = m.group(1)
            self.assertIn(
                '#include "systemcore_clients/systemcore_clients.def"', body, f"{fn}() does not expand the list"
            )
            self.assertRegex(body, r"#define SYSTEMCORE_CLIENT\(name\) name##" + re.escape(suffix))

    def test_the_boot_and_the_main_loop_use_the_list_and_nothing_else(self):
        boot = (SRC / "boot_sequence.cpp").read_text()
        main = (SRC / "main.cpp").read_text()
        self.assertIn("systemcore_clients::init()", boot)
        self.assertIn("systemcore_clients::poll()", main)
        for name in self.listed():
            self.assertNotIn(name + "_init(", boot, f"{name}_init is called by hand in boot_sequence.cpp")
            self.assertNotIn(name + "_poll(", main, f"{name}_poll is called by hand in main.cpp")


if __name__ == "__main__":
    unittest.main()
