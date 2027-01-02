# NT4 API reference

Canary is an NT4 (NetworkTables 4) client. Your robot program (or simulation) publishes topics,
the board reads them and shows pages.
Page JSON validates against [nt4-pages.schema.json](nt4-pages.schema.json).

With one Canary on the robot, every topic is under `/Canary/`, and that is all a robot program needs.
With [more than one](#more-than-one-canary), the same names still reach every board, and each board
can also be addressed by its Device ID.

## Contents

- [Quick reference](#quick-reference)
- [Setting the active page](#setting-the-active-page)
- [Excluding built-in pages](#excluding-built-in-pages)
- [Swerve libraries](#swerve-libraries)
- [Accent color](#accent-color)
- [Render orientation](#render-orientation)
- [Custom pages](#custom-pages)
- [Cameras](#cameras)
- [More than one Canary](#more-than-one-canary)
- [Topics Canary publishes](#topics-canary-publishes)
- [Page builder package version alert](#page-builder-package-version-alert)
- [Capacity limits reference](#capacity-limits-reference)
- [Developer controls (development builds)](#developer-controls-development-builds)

## Quick reference

### Topics you write

| Topic | Type | Purpose |
|---|---|---|
| `/Canary/Pages/<key>` | string (`string` or `json`) | One custom page as JSON (≤ 8,000 bytes). Publish `""` to remove it. |
| `/Canary/ActivePage` | string | Page to show, by key. The board also writes it when you swipe ([several boards](#what-a-board-publishes) differ). |
| `/Canary/ExcludedPages` | string[] | Built-in pages not to show. See [Excluding built-in pages](#excluding-built-in-pages). |
| `/Canary/AccentColor` | string | Theme accent (`#RRGGBB`). Invalid or absent → Canary Yellow. |
| `/Canary/RenderOrientation` | string | `dynamic` (default), `landscape`, `portrait`, `landscape-flipped`, `portrait-flipped`. |
| `/Canary/BootselMode` | boolean | **Dev builds only.** Fresh `true` → USB BOOTSEL. |
| `/Canary/LogSave`, `/Canary/LogExport` | boolean | **Dev builds only.** Fresh `true` runs Save / Export logs. |
| `/Canary/DevMatch` | int | **Dev builds only.** Stand-in for ControlWord for after-match save (`1` / `2` / `0`). |
| `/Canary/Devices/<id>/<name>` | as above | The same names for one board, [overriding the common one](#all-boards-or-one). `DevMatch` and `ExcludedPages` have none. |

The board also reads topics your pages display, Tunables sub-topics, CameraServer streams under
`/CameraPublisher/<name>/streams`, and a few `/DriverStation` and `/FMSInfo` topics, plus the
[swerve library's](#swerve-libraries) topics, for built-in pages.

### Topics the board writes

| Topic | Type | Purpose |
|---|---|---|
| `/Canary/Status/Info` | string (JSON) | Device ID, firmware, API/schema versions, board type, limits. Once per connection. |
| `/Canary/Status/CurrentPage` | string | Page **actually on screen** (not just requested). |
| `/Canary/Status/PageKeys` | string[] | Swipeable page keys, in order (excluded pages are left out). |
| `/Canary/Status/Pages` | string (JSON) | Load result per custom page. **Only feedback in a release build.** |
| `/Canary/Status/DebugLog` | string | **Dev builds only.** Low-frequency events. |
| `/Canary/ActivePage` | string | Written on a swipe (and set to `""` after connecting if nothing has set it). |
| widget write-backs | per kind | Command/selectable/toggle/slider publishes on tap or drag. |

With [several boards](#what-a-board-publishes), each publishes these under
`/Canary/Devices/<id>/Status/` instead.

Publishes use a clock-synced timestamp and are re-sent on reconnect.

## Setting the active page

`/Canary/ActivePage` (string) is readable and writable.

**Write** a page key to show it. Built-in keys:

| Key | What it is |
|---|---|
| `Pre-Match` | Checklist (default after connect if nothing else is set). |
| `FMS` | Driver Station / FMS. |
| `Swerve` | Swerve drive state: robot pose, velocity (chassis speeds) and modules, from CTRE, YAGSL or AdvantageKit (detected; see [Swerve libraries](#swerve-libraries)). |
| `Overview` | Team, battery, IPs, CAN summary. |
| `System` | Systemcore CPU, temp, disk, RAM, OS, I/O. |
| `Factory` | Bench check: IPs, battery, CAN, I/O, USB and I2C status. |
| `Radio` | FRC radio WiFi stats (HTTP, not NT4). |
| `Field` | Field map of the robot's pose only (the detected swerve library's pose). Velocity is on Swerve. |
| `Alerts` | Active Systemcore alerts (+ page-builder version alert). |
| `Cam:<name>` | Live camera. |
| *(custom key)* | Any accepted custom page. |

Hidden from swiping (still selectable by name): `diagnostics`, `Connecting`, `SafeAreaCalib`.

**Read** `/Canary/Status/CurrentPage` for what is on screen. `ActivePage` is only the request. They
differ for unknown keys, while disconnected (`Connecting`), and with several boards after a swipe or
when a board's own `ActivePage` overrides.

A swipe lasts until the request changes. NetworkTables publishers normally do not send a value that
has not changed, so writing the same key again does not move a board that was swiped within the same
page. Write another key first, or write it from a new publisher.

**Behavior in short:**

- Swipes cycle three tiers: built-in → custom (by `order`) → cameras. Left/right within a tier;
  up/down between tiers.
- Writes work only while connected. While disconnected the board shows `Connecting`.
- An unknown key is remembered and applied when that page appears.
- If the on-screen page vanishes, the board picks another locally and does **not** rewrite
  the request (so it returns when the page comes back). Only a swipe writes it.

## Excluding built-in pages

`/Canary/ExcludedPages` (string[]) lists the built-in pages your team does not want. Publish it when
the robot program starts:

```java
private final StringArrayPublisher excludedPages = NetworkTableInstance.getDefault()
    .getStringArrayTopic("/Canary/ExcludedPages").publish();

public Robot() {
  excludedPages.set(new String[] {"Radio", "Factory"});
}
```

```bash
export MSYS_NO_PATHCONV=1   # Git Bash on Windows
python scripts/nt4-client.py --host <ip> \
  set /Canary/ExcludedPages '["Radio","Factory"]' --type "string[]" --forever
```

Names you can list: `Pre-Match`, `FMS`, `Swerve`, `Field`, `Alerts`, `Radio`, `Overview`, `System`,
`Factory`. Spelling and case must match. Anything else is ignored, including custom pages (stop
publishing those, or set `hidden`), cameras, `diagnostics`, `Connecting` and `SafeAreaCalib`. At
most 16 names are read, and a name over 31 bytes is ignored.

`Radio` is also excluded, whatever the list says, while the [Canary Systemcore
package](user-guide.md#radio) is not installed.

An excluded page:

- is left out of swiping, the page indicator and `/Canary/Status/PageKeys`;
- cannot be selected through `/Canary/ActivePage`: the request is treated like an unknown key, and
  is applied if the page is allowed again;
- is left at once if it is on screen, for the first built-in page still allowed, else the first
  custom page, else the first camera.

Excluding `Alerts` also turns off the tap on Pre-Match's Alert Count.

- **The list replaces the previous one.** Publish an empty array to show every page again.
- **The default page moves.** If `Pre-Match` is excluded, wherever the board would have shown it, it
  shows the first page still allowed: built-in, then custom, then camera.
- **Something is always shown.** `Pre-Match` stays while there is no other page to swipe to. So you
  can exclude all nine if you publish custom pages.
- **Not persisted.** Nothing is stored on the board. Like the accent color, the last list stays
  through an NT4 drop, so a robot program that stops publishing it keeps the old list until the
  board is power-cycled; publish an empty array instead.

## Swerve libraries

The `Swerve` and `Field` pages read your drivetrain's telemetry from whichever swerve library the
robot runs. Nothing to configure: the board finds it.

| Library | Pose (`struct:Pose2d`) | Speeds (`struct:ChassisVelocities`) | Module states (`struct:SwerveModuleVelocity[]`) |
|---|---|---|---|
| CTRE (Phoenix 6 `SwerveDrivetrain` telemetry) | `/DriveState/Pose` | `/DriveState/Speeds` | `/DriveState/ModuleStates` |
| YAGSL | `/Mechanisms/swerve/pose` | `/Mechanisms/swerve/chassis/current` | `/Mechanisms/swerve/states/current` |
| AdvantageKit (TalonFX and Spark swerve templates) | `/AdvantageKit/RealOutputs/Odometry/Robot` | `/AdvantageKit/RealOutputs/SwerveChassisSpeeds/Measured` | `/AdvantageKit/RealOutputs/SwerveStates/Measured` |

- The board waits 500 ms after the first library's module-states topic receives a value, then picks
  among the libraries that have published by then: CTRE beats YAGSL beats AdvantageKit, whichever
  published first. Until one is found the pages read CTRE's topics.
- YAGSL publishes the speeds and module states only at telemetry verbosity MID or HIGH, and under
  `/Mechanisms/<name>/` where `<name>` is the drive's telemetry name; the board reads the default,
  `swerve`. A drive named anything else, or an AdvantageKit robot that renamed its outputs, can use
  a [custom page](#custom-pages) with literal topics.
- Modules must be in the order front left, front right, back left, back right, and there must be
  four.
- The choice is forgotten when NT4 disconnects, so a robot program that comes back running another
  library is detected again.

## Accent color

`/Canary/AccentColor` (string): six hex digits, optional leading `#`. Anything else → default
Canary Yellow (`#ffef00`). Not stored on the board; publish it again each robot start.

| Valid | Rejected |
|---|---|
| `#ff6600`, `FF6600` | ``, `#f60`, `#ff66000`, `orange`, `0xff6600` |

Use a saturated mid-tone (orange, blue, teal). Avoid near-black accents. The theme derives
darker/lighter shades for selected and tapped controls.

```bash
export MSYS_NO_PATHCONV=1   # Git Bash on Windows
python scripts/nt4-client.py --host <ip> \
  set /Canary/AccentColor "#ff6600" --type string --forever
```

## Render orientation

`/Canary/RenderOrientation` (string) pins how the screen is drawn. Default `dynamic` follows the
IMU. Exact match, case-sensitive. Invalid / empty / absent → `dynamic`. Not persisted across power
cycles; last value stays through an NT4 drop. Ignored on boards with no IMU.

| Value | Effect |
|---|---|
| `dynamic` | IMU picks orientation (after ~500 ms steady). |
| `landscape` / `portrait` | Fixed. |
| `landscape-flipped` / `portrait-flipped` | Fixed, turned 180°. |

```bash
export MSYS_NO_PATHCONV=1
python scripts/nt4-client.py --host <ip> \
  set /Canary/RenderOrientation portrait --type string --forever
```

## Custom pages

Publish one string topic per page: `/Canary/Pages/<key>` = the page JSON. The board validates it,
adds it to the swipe list, and reports the result on its `Status/Pages` topic. No firmware change
needed.

The format is **strict**: no inferred kinds, default spans, or implied portrait layouts.
Unknown or duplicate JSON members are errors. Prefer the
[page builder](https://canary.jon-smith.dev/builder/) over hand-writing JSON.
Schema: [`nt4-pages.schema.json`](nt4-pages.schema.json).
Examples: [`examples/pages/`](../examples/pages/README.md).

Do not put `"$schema"` in a page document (rejected as unknown).

### How it works

Key `Shot` → topic `/Canary/Pages/Shot`. The key is never inside the JSON. Value is standard JSON
(pretty-printing is fine; the 8,000-byte limit includes whitespace). Tutorial:
[custom-pages.md](custom-pages.md#your-first-page).

The next three tables are generated from the schema by `scripts/gen-api-docs.py`.

### Page fields

<!-- schema:page-fields:begin -->
| Field | Required | Rule |
|---|---|---|
| `version` | yes | Schema version. Must be 1. |
| `order` | yes | Position among the pages when swiping (lower first), integer -1000 to 1000. Each visible page needs its own: if two visible pages share an order, the first by key is shown and the other reads "not shown: order N is already used by \"<key>\"" in /Canary/Status/Pages until the clash goes. Ignored when hidden is true. |
| `hidden` | no | true keeps the page out of the swipe order (it can still be activated by name) and makes its order irrelevant. Leave out for false. |
| `landscape` | yes | The landscape grid. Every widget has a matching `landscape` cell. |
| `portrait` | yes | The portrait grid (an object like `landscape`), or the string "same" to reuse the landscape layout for both orientations. With a grid object every widget needs its own `portrait` cell; with "same" no widget may have one. |
| `widgets` | yes | The page's widgets, 1 to 9, in the order they are created. |

The key is the topic's last segment, never part of the document: 1-31 bytes, no `/`, no `"`, `\` or control character, not a built-in page key, not starting with `Cam:`. The whole value is at most 8,000 bytes (whitespace included), at most 9 widgets, grids at most 8x8, `order` -1000..1000.
<!-- schema:page-fields:end -->

Reserved keys (must not equal): `Pre-Match`, `FMS`, `Swerve`, `Field`, `Alerts`, `Radio`,
`Overview`, `System`, `Factory`, `diagnostics`, `Connecting`, `SafeAreaCalib`, or anything starting with
`Cam:`. At most 8 custom pages are held.

### Widget fields

Every widget has `type` and a `landscape` cell `{ "at": [col, row], "size": [cols, rows] }`. It also
needs `portrait` unless the page says `"portrait": "same"`.

<!-- schema:widget-fields:begin -->
| Field | Required | Rule |
|---|---|---|
| `type` | yes | The widget kind. Board-only kinds (swerve diagram, field map, ...) are not available to custom pages. |
| `topic` | by kind | NT4 topic name the widget reads (1 to 63 UTF-8 bytes). It may not contain a double quote, a backslash or a control character (U+0000-U+001F, U+007F). Absent for `can_status`, which reads no topic. For `command_button` it is a base path of at most 55 bytes; for `selectable` and `button_group` a base path of at most 48 bytes. |
| `label` | by kind | Caption shown on the widget, 1 to 31 UTF-8 bytes. |
| `unit` | by kind | Unit text shown after the value (for example " m" or "%"), 1 to 7 UTF-8 bytes. Leave the member out for no unit. |
| `decimals` | by kind | Digits shown after the decimal point, integer 0 to 6. |
| `min` | by kind | Value at the low end of the bar, dial or slider. Must be finite and less than `max`. |
| `max` | by kind | Value at the high end of the bar, dial or slider. Must be finite and greater than `min`. |
| `invert` | by kind | boolean only: swap the on and off appearance. Leave out for false. |
| `landscape` | yes | Where the widget sits in the page's landscape grid. |
| `portrait` | yes, unless the page says `"portrait": "same"` | Where the widget sits in the page's portrait grid. Required on every widget when the page's `portrait` is a grid object; not allowed when it is "same". |

Byte limits: `topic` 63, `label` 31, `unit` 7; `decimals` 0..6. "By kind" fields are required, optional or forbidden depending on `type`: see the table below.
<!-- schema:widget-fields:end -->

Also enforced: `min` < `max`; cells inside the grid; **no overlaps** in a layout; numbers written as
numbers (`"decimals": "2"` is an error); integers must be integers (`2.0` is not).

### Widget kinds

<!-- schema:kinds:begin -->
| `type` | `topic` | `label` | `min` | `max` | `decimals` | `unit` | `invert` | Span (cols x rows) |
|---|---|---|---|---|---|---|---|---|
| `boolean` | R | R | - | - | - | - | O | 1-8 x 1-8 |
| `numeric` | R | R | - | - | R | O | - | 1-8 x 1-8 |
| `string` | R | R | - | - | - | - | - | 1-8 x 1-8 |
| `pose2d` | R | R | - | - | - | - | - | 1-8 x 1-8 |
| `voltage_view` | R | R | - | - | - | - | - | 1-8 x 1-8 |
| `number_bar` | R | R | R | R | R | O | - | 1-8 x 1-8 |
| `radial_gauge` | R | R | R | R | R | O | - | 1-8 x 1-8 |
| `match_time` | R | R | - | - | - | - | - | 1-8 x 1-8 |
| `color_view` | R | R | - | - | - | - | - | 1-8 x 1-8 |
| `command_button` | R (at most 55 B) | R | - | - | - | - | - | 1-8 x 1-8 |
| `selectable` | R (at most 48 B) | R | - | - | - | - | - | 1-8 x 1-8 |
| `button_group` | R (at most 48 B) | R | - | - | - | - | - | 1-8 x 1-4 |
| `toggle_switch` | R | R | - | - | - | - | - | 1-8 x 1-8 |
| `number_slider` | R | R | R | R | R | O | - | 1-8 x 1-8 |
| `can_status` | - | R | - | - | - | - | - | 1-8 x 1-8 |
| `canivore` | - | R | - | - | - | - | - | 1-8 x 1-8 |
| `battery` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `eth0_ip` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `wifi_ip` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `team_number` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `radio_ssid` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `code_running` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `ds_connected` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `fms_connected` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `alert_count` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `usb_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `rsl_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `io_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `i2c_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `display_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `imu_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `io_status` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `usb_status` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `i2c_status` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `brownout_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `io_link_ok` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `code_ready` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `watchdog_active` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `rail_3v3` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `io_rate` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `console_line` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `console_error` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `crash_info` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `fault_counts` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `imu_attitude` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `imu_motion` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `net_wlan0` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `net_eth0` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `can_fps` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `robot_info` | - | O | - | - | - | - | - | 1-8 x 1-8 |
| `mc_banks` | - | O | - | - | - | - | - | 1-8 x 1-8 |

R = required, O = optional (leaving it out means off or none), - = forbidden (present is an error). What each kind shows is described below.

Every kind with `-` under `topic` and `O` under `label` is a preset (see Presets below): it takes no `topic`, because the board knows its data source, and its `label` is optional (the default is the kind's own name for it).
<!-- schema:kinds:end -->

#### Topic-backed kinds

| `type` | Topic holds | Shows |
|---|---|---|
| `boolean` | `boolean` | LED. `invert` swaps good/bad. |
| `numeric` | `double` / `int` | Number + optional `unit`. |
| `string` | `string` | Text. |
| `pose2d` | `struct:Pose2d` (24 bytes) | `x`, `y` and heading (`rot`). Heading is the robot's orientation (the way it is facing), not its direction of travel. |
| `voltage_view` | `double` volts | Battery bar (6–13 V). |
| `number_bar` | `double` / `int` | Bar over `min`..`max`. |
| `radial_gauge` | `double` / `int` | 270° arc over `min`..`max`. |
| `match_time` | `double` remaining | `M:SS` countdown. |
| `color_view` | `"#RRGGBB"` or int `0`–`3` | Colored LED. Int states: `0` good, `1` warning, `2` danger, `3` info; anything else is pending. |
| `command_button` | Path of a command you publish | Tap runs the command; tap again cancels it. No trigger to write. |
| `selectable` | Tunables Selectable **base** | Current choice; tap opens picker. |
| `button_group` | Same base as selectable | One button per option (≤ 4). |
| `toggle_switch` | `boolean` leaf | Pill switch (reads and writes). |
| `number_slider` | `double` leaf | Slider bar (reads and writes). |
| `can_status` | *(forbidden)* | Five Systemcore CAN buses. |
| `canivore` | *(forbidden)* | One CANivore; `label` is the CANbus name. |

Nothing is inferred from NT4 type. Missing/wrong-type topics show "no data" until they match.
Only `command_button`, `selectable`, `button_group`, `toggle_switch` and `number_slider` write back.

#### Presets

Kinds from `battery` onward take **no** `topic` (forbidden) and an optional `label` (default shown
in the Builder / widget reference). They read Systemcore hub data, discovery, or radio HTTP — not
topics your robot publishes. Hub presets subscribe only while their page is on screen.

### Layouts

- `"landscape": { "grid": [cols, rows] }` and per-widget
  `"landscape": { "at": [...], "size": [...] }`.
- `"portrait"` is either a grid object (every widget needs its own `portrait` cell)
  or `"same"` (reuse landscape; no widget may have `portrait`). `"same"` is never implied.
- Recommended: landscape `8×4`, portrait `4×8`. Max grid `8×8`, max 9 widgets, no overlaps.
- A cell below its kind's [minimum size](#minimum-sizes) shows a placeholder in that
  orientation only; the page is still accepted.

Sizing tips live in [custom-pages.md](custom-pages.md#choose-sizes). Widgets adapt to the pixel
size they get (no mode field); use the Builder preview to check.

### CAN status

`"type": "can_status"` — no `topic`. Size picks the look: large → per-bus utilization readout;
small → five health LEDs. Typical: `8×2` readout, `4×1` / `1×4` strip.

### CANivore

`"type": "canivore"` — no `topic`. Required `label` is the CANbus name (title). One CANivore per
widget. If `label` is `can5`-style, that interface is used; otherwise the lowest `can0`–`can7` the
hub reports. Utilization is estimated from hub counters.

### Command button

`topic` is the path of a command you publish onto NetworkTables. You do not write a trigger.

```java
Tunables.publish("Home", homeCommand);
```

The command is published at `/Tunables/Home`. The widget's `topic` is that path, at most 55
bytes. A tap writes `true` to `<topic>/running` to schedule the command, and `false` to cancel
it. The command's own publisher owns `running`.

```json
{ "type": "command_button", "topic": "/Tunables/Home", "label": "Home",
  "landscape": { "at": [0, 0], "size": [4, 1] },
  "portrait":  { "at": [0, 0], "size": [4, 1] } }
```

### Selectable

`topic` is a Tunables Selectable **base path** (≤ 48 bytes), e.g. `/Tunables/Auto Selectable`.

| Under the base | Who writes | Role |
|---|---|---|
| `options` | robot | `string[]` choices (board keeps first 16; each ≤ 31 bytes). |
| `default` | robot | Fallback when nothing selected. |
| `selected/value` | robot | Confirmed choice (what the widget trusts). |
| `selected/tune` | **board** | Board publishes the tapped option here. |

Confirmation is `selected/value`, never the board's own write. Until the robot echoes, the choice
shows as unconfirmed (warning color), and it stays that way if the robot never updates it. Each
selectable or button group uses one of the page's subscription slots; the page's widget cap (9) is
the hard limit, and a one-row widget makes four a practical fit on the standard grid. Taps need NT4
connected and clock synced.

### Button group

Same wire contract as [Selectable](#selectable), drawn as equal buttons. At most **4** options as
buttons; more shows `Too many options (N)` — use a `selectable` instead. Height 1–4 rows; give
2 rows for 3–4 options.

### Toggle switch and number slider

Writable counterparts of `boolean` and `number_bar`. `topic` is a plain leaf (not a base path).
`number_slider` requires `min`, `max`, `decimals` (decimals is also the step) and writes `double`.

```json
{ "type": "toggle_switch", "topic": "/Tunables/Shooter/Enabled", "label": "Shooter",
  "landscape": { "at": [0, 2], "size": [4, 1] },
  "portrait":  { "at": [0, 2], "size": [4, 1] } }
```

### Number formatting

`decimals` (0–6, required on number kinds) and optional `unit` (≤ 7 bytes, include any leading
space). Too-long `unit` is rejected, never truncated.

### Minimum sizes

Below the minimum, a "Too small" placeholder covers the widget; the page still loads and the
widget keeps its subscription.

<!-- min-sizes:begin -->
| `type` | Min width (px) | Min height (px) | Min longer side (px) | Or at least (w x h) |
|---|---|---|---|---|
| `pose2d` | 64 | 52 | - | 160 x 26 |
| `numeric` | 48 | 26 | - | - |
| `string` | 48 | 26 | - | - |
| `boolean` | 24 | 24 | - | - |
| `color_view` | 24 | 24 | - | - |
| `voltage_view` | 24 | 24 | - | - |
| `number_bar` | 24 | 24 | - | - |
| `radial_gauge` | 26 | 26 | - | - |
| `match_time` | 40 | 26 | - | - |
| `command_button` | 56 | 26 | - | - |
| `selectable` | 96 | 26 | - | - |
| `button_group` | 100 | 30 | - | - |
| `toggle_switch` | 40 | 24 | - | - |
| `number_slider` | 48 | 26 | - | 26 x 90 |
| `can_status` | 20 | 20 | 62 | - |
| `canivore` | 20 | 20 | - | - |
| `channel_status` | 60 | 30 | - | - |
| `readout` | 90 | 24 | - | - |
<!-- min-sizes:end -->

`channel_status` backs `io_status` / `usb_status` / `i2c_status`; `readout` backs the eight hub
readout kinds. Values come from `src/pages/widget_min_sizes.h`.

### Lifecycle

- **Add / replace / remove** while running. Identical republishes (whitespace-only) change nothing.
  On-screen rebuilds are rate-limited (~500 ms).
- **Invalid update** keeps the last good page; status says so (`… (previous kept)`).
- **Remove:** publish `""` immediately, or unannounce (2 s grace). A
  retained/persistent topic is never unannounced — publish `""` to clear it.
- **Reconnect:** pages stay; missing topics drop after announces go quiet
  (~2 s, and not sooner than 3 s after connect).
- **Order clash:** two visible pages with the same `order` → one shown; the other
  reports `not shown: …` in status.
- Cap: 8 pages held; topic must be announced `string` or `json`.

### Status and feedback

`/Canary/Status/Pages`: did my page load? Present in release builds.

```json
{"pages":{"Shot":"ok","Bad":"widgets[1].landscape.size[0]: 9 is out of range 1..8 (previous kept)"},
 "notes":[]}
```

Value is `"ok"` or `<path>: <reason>`, with ` (previous kept)` when an earlier good version is
still showing. Fix the first error and republish.
`python scripts/publish-page.py --check` validates offline; `--status` prints live results.

### Limits

See [Capacity limits reference](#capacity-limits-reference). The same numbers appear in
`Status/Info` under `limits`.

## Cameras

Cameras appear as a third swipe tier. Discovery is WPILib CameraServer's
`/CameraPublisher/<name>/streams` (`string[]`). The board uses the first `mjpg:http://…` entry
with a private IPv4 literal (no hostnames); a camera that publishes any other way is not shown.
Page key: `Cam:<name>`. Stream connects only while that page is on screen.

PhotonVision: processed Output streams only; key like `Cam:photonvision_1182_Out`. Cap: see
[limits](#capacity-limits-reference). Oversized JPEG frames are skipped with an on-screen warning;
lower stream resolution/quality if you see it.

## More than one Canary

Several boards can be on one robot. Nothing changes for what you write: every `/Canary/` topic above
reaches every board. What changes is that a board can also be addressed on its own, and that, while
more than one is connected, no board publishes the plain `/Canary/Status/*` names.

### Device ID

Each board has a **Device ID**: six upper-case hex characters, such as `3FA9C2`. It comes from the
chip, so it is the same after every restart and reflash, in any USB port. To find a board's id:

- read it on its `Connecting` screen;
- long-press, tap Diagnostics, and read the `ID / USB IP` row;
- or list what is connected (`<ip>` is the NT4 server):

```bash
MSYS_NO_PATHCONV=1 python scripts/nt4-client.py --host <ip> list --prefix /Canary/Devices
```

### All boards, or one

`/Canary/<name>` applies to every board. `/Canary/Devices/<id>/<name>` applies to one, and there is
one rule: **a board's own value, when it is not empty, overrides the common one.** It holds for
`ActivePage`, `AccentColor`, `RenderOrientation` and `Pages/<key>`. The development triggers
(`BootselMode`, `LogSave`, `LogExport`) fire from either topic. `ExcludedPages` and `DevMatch` are
common only.

Publishing `""` (or an empty array) to a board's topic clears it, and the board follows the common
one again. So does closing the publisher: a board's own value counts only while something publishes
it. After a reconnect the board drops one the server no longer has, within a few seconds.

A swipe changes only the screen that was swiped, and lasts until what is asked of that board
changes.

### What a board publishes

Each board always publishes under its own `/Canary/Devices/<id>/Status/`: `Info`, `CurrentPage`,
`PageKeys`, `Pages`, and `DebugLog` in development builds. `SaveWaiting` and `Saving` exist there
while the board waits to save a log bundle, or saves it: the boards take turns by them.

The plain `/Canary/Status/*`, and a swipe's write to `/Canary/ActivePage`, come only from a board that
is **the only one**:

- A board is alone once it has been connected for 3 s without another board's `Status/Info`.
- It withdraws the plain topics as soon as another board appears, and serves them again when it is
  the only one left. So code that reads `/Canary/Status/...` sees no value while two are connected.
- Boards that connect within 3 s of each other never serve them. If one connects more than 3 s
  before another, it serves them until the other appears.
- A page swiped while there was one board stays on `/Canary/ActivePage` while something else holds
  that topic, and a board added later starts on it.

### Pages for one board

A common page is loaded by every board. A page under `/Canary/Devices/<id>/Pages/<key>` is loaded by
that board only, and replaces a common page with the same key. Both kinds share the board's [custom
page cap](#capacity-limits-reference). If a device page and a common page with different keys have the
same `order`, the device page is shown.

In `Status/Pages`, a device page is listed as `device/<key>`. A common page it replaces reads
`not shown: this device has its own page "<key>"`.

### On the USB network

Each board has its own MAC address and its own subnet, so one Systemcore or computer can hold
several ([architecture.md](architecture.md#usb-and-networking)). Each takes one USB port.

## Topics Canary publishes

Under `/Canary/Status/` (with several boards, under each board's own
`/Canary/Devices/<id>/Status/`: [More than one Canary](#more-than-one-canary)). Sent after clock
sync; re-sent on reconnect.

**`Status/Info`** (once per connection):

```json
{"id":"3FA9C2","firmware":"0.2.0","git":"a1b2c3d","build":"release","api":2,"pageSchema":1,"board":"amoled164",
 "limits":{"customPages":8,"widgets":9,"grid":8,"pageBytes":8000,"key":31,"topic":63,"label":31,"unit":7}}
```

`CurrentPage`, `PageKeys`, and `Pages` are in the [quick reference](#topics-the-board-writes).
`id` is the Device ID; `board` is the board type. `DebugLog` is **dev builds only**.
`/Canary/BootselMode` is input-only (never published by the
board).

## Page builder package version alert

If the Systemcore page-builder IPK version differs from firmware, the board raises a normal
Systemcore alert on the hub (port 6810):

| Topic | Value |
|---|---|
| `/Netcomm/Alerts/Canary/<level>/page-builder-version.<device id>/active` | non-zero while active |
| `…/text` | e.g. `Page builder package 0.3.0 differs from firmware 0.4.1` |

`<level>` is `1` (major mismatch) or `2` (minor/patch). Matching / missing / unparsable versions
publish nothing.

## Capacity limits reference

Compile-time limits for the current firmware. Prefer `Status/Info`.`limits` at runtime.

| Limit | Value |
|---|---|
| Widgets per page | 9 |
| Grid columns / rows | 8 / 8 |
| Custom pages held | 8 |
| Page topics tracked (common and device together) | 10 |
| Page document | 8,000 bytes |
| Cameras tracked | 8 |
| Page key / `topic` / `label` / `unit` | 31 / 63 / 31 / 7 bytes |
| Board-published string | 600 bytes |
| NT4 receive buffer | 8,192 bytes |
| Topic table | 128 |
| Write-back widgets at once | 9 |
| `button_group` options as buttons | 4 |
| `selectable` options / option length | 16 / 31 bytes |
| `/Canary/ExcludedPages` names / name length | 16 / 31 bytes |
| Subscriptions | 23 (12 permanent + 9 page + 2 spare) |

## Developer controls (development builds)

NT4 has no auth, so **release images ignore these**. The on-screen System menu still works in
every build.

### Remote BOOTSEL entry

`/Canary/BootselMode` (boolean, write-only) reboots **every** board;
`/Canary/Devices/<id>/BootselMode` reboots one. Fresh `true` (after connect has been up > 2 s; write
`false` then `true` to re-arm) reboots into USB BOOTSEL. Deferred while the robot is enabled.
Use `scripts/trigger-bootsel.py`. Confirmation is the mass-storage drive mounting — there is no
ack topic.

### Saved logs triggers

| Topic | Effect |
|---|---|
| `/Canary/LogSave` | Fresh `true` → Save logs (refused if robot enabled / camera up / save running). |
| `/Canary/LogExport` | Fresh `true` → Export logs as USB drive. |
| `/Canary/DevMatch` | `1` = match running, `2` = FMS attached+disabled, `0` = real ControlWord. |

Same fresh-`true` rule as BootselMode (`false` then `true`). `LogSave` and `LogExport` also work
under `/Canary/Devices/<id>/` for one board.
Each fresh `true` acts once: one that stays `true`, or arrives while a save runs, is not repeated.
