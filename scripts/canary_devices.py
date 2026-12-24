"""Several Canaries on one NT4 server: which are there, and their topics (docs/nt4-api.md).

Each board has a six-character device ID (shown on its Connecting screen and diagnostics page) and
publishes its status under /Canary/Devices/<ID>/Status/ (and, while it is the only one, /Canary/Status/). Shared by
publish-page.py,
trigger-bootsel.py and dev/page-soak.py.
"""

import argparse
import re
import time

DEVICES_PREFIX = "/Canary/Devices/"
_ID = re.compile(r"[0-9A-F]{6}")
# Only a board publishes Status/: robot code may address a board that is not plugged in.
_STATUS_TOPIC = re.compile(rf"^{DEVICES_PREFIX}({_ID.pattern})/Status/")


def parse_device_id(text):
    """argparse type: a device ID, in the board's upper case."""
    device = text.strip().upper()
    if not _ID.fullmatch(device):
        raise argparse.ArgumentTypeError(f"not a device ID (six hex characters, e.g. 3FA9C2): {text!r}")
    return device


def device_topic(device, leaf):
    return f"{DEVICES_PREFIX}{device}/{leaf}"


def ids_from_topic_names(names):
    """The IDs of the boards behind these topic names, sorted."""
    return sorted({m.group(1) for m in map(_STATUS_TOPIC.match, names) if m})


def find_devices(ntcore, inst, timeout=2.0, settle=0.5):
    """The IDs of the boards reporting to the server `inst` is connected to (or is).

    Waits up to `timeout` seconds for the first one, then `settle` more for the rest.
    """
    subscriber = ntcore.MultiSubscriber(inst, [DEVICES_PREFIX])  # a client hears only what it subscribes to
    deadline = time.time() + timeout
    found = []
    settled_at = None
    while time.time() < (settled_at or deadline):
        found = ids_from_topic_names(topic.getName() for topic in inst.getTopics(DEVICES_PREFIX))
        if found and settled_at is None:
            settled_at = time.time() + settle
        time.sleep(0.05)
    del subscriber
    return found
