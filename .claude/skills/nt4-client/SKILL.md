---
name: nt4-client
description: The canary-specific parts of testing against a live NT4 server with scripts/nt4-client.py - publishing test data the Board reacts to (/DriverStation, /Canary/Pages, ...), the json, string[] and struct types, decoding ControlWord and Pose2d, and holding a publisher open. Use this when feeding test data to the Board over NetworkTables or reading the Board's own /Canary topics. For plain reading, listing or watching a robot or simulator, the frc-toolkit plugin's nt4 tools and wpilib-live skill are enough.
---

# Testing against a live NT4 server

**Reading only? Use the plugin.** Listing, reading and watching topics on a robot or simulator is
what the `frc-toolkit` plugin's `nt4` tools and `wpilib-live` skill do. Use this script when you
need what they do not:

- **Publishing test data to the Board.** The plugin's `nt4` server is read-only unless the user
  opts in to writes with an allowlist; this script publishes with no setup.
- **Canary's types.** `json` (`/Canary/Pages/<key>`, `/Canary/Devices/<ID>/Status/*`), `string[]`, and
  `struct:ControlWord` and `struct:Pose2d` decoded into named fields.
- **A publisher held open** for a set time (`--hold`, `--forever`).

`scripts/nt4-client.py` is a real NT4 client, built on `pyntcore` (RobotPy's `ntcore` bindings),
that connects to an NT4 server the way the firmware does. It can sit beside the Board on the same
server: publish values the Board subscribes to and watch it react, or subscribe to what the Board
publishes. Install its dependency with `pip install -r scripts/requirements.txt`.

`scripts/nt4-handshake-check.py` is a different tool: it stands in for a server just long enough
to capture one WebSocket handshake.

## Connect to the server the Board uses

The firmware is always an NT4 *client* (`nt4_start(server_ip_text, 5810, "canary")` in
[usb_netif.cpp](../../../src/network/usb_netif.cpp)). Point `nt4-client.py` at the **same
server**, never at the Board's own address; nothing listens there.

The usual case is a WPILib robot program in simulation on this dev machine (start it first:
`./gradlew simulateJava`, or VS Code's "WPILib: Simulate Robot Code"). Its NT4 server is on port
5810:

```bash
python scripts/nt4-client.py --host 127.0.0.1 --port 5810 list
```

With the Board plugged into this computer, `127.0.0.1` from here and the computer's address on the Board's USB link from the Board
are two routes to that same simulation (the address table is in `docs/architecture.md`). Against a
real robot, use the robot's address; a Systemcore's NT4 server binds `0.0.0.0`, so `172.30.0.1`
works from your machine even when the Board reaches it on another interface (see
`systemcore-remote`).

## Subcommands

Every subcommand takes `--host` (required), `--port` (default 5810) and `--identity` (default
`canary-nt4-client`, so it shows apart from each Board's `canary-<ID>` in a client list).

| Command | Purpose |
|---|---|
| `list [--prefix P] [--duration N]` | Every topic under a prefix (default: all): name, type, current value |
| `get TOPIC --type T [--timeout N]` | Read one topic's value once it appears |
| `set TOPIC VALUE --type T [--hold N \| --forever]` | Publish a value |
| `watch TOPIC... [--duration N] [--out FILE] [--grep PATTERN] [--keep-logs N]` | Print every update for the given topics or prefixes |

Any topic name works; NT4 has no schema. `set` on a new name creates the topic, and
`get`/`watch`/`list` see a topic as soon as anything publishes it. Use `list` first when you do not
know a topic's exact name and type.

```bash
python scripts/nt4-client.py --host 127.0.0.1 list --duration 5
python scripts/nt4-client.py --host 127.0.0.1 set /DriverStation/IsRedAlliance true --type boolean --hold 30
python scripts/nt4-client.py --host 127.0.0.1 get /DriverStation/IsRedAlliance --type boolean
python scripts/nt4-client.py --host 127.0.0.1 watch /Canary/Devices/<ID>/Status/DebugLog --duration 15
python scripts/nt4-client.py --host 127.0.0.1 watch /DriveState --duration 10
```

A topic exists only **while its publisher stays connected**: `set` disconnects after `--hold`
seconds (default 2). For a longer check pass a bigger `--hold`, or `--forever` with
`run_in_background: true`, and stop it when done.

## Quiet output for `watch`

A fast topic (swerve odometry at about 250 Hz) produces far more lines than are worth reading back.
`watch` works like `udp-log-listen.py` (both use `scripts/log_capture.py`):

- The full stream always goes to a file: `--out`, or `logs/nt4-watch-<timestamp>.log` by default.
- `--grep PATTERN` (case-insensitive, matched against `"name = value"`) narrows only what is
  printed; read the file later with `Grep`.
- The default files are pruned to the newest `--keep-logs` (default 20; 0 keeps all).

```bash
python scripts/nt4-client.py --host 127.0.0.1 watch /DriveState --duration 30 --grep OdometryFrequency
```

## Types

| `--type` | Value on the command line | Covers |
|---|---|---|
| `boolean` | `true`/`false`/`1`/`0`/`yes`/`no` | boolean topics |
| `double` | a number, `3.14` | double topics |
| `int` | an integer, `42` | int topics |
| `string` | any string | string topics |
| `string[]` | a JSON array (`'["a","b"]'`) or a comma-separated list | `string[]` topics (`/Canary/Devices/<ID>/Status/PageKeys`) |
| `json` | any string | NT4 type `json` (`/Canary/Pages/<key>`, `/Canary/Devices/<ID>/Status/Info` and `Pages`); `get`/`set` need the type to match |
| `raw` | hex, `0a1b2c3d` | everything else, including WPILib `struct:` topics, given and printed as hex |

`get`, `watch` and `list` also decode `struct:ControlWord` and `struct:Pose2d` (picked by the
server's announced type, not the topic name) into named fields beside the hex:

```
/DriverStation/ControlWord = 0000000000000027  [robotMode=utility enabled=True eStop=False fmsAttached=False dsAttached=True opModeHash=0]
/DriveState/Pose = 7a91db40ef58c33f3e2b2497654e22bf0000000000000000  [x=0.151 y=-0.0001 rotationRad=0.0]
```

The layouts match `src/wpilib/control_word.h` and `src/nt4_widgets/nt4_pose2d.h`. Other struct
types stay hex; add a decoder to `STRUCT_DECODERS` in `nt4-client.py` if one is needed.

## Git Bash on Windows

Git Bash rewrites a leading `/` in an argument into a Windows path (`/DriverStation/Foo` becomes
`C:/Program Files/Git/DriverStation/Foo`). Prefix the command with `MSYS_NO_PATHCONV=1`, or double
the leading slash (`//DriverStation/Foo`):

```bash
MSYS_NO_PATHCONV=1 python scripts/nt4-client.py --host 127.0.0.1 get /DriverStation/IsRedAlliance --type boolean
```

## No server handy?

To check the script itself (not the Board), start a throwaway local NT4 server with
`run_in_background: true`, point `nt4-client.py` at `127.0.0.1:5810`, and stop it afterwards:

```bash
python -c "
import ntcore, time
inst = ntcore.NetworkTableInstance.create()
inst.startServer(persist_filename='', listen_address='127.0.0.1', port3=0, port4=5810)
time.sleep(120)
"
```
