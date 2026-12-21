#!/usr/bin/env python3
"""Act as a second NT4 client against a live NetworkTables 4 server, so a
real server/board pairing can be tested from the command line instead of
only from board-side diagnostics or nt4-handshake-check.py's one-shot
handshake stub.

Built on pyntcore (the official RobotPy ntcore bindings) rather than a
hand-rolled WebSocket+MessagePack client -- this project's C implementation
under src/nt4/ is what needs testing here, not a second reimplementation of
the wire protocol.

Subcommands:
  list   -- subscribe to every topic under a prefix and print what the
            server announces (name, type, current value) for a fixed
            window, e.g. to see what topics the board is publishing.
  get    -- read one topic's current value (waits for it to appear).
  set    -- publish one topic with a value, e.g. to feed the board a value
            it subscribes to and confirm it reacts (diagnostics page,
            widget update, etc.).
  watch  -- subscribe to one or more topics/prefixes and print every value
            update live for a fixed window. A high-rate topic (odometry at
            CTRE swerve's ~250Hz, say) can produce far more updates than are
            worth reading back through a tool call -- see --out/--grep below.

Any topic name works, whether or not it's one of canary's own (see
src/pages/page_registry.cpp for the ones the firmware actually binds
widgets to, e.g. /DriverStation/IsRedAlliance, /DriverStation/ControlWord,
/DriveState/Pose) -- there's nothing to declare or register up front,
`set` on a brand-new name just publishes it.

Examples:
  python scripts/nt4-client.py --host 192.168.7.2 list
  python scripts/nt4-client.py --host 192.168.7.2 get /DriverStation/IsRedAlliance --type boolean
  python scripts/nt4-client.py --host 192.168.7.2 set /DriverStation/IsRedAlliance true --type boolean
  python scripts/nt4-client.py --host 192.168.7.2 get /DriverStation/ControlWord --type raw
  python scripts/nt4-client.py --host 192.168.7.2 watch /DriveState/Pose --duration 10
"""

import argparse
import json
import re
import struct
import sys
import threading
import time
from pathlib import Path

from log_capture import default_log_path

from ntcore_import import require_ntcore

ntcore = require_ntcore()

DEFAULT_PORT = 5810

# NT4's own type strings, distinct from ntcore.NetworkTableType -- used for
# entry.set<Type>() dispatch in cmd_set below. "raw" covers everything the
# firmware's own nt4_value_type_t (src/nt4/nt4_topics.h) can hold that isn't
# a plain scalar -- notably the "struct:ControlWord"/"struct:Pose2d" topics,
# which are just raw bytes on the wire as far as this generic client cares
# (their field layout is the firmware's concern, not this script's). Raw
# values are given/printed as hex on the command line, e.g. "0a1b2c".
TYPE_SETTERS = {
    "boolean": ("setBoolean", lambda s: s.strip().lower() in ("1", "true", "yes", "on")),
    "double": ("setDouble", float),
    "int": ("setInteger", int),
    "string": ("setString", str),
    "raw": ("setRaw", bytes.fromhex),
    # "string[]" takes a JSON array ('["a","b"]') or a comma-separated list; "json" is a string
    # published under the NT4 type string "json" (a /Canary/Pages/<key> page, /Canary/Status/Info).
    "string[]": ("setStringArray", lambda s: parse_string_array(s)),
    "json": ("setString", str),
}


def parse_string_array(text):
    text = text.strip()
    if text.startswith("["):
        return [str(item) for item in json.loads(text)]
    return [item for item in text.split(",") if item != ""] if text else []


TYPE_DEFAULTS = {
    "string[]": [],
    "json": "",
    "boolean": False,
    "double": 0.0,
    "int": 0,
    "string": "",
    "raw": b"",
}
# Topic factory method per NT4 type, used to build a real typed Subscriber
# for `get` -- a bare NetworkTableInstance.getEntry() never establishes a
# live subscription on its own (confirmed experimentally: its value/exists()
# only ever reflect data that arrived via some *other* subscription already
# active on the same instance), so reading a topic that nothing else has
# subscribed to needs its own explicit subscribe() call. "raw" is handled
# separately in make_subscriber() below since RawTopic.subscribe() takes an
# extra leading type-string argument the scalar topic types don't.
TOPIC_FACTORIES = {
    "boolean": "getBooleanTopic",
    "double": "getDoubleTopic",
    "int": "getIntegerTopic",
    "string": "getStringTopic",
    "string[]": "getStringArrayTopic",
}


def make_subscriber(inst, type_, topic_name):
    if type_ == "raw":
        return inst.getRawTopic(topic_name).subscribe("raw", b"")
    if type_ == "json":
        return inst.getTopic(topic_name).genericSubscribe("json")
    topic = getattr(inst, TOPIC_FACTORIES[type_])(topic_name)
    return topic.subscribe(TYPE_DEFAULTS[type_])


# WPILib's packed 64-bit HAL ControlWord (see the server's own
# /.schema/struct:ControlWord topic, and this repo's line-for-line port in
# src/wpilib/control_word.h): opModeHash gets the low 56 bits, then 2 bits
# for robotMode, then one bit each for enabled/eStop/fmsAttached/dsAttached.
CONTROL_WORD_ROBOT_MODES = {0: "unknown", 1: "autonomous", 2: "teleoperated", 3: "utility"}


def decode_control_word(data):
    if len(data) < 8:
        return None
    word = int.from_bytes(data[:8], "little")
    robot_mode = (word >> 56) & 0b11
    return (
        f"robotMode={CONTROL_WORD_ROBOT_MODES.get(robot_mode, robot_mode)} "
        f"enabled={bool((word >> 58) & 1)} "
        f"eStop={bool((word >> 59) & 1)} "
        f"fmsAttached={bool((word >> 60) & 1)} "
        f"dsAttached={bool((word >> 61) & 1)} "
        f"opModeHash={word & ((1 << 56) - 1)}"
    )


# WPILib's Pose2d struct (see the server's own /.schema/struct:Pose2d,
# /.schema/struct:Translation2d, /.schema/struct:Rotation2d topics, and
# src/nt4_widgets/nt4_pose2d.h's matching comment): 24 raw bytes, x then y
# (meters) then rotation (radians), each a little-endian float64.
def decode_pose2d(data):
    if len(data) < 24:
        return None
    x, y, rotation_rad = struct.unpack_from("<ddd", data)
    return f"x={x} y={y} rotationRad={rotation_rad}"


STRUCT_DECODERS = {
    "struct:ControlWord": decode_control_word,
    "struct:Pose2d": decode_pose2d,
}


def format_scalar(value, type_str=None):
    if isinstance(value, (bytes, bytearray)):
        hex_str = value.hex()
        decoder = STRUCT_DECODERS.get(type_str)
        if decoder is not None:
            decoded = decoder(value)
            if decoded is not None:
                return f"{hex_str}  [{decoded}]"
        return hex_str
    return repr(value)


def parse_args():
    parser = argparse.ArgumentParser(description="Connect to a live NT4 server as a client (pub/sub) for testing.")
    parser.add_argument(
        "--host", required=True, help="NT4 server address (the board's IP if testing against it, or a real NT4 server)"
    )
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"NT4 server port (default: {DEFAULT_PORT})")
    parser.add_argument("--identity", default="canary-nt4-client", help="Client identity advertised to the server")
    parser.add_argument(
        "--connect-timeout",
        type=float,
        default=5.0,
        help="Seconds to wait for the WS connection before giving up (default: 5)",
    )

    sub = parser.add_subparsers(dest="command", required=True)

    p_list = sub.add_parser("list", help="Print every topic announced under a prefix")
    p_list.add_argument("--prefix", default="", help="Topic name prefix to subscribe to (default: all topics)")
    p_list.add_argument(
        "--duration", type=float, default=3.0, help="Seconds to listen before printing the summary (default: 3)"
    )

    p_get = sub.add_parser("get", help="Read one topic's current value")
    p_get.add_argument("topic", help="Full topic name, e.g. /DriverStation/IsRedAlliance")
    p_get.add_argument(
        "--type",
        choices=sorted(TYPE_DEFAULTS),
        required=True,
        help="'raw' covers struct: topics too (e.g. struct:ControlWord, struct:Pose2d) -- printed/parsed as hex",
    )
    p_get.add_argument(
        "--timeout", type=float, default=5.0, help="Seconds to wait for the topic to appear (default: 5)"
    )

    p_set = sub.add_parser("set", help="Publish a value to one topic")
    p_set.add_argument(
        "topic", help="Full topic name, e.g. /DriverStation/IsRedAlliance -- does not need to already exist"
    )
    p_set.add_argument(
        "value", help="Value to publish; parsed according to --type ('raw' takes a hex string, e.g. 0a1b2c)"
    )
    p_set.add_argument("--type", choices=sorted(TYPE_SETTERS), required=True)
    p_set.add_argument(
        "--hold",
        type=float,
        default=2.0,
        help="Seconds to keep publishing after the initial write before disconnecting (default: 2). "
        "A topic only exists on the server while its publisher is connected, so anything reading "
        "it from another process (a get/watch call, or the board itself) must do so within this "
        "window -- pass a larger value, or --forever, if that check needs more time.",
    )
    p_set.add_argument(
        "--forever",
        action="store_true",
        help="Keep publishing until interrupted (Ctrl+C), instead of disconnecting after --hold",
    )

    p_watch = sub.add_parser("watch", help="Print live value updates for topics/prefixes")
    p_watch.add_argument("topics", nargs="+", help="Topic names or prefixes to subscribe to")
    p_watch.add_argument("--duration", type=float, default=10.0, help="Seconds to watch before exiting (default: 10)")
    p_watch.add_argument(
        "--out",
        help="Append every update to this file (default: logs/nt4-watch-<timestamp>.log, "
        "created under the repo root). The full stream always goes here regardless "
        "of --grep.",
    )
    p_watch.add_argument(
        "--grep",
        help="Case-insensitive regex; only updates matching it (against 'name = value') "
        "are printed to stdout. The log file on disk is unaffected.",
    )
    p_watch.add_argument(
        "--keep-logs",
        type=int,
        default=20,
        help="When using the default logs/nt4-watch-<timestamp>.log path, delete all but "
        "the N most recent such files before starting (default: 20). No effect with "
        "an explicit --out. 0 disables pruning.",
    )

    return parser.parse_args()


def connect(args):
    inst = ntcore.NetworkTableInstance.getDefault()
    inst.setServer(args.host, args.port)
    inst.startClient4(args.identity)
    deadline = time.time() + args.connect_timeout
    while time.time() < deadline:
        if inst.isConnected():
            return inst
        time.sleep(0.05)
    print(
        f"WARNING: not connected to {args.host}:{args.port} after {args.connect_timeout}s; continuing anyway",
        file=sys.stderr,
    )
    return inst


def disconnect(inst):
    inst.stopClient()


def format_value(value, type_str=None):
    if not value.isValid():
        return "<no value>"
    return format_scalar(value.value(), type_str)


def cmd_list(args):
    inst = connect(args)
    events_lock = threading.Lock()
    # entry is created as soon as a topic is discovered (not after the
    # listen window ends) so its own value subscription has the rest of
    # the window to complete the round trip to the server.
    topics = {}  # name -> (type_str, entry)

    def on_event(event):
        info = event.data
        name = getattr(info, "name", None) or getattr(getattr(info, "topic", None), "getName", lambda: None)()
        if name is None:
            return
        type_str = getattr(info, "type_str", None)
        if type_str is None:
            topic_obj = getattr(info, "topic", None)
            type_str = topic_obj.getTypeString() if topic_obj is not None else "?"
        with events_lock:
            if name not in topics:
                topics[name] = (type_str, inst.getEntry(name))

    handle = inst.addListener([args.prefix], ntcore.EventFlags.kTopic | ntcore.EventFlags.kImmediate, on_event)
    time.sleep(args.duration)
    inst.removeListener(handle)

    with events_lock:
        items = sorted(topics.items())
    if not items:
        print(f"No topics announced under prefix {args.prefix!r} within {args.duration}s.")
    for name, (type_str, entry) in items:
        print(f"{name}\ttype={type_str}\tvalue={format_value(entry.getValue(), type_str)}")

    disconnect(inst)


def cmd_get(args):
    inst = connect(args)
    subscriber = make_subscriber(inst, args.type, args.topic)
    deadline = time.time() + args.timeout
    while time.time() < deadline and not subscriber.exists():
        time.sleep(0.05)
    if not subscriber.exists():
        disconnect(inst)
        print(f"ERROR: {args.topic} never appeared within {args.timeout}s", file=sys.stderr)
        raise SystemExit(1)
    type_str = subscriber.getTopic().getTypeString()
    value = subscriber.get()
    if args.type == "json":
        value = value.value()
    print(f"{args.topic} = {format_scalar(value, type_str)}")
    disconnect(inst)


def cmd_set(args):
    inst = connect(args)
    # A json topic needs its own type string, which a plain entry cannot give it.
    entry = inst.getTopic(args.topic).genericPublish("json") if args.type == "json" else inst.getEntry(args.topic)
    setter_name, convert = TYPE_SETTERS[args.type]
    value = convert(args.value)
    getattr(entry, setter_name)(value)
    inst.flush()
    print(f"published {args.topic} = {format_scalar(value)} ({args.type})", flush=True)
    try:
        if args.forever:
            print("holding indefinitely (Ctrl+C to unpublish and exit)", flush=True)
            while True:
                time.sleep(1.0)
        else:
            time.sleep(max(args.hold, 0.0))
    finally:
        disconnect(inst)


def cmd_watch(args):
    if args.out:
        out_path = args.out
    else:
        repo_root = Path(__file__).resolve().parent.parent
        out_path = default_log_path(repo_root, "nt4-watch", keep=args.keep_logs)
    grep_re = re.compile(args.grep, re.IGNORECASE) if args.grep else None
    out_file = open(out_path, "a", encoding="utf-8", errors="replace")

    inst = connect(args)
    print_lock = threading.Lock()
    print(f"Full stream logged to {out_path}", file=sys.stderr)
    if grep_re is not None:
        print(f"Only echoing updates matching /{args.grep}/i to stdout", file=sys.stderr)

    def on_event(event):
        data = event.data
        topic_obj = getattr(data, "topic", None)
        name = topic_obj.getName() if topic_obj is not None else "?"
        type_str = topic_obj.getTypeString() if topic_obj is not None else None
        value = getattr(data, "value", None)
        line = f"{name} = {format_value(value, type_str) if value is not None else '<no value>'}"
        with print_lock:
            # The log file always gets every update, unfiltered.
            out_file.write(line + "\n")
            out_file.flush()
            if grep_re is None or grep_re.search(line):
                print(line, flush=True)

    handle = inst.addListener(args.topics, ntcore.EventFlags.kValueRemote | ntcore.EventFlags.kImmediate, on_event)
    try:
        time.sleep(args.duration)
    finally:
        inst.removeListener(handle)
        disconnect(inst)
        out_file.close()


COMMANDS = {
    "list": cmd_list,
    "get": cmd_get,
    "set": cmd_set,
    "watch": cmd_watch,
}


def main():
    args = parse_args()
    COMMANDS[args.command](args)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except Exception as exc:  # pragma: no cover - CLI utility
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
