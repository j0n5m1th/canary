---
name: canary-custom-pages
description: Build a custom Canary dashboard page over NT4 from a user's requested set of topics/values to display (e.g. "show me DistanceToTarget, IsValidShot, and the robot's pose"). Designs the page as one strict JSON document (page schema v1, docs/nt4-api.md "Custom pages"), validates it offline and publishes it to /Canary/Pages/<key> with scripts/publish-page.py, and verifies it through /Canary/Status/Pages. Use this whenever asked to create/build/add a custom page, dashboard, or screen for Canary, or to display specific NT4 topics on the board -- even if the user doesn't name docs/nt4-api.md or the page format directly.
---

# Building a Canary custom page

A controlling application publishes **one string topic per page**, `/Canary/Pages/<key>`, whose value is a strict JSON document. The board parses it, shows the page in the custom swipe tier, and reports the result on `/Canary/Status/Pages` (the only feedback a release build gives). [docs/nt4-api.md](../../../docs/nt4-api.md) "Custom pages" is the authoritative format; `docs/nt4-pages.schema.json` is the same contract as a JSON Schema; `examples/pages/*.json` are working pages.

**The format is strict: the firmware fills nothing in.** Every widget names its `type`, `label`, and a `landscape` cell (`at` + `size`), plus a `portrait` cell unless the page says `"portrait": "same"`; number kinds name `decimals`; there are no inferred kinds, default sizes or default labels. All of that is the page author's (this skill's) job.

Tools:

- **`scripts/publish-page.py`** validates page files against exactly the rules the board applies (the schema plus the cross-field rules: cells inside the grid, no overlap, `min < max`, byte limits) and publishes them. `--check` validates only, offline.
- **The page builder** (the site's `/builder/`, `docs/architecture.md`) is the GUI for a person: it drags widgets onto a preview drawn by the firmware's own code and exports the JSON. Suggest it when the user wants to arrange a page by hand rather than have it written for them.
- **`scripts/nt4-client.py`** (the `nt4-client` skill) discovers the topics that really exist and their types.

## Workflow

### 1. Work out what to display

Get a concrete list of NT4 topics. If the user described them loosely, discover the real names and types, don't guess:

```bash
python scripts/nt4-client.py --host <server-ip> list --prefix /Robot/ShotCalculator --duration 5
```

### 2. Design the page

- **Key**: a short name (1-31 bytes, no `/`), not a built-in key and not starting with `Cam:`. It is the file's stem (`ShotCalc.json` publishes `/Canary/Pages/ShotCalc`) or `--key`.
- **Grids**: landscape `[8, 4]` is the recommended canvas (a cell is roughly 55x65 px; docs/custom-pages.md "Choose sizes"). A portrait grid of `[4, 8]` suits the same content turned (~65x54 px cells), or write `"portrait": "same"` to reuse the landscape layout in both orientations (then widgets have no `portrait` member, and a cell is only ~35x114 px in portrait, so check it).
- **Widget kind**: pick it from what the topic is. There is no inference.

  | Topic | `type` |
  |---|---|
  | boolean | `boolean` (`"invert": true` for a fault flag); writable: `toggle_switch` |
  | double / int | `numeric` (needs `decimals`, optional `unit`); a bounded one can be `number_bar` or `radial_gauge` (need `min`, `max`, `decimals`); writable: `number_slider` (`min`/`max`/`decimals`, `decimals` is the step) |
  | string | `string` |
  | `struct:Pose2d` | `pose2d` |
  | battery voltage | `voltage_view` |
  | match time remaining | `match_time` |
  | `"#RRGGBB"` string or int state 0-3 | `color_view` |
  | Tunables `Command` base path (`/Tunables/hi`) | `command_button` (base path <= 55 bytes; a base path, not a leaf) |
  | Tunables `Selectable` base path (`/Tunables/Auto Selectable`) | `selectable` (widget plus picker, 1 row; prefer 8 columns for an Auto Selectable) or `button_group` (one button per option, at most 4 options, 1-4 rows; base path <= 48 bytes) |
  | the Systemcore CAN buses | `can_status` (no `topic` member at all) |
  | one CANivore's bus utilization and health | `canivore` (no `topic`; `label` is its CANbus name) |
  | the Systemcore battery, `eth0` / WiFi IP, team number, the radio SSID, robot code running, DS / FMS connected, alert count, Systemcore USB / RSL / IO / I2C / display / IMU health, brownout, IO link, code ready, watchdog, 3.3 V rail, IO rate, console line / error, crash, fault counts, IMU attitude / motion, WiFi / Ethernet traffic, CAN fps, robot info, motor-controller banks | the presets `battery`, `eth0_ip`, `wifi_ip`, `team_number`, `radio_ssid`, `code_running`, `ds_connected`, `fms_connected`, `alert_count`, `usb_ok`, `rsl_ok`, `io_ok`, `i2c_ok`, `display_ok`, `imu_ok`, `io_status`, `usb_status`, `i2c_status`, `brownout_ok`, `io_link_ok`, `code_ready`, `watchdog_active`, `rail_3v3`, `io_rate`, `console_line`, `console_error`, `crash_info`, `fault_counts`, `imu_attitude`, `imu_motion`, `net_wlan0`, `net_eth0`, `can_fps`, `robot_info`, `mc_banks` (no `topic`, `label` optional; the last eight are readout widgets, tall: give them rows) |

  Any other struct or `raw` topic has no widget: tell the user instead of publishing something that cannot show.
- **Sizes**: suggestions on 8x4: a text/LED/bar/button row is `[4, 1]` (any 2-8 wide; `[8, 1]` for a banner), `radial_gauge` and `match_time` `[2, 2]`, `button_group` `[8, 2]` (a portrait 1-row group only suits 1-2 options), `can_status` `[8, 2]` full or `[4, 1]` as a strip. Every kind takes 1-8 x 1-8 (a `button_group` 1-4 rows). A cell under its kind's minimum draws a "Too small" placeholder instead of the widget (docs/nt4-api.md "Minimum sizes"); the page is still accepted. Check a kind at many sizes with `python scripts/widget-sizes.py <kind>`.
- **Limits**: at most 9 widgets, `label` <= 31 bytes, `topic` <= 63 bytes, `unit` <= 7 bytes (rejected when longer), the whole document <= 8,000 bytes, at most 8 custom pages. A page's `order` (-1000..1000) sets its place in the swipe tier and each visible page needs its own (of two with the same order, the first by key is shown and the other reports "not shown" in `Pages`); `"hidden": true` keeps it out of swiping and makes its `order` irrelevant.

### 3. Write the page file

```json
{
  "version": 1,
  "order": 10,
  "landscape": { "grid": [8, 4] },
  "portrait":  { "grid": [4, 8] },
  "widgets": [
    { "type": "boolean", "topic": "/Robot/ShotCalculator/IsValidShot", "label": "Valid",
      "landscape": { "at": [0, 0], "size": [4, 1] },
      "portrait":  { "at": [0, 0], "size": [4, 1] } },
    { "type": "numeric", "topic": "/Robot/ShotCalculator/DistanceToTarget", "label": "Dist",
      "decimals": 2, "unit": " m",
      "landscape": { "at": [0, 1], "size": [8, 1] },
      "portrait":  { "at": [0, 1], "size": [4, 1] } },
    { "type": "radial_gauge", "topic": "/Robot/Arm/PositionDegrees", "label": "Arm",
      "min": 0, "max": 180, "decimals": 0,
      "landscape": { "at": [4, 2], "size": [2, 2] },
      "portrait":  { "at": [0, 2], "size": [2, 2] } }
  ]
}
```

Validate before anything else (no network needed; problems print as `file: path: reason`, the same shape as the board's own status text):

```bash
python scripts/publish-page.py --check ShotCalc.json
```

### 4. Publish it

```bash
python scripts/publish-page.py --host <server-ip> ShotCalc.json --activate
```

It prints the board's verdict for each page (`ok`, or `path: reason`). `--activate` also writes `/Canary/ActivePage`. The process must stay running: a page topic exists only while its publisher is connected, so run it with `run_in_background: true` for anything beyond a quick check (`--hold N` exits after N seconds; `--retained` makes the server keep the page after the script exits, and `--remove KEY` deletes it). `--watch` republishes the file each time it is saved: an edit to a page on screen rebuilds it within about half a second, and an invalid edit keeps the previous version and prints why.

This script is for prototyping against a live server. For a page that exists every time the robot boots, the robot program publishes the same JSON text itself (docs/custom-pages.md, "4. Publish it from robot code": a page file in the deploy directory, read and published at startup).

### 5. Verify

- `python scripts/publish-page.py --host <server-ip> --status` prints, for each board, `/Canary/Devices/<ID>/Status/` `Info`, `PageKeys`, `CurrentPage` and `Pages`: the page's key should be in `PageKeys`, `Pages` should say `"ok"` for it, and `CurrentPage` the key once it is on screen.
- A rejection says where and why (`widgets[1].landscape.size[0]: 9 > 8`); fix the file and republish under the same key (a page can be edited at any time).
- Dev builds also log load events on `/Canary/Devices/<ID>/Status/DebugLog` (`nt4-client.py watch`).

## Gotchas

- **Several boards on one robot**: `/Canary/Pages/<key>` and `/Canary/ActivePage` reach every one, and `/Canary/Status/*` is published only while there is one board. `publish-page.py --device <ID>` uses `/Canary/Devices/<ID>/...` and reaches one; the ID is on the board's diagnostics page, and `--status` lists every board (docs/nt4-api.md).
- **Everything is required that docs/nt4-api.md says is required**: a missing `decimals` on a `numeric`, a missing `portrait` cell on a page with a portrait grid, a missing `label` are all errors, never defaults. `publish-page.py --check` names each one.
- **Unknown or duplicate members are errors** (a typo like `"decimal"` is caught, not ignored).
- **`can_status`, `canivore` and the presets take no `topic`; every other kind requires one.**
- **A widget whose topic does not exist yet is fine**: the page shows, and the widget shows its "no data" state until the topic is announced. Nothing waits on a topic.
- **A page that disappears while on screen** (the publisher stopped) is replaced locally and no `ActivePage` topic is overwritten; when the page comes back the board returns to it if that is still the requested page.
- **A robot-code restart restarts the NT4 server on a Systemcore**, so pages published by the robot reappear a moment after reconnecting; identical pages cause no flicker. A page the robot no longer publishes is dropped after a short quiet period.
- **Retained/persistent page topics** are never cleared by unannounce alone — publish `""` (or use `publish-page.py --remove`).
