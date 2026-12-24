# Widgets: catalog and write-back widgets

Detail behind the Widgets section of [architecture.md](../architecture.md#widgets). The widget kinds
a robot can use, and their fields, are in [nt4-api.md](../nt4-api.md). To add a kind, see
[developing.md](../developing.md#add-a-widget-kind).

## Plain widgets (`src/widgets/`)

Every widget is drawn with the shared raised card style from `lv_theme_canary.h`. None
depends on NT4 or lwIP, so `tools/lv_preview` and `tests/widgets/` build them standalone. Pure logic
(value to text, sizing) sits in a header-only helper next to each widget.

The directory is deliberately flat — one `lv_x.{h,cpp}` pair per widget plus its header-only
`_format.h` / `_layout.h` / `_state.h` helpers — as in `src/nt4/` and `src/pages/`: this document's
table is the taxonomy, not subdirectories. A widget with a single owner outside the page system
lives with that owner instead (e.g. `src/system_menu/lv_system_menu.*`).

| Widget | What it is |
| --- | --- |
| `lv_key_value` | Key and value labels. `kPacked` packs both at their natural width. `kKeyLeftValueRight` right-justifies the value and ends it with `...` if it overflows. `kKeyLeftValueRightMultiline` is the same without truncation, for a value whose shape is fixed (the pose's two lines). |
| `lv_polled_key_value` | A key/value row wired to a local provider function instead of a topic. `wrap_value` lets one row continue on a second line. |
| `lv_boolean_box` | A boolean LED. The key grows to fill the row and the LED sits in a fixed slot at the right edge. |
| `lv_color_view` | The same layout with any color: a `#RRGGBB` string or a small integer state. |
| `lv_bar_gauge` | A key/value row plus a bar, with optional good, warning and danger colors. `interactive` builds a slider instead of a bar. |
| `lv_radial_gauge` | A 270-degree arc with the number inside; the arc grows with the widget's column span. |
| `lv_match_time` | A large threshold-colored countdown. |
| `lv_field` | The field map and the robot stamp. A pose update invalidates only the robot's old and new box. |
| `lv_command_button`, `lv_toggle_switch`, `lv_selectable`, `lv_button_group` | The write-back widgets below. |
| `lv_alerts_list`, `lv_alert_count` | The Alerts page list (touches only changed rows) and the Pre-Match alert counter. |
| `lv_readout`, `lv_can_status`, `lv_canivore_status`, `lv_channel_status` | Widgets for Systemcore readings, CAN and hardware status. A readout shows as many rows as fit its height. |
| `lv_connection_splash`, `lv_hold_ring`, `lv_exit_button`, `lv_page_indicator`, `lv_safe_area_calibration`, `lv_robot_enabled_border` | Page and overlay chrome. The border is the pulsing accent frame shown while the Robot-contact lock holds. |
| `lv_click_guard` | The rule every tappable widget uses: a click acts only if press-to-release is a tap by the gesture classifier's rule (under 24 px of movement), and the touch did not just wake a dark screen. |

The System menu's overlay is not a page widget kind: it lives with its owner at
`src/system_menu/lv_system_menu.{h,cpp}` ([architecture.md](../architecture.md#system-menu)).

Shared helpers: `poll_rate_limiter.h` (at `src/` root: the rate limiter every NT4 widget polls
through, which display_power and the board code use too),
`lv_theme_canary.{h,cpp}` (palette, accent state, every shared style;
`tests/scripts/test_theme_usage.py` enforces that widgets use it), `lv_stamped_draw.h` (field and
swerve drawing from `lv_draw_rect()` stamps), `lv_pool_allocated.h` and `page_modal.{h,cpp}` (see
below). The accent color is set at runtime through `/Canary/AccentColor`
([nt4-api.md](../nt4-api.md#accent-color)); the theme derives the darker and lighter shades.

## NT4 wrappers (`src/nt4_widgets/`)

Each wrapper subscribes (through the page manager), reads on a value-generation change, and calls
the plain widget. Until its topic's first value arrives, a read-only widget shows a neutral pending
indicator (`--`), not a guess.

The single-value wrappers share ONE constructor rule: identity is positional -- `parent`, `key`,
`topic`, plus a per-kind identity argument where the widget needs one (the ControlWord field
accessor) -- and every optional knob arrives in one `Options` aggregate passed by value and
defaulted per member (`nt4_widgets/nt4_widget_options.h`): `NT4WidgetOptions` (poll cadence) for
a plain readout, `NT4NumericOptions` (+ decimals) for a numeric one, `NT4GaugeOptions`
(+ min/max/decimals/span) for the bar and the arc. No heap, no dynamic init, and the usual call
passes nothing. What page_manager or a test still changes after construction -- `set_unit`,
`set_inverted`, `set_source`, `set_url_source` -- stays a setter, because it applies to a widget
already on screen. Kinds with genuinely different needs keep their own short, identity-only
signature: the raw-buffer swerve diagram and field map, the prefix-bound Command button and
Selectable, and the write-back switch/slider pair.

| Wrapper | Binds to |
| --- | --- |
| `NT4BooleanBox` | A boolean topic. |
| `NT4ControlWordBoolBox` | One derived field of a WPILib `ControlWord` struct topic. |
| `NT4Pose2d`, `NT4ChassisVelocities` | A `struct:Pose2d` (x, y, rotation) or `struct:ChassisVelocities` (vx, vy, omega) topic as text. |
| `NT4SwerveChassis` | A `struct:SwerveModuleVelocity[]` topic, plus a pose for the chassis rotation. Draws the chassis square and a velocity arrow per module. |
| `NT4DoubleKeyValue`, `NT4NumericKeyValue`, `NT4StringKeyValue` | A double, a double-or-int of unknown wire type, or a string topic. |
| `NT4VoltageView`, `NT4BandwidthView` | A bar with fixed range and thresholds. The bandwidth view has high-is-bad thresholds. |
| `NT4NumberBar`, `NT4RadialGauge`, `NT4MatchTime`, `NT4ColorView` | Number, arc, countdown and color widgets with a caller-supplied range. The bar and the arc share `NT4NumericGauge<Gauge>` (`nt4_numeric_gauge.h`). |
| `NT4Field` | A pose plus `/DriverStation/IsRedAlliance`. Redraws at most every 33 ms. |
| `NT4CommandButton`, `NT4Selectable` (two modes), `NT4ToggleSwitch`, `NT4NumberSlider` | Write-back widgets, below. |
| `NT4CameraStream` | A camera page's stream. |

The swerve diagram and the field map build every shape from `lv_draw_rect()` stamps, because
`lv_draw_line()` and `lv_draw_triangle()` showed wrong colors on this LVGL configuration. Each
redraw invalidates only the old and new bounding box. The layout is computed once per redraw and
cached, since LVGL calls `draw()` once per render strip and the stamps outside the strip are
skipped.

Test coverage: `test_page_activation_memory` constructs and destroys
every wrapper against real LVGL with an NT4 fake, and the swerve geometry has its own test. The
decoding they rely on (`nt4_get_raw()`, `nt4_get_double()`, `control_word.c`) is host-tested.

## Write-back widgets

The write-back kinds publish values to the robot. They share one contract:

- A tap does nothing until NT4 is connected, the clock offset is known and the publisher exists. An
  unsynced timestamp would lose NT4's "largest timestamp wins" rule, so the robot would ignore it.
- Every write carries `nt4_clock_sync_to_server_time()`.
- A real NT4 server never sends a client its own writes. The widget therefore keeps its own copy of
  the state (a local echo) and reads the topic only when its value generation moves, meaning the
  robot really delivered something. The robot's value then always wins over the echo.
- A swipe or a touch that only woke the dark screen never clicks a widget (`lv_click_guard`). LVGL
  sends a click to the object where a press began whenever the finger lifts without a scroll, and a
  page is never scrollable, so without the guard a swipe starting on a widget would fire it.
- Dynamic publishers come from a pool of 11 slots (`NT4_DYNAMIC_PUBLISHER_MAX`): the 9-widget page limit, and two for a log save's turn signals
  (`nt4_publish_bool_*`, `nt4_publish_string_*`, `nt4_publish_double_*` declared in
  `src/nt4/nt4_publish.h`, implemented in `src/nt4/nt4_publishers.c`). The widget's
  constructor claims a slot and its destructor releases it. The page manager always finishes
  tearing down the old page before building the next, so at most one page's worth is live.

### Command button

`NT4CommandButton` binds to the base path of a command the robot publishes as a 2027 Tunables
`Command` (for example `/Tunables/Home`) and uses its `<base>/running` boolean. A tap publishes `true` to schedule the
command if it is known not to be running, and `false` to cancel it if it is. The button is in the
pressed color the whole time the command runs. State lives in `command_button_state.h` (pure,
host-tested). A tap that starts a command holds the pressed color for at least 250 ms, since an
`InstantCommand` runs for about 10 ms. The robot's confirming `running = true` can be dropped by the
server's duplicate suppression, which is why the widget cannot rely on reading its own topic back.

### Selectable and button group

`NT4Selectable` shows the current choice of a Tunables `Selectable`. A tap opens a picker of the
robot's options and a row tap writes the choice. The wire contract is in
[nt4-api.md](../nt4-api.md#selectable). It is built in layers:

- `src/widgets/selectable_state.h`: pure logic. The option list holds at most 16 options of at most
  31 bytes in the robot's order. A longer option is skipped, never shortened, because what a row tap
  writes must be the robot's exact string. It also holds the widget state machine, the tap guard and
  the picker rules (a 300 ms settle guard, a 120 ms row flash, a 30 s idle close).
- `src/nt4_widgets/nt4_selectable.{h,cpp}`: the NT4 side. One prefix subscription (`<base>/`, which
  delivers `options`, `default` and `selected/value`), one retained string publisher, change-gated
  polling, the clock-synced write.
- `src/widgets/lv_selectable.{h,cpp}`: drawing only, no NT4. `nt4_selectable_view.cpp` joins the two
  through the `SelectableView` interface.

The confirmation of a choice is the robot's later `selected/value`. Until it changes, the widget shows
the board's choice as unconfirmed (warning color, hollow ring), then follows whatever the robot
says. There is no timeout and no "failed" state.

The picker is a modal on LVGL's top layer, created on open and deleted on close and in the widget's
destructor, so a page change, a disconnect or a withdrawn page cannot orphan it. A drag scrolls and
never selects. While a modal is open, and for 450 ms after, `page_modal` makes the gesture router
drop every gesture. A selectable uses one of the page's 9 subscription slots, so four fit a page by
layout.

The button group (`"button_group"`) is the same `NT4Selectable` in `SelectableMode::kButtonGroup`. A
different view factory (`nt4_button_group_view.cpp`, `lv_button_group.{h,cpp}`) draws one button per
option, at most 4, in a row in landscape and a column in portrait. A tap selects directly with
`select_direct()`, with no picker; it and the picker's `select()` share one private send path
(`send_selection()`: write gate, exact option text, publish, flash, redraw). A refused tap logs once
per episode with the link bits and option count, so it keeps its own log-once instead of the shared
`nt4_tap_may_publish()`. Layout re-flows on LVGL's resolution-change and size-change events, so
rotation needs no polling. Buttons share one 8 px radius: LVGL has no per-corner radius,
and clipping corners would allocate large layers on every redraw.

### Toggle switch and number slider

They bind to one plain leaf topic that they both show and write. The page manager subscribes it like
any readout's, and the widget owns only a publisher. `NT4ToggleSwitch` flips a boolean. The slider
reuses `LVBarGauge` in its `interactive` mode, so it keeps the number bar's adaptive layout.

- Pure logic: `toggle_switch_state.h` and `number_slider_state.h`: position to value, snapping to
  `10^-decimals`, a 100 ms drag throttle with a final write on release, and the local echo.
- Both are ordinary widget kinds: `create_kNT4ToggleSwitch()` and `create_kNT4NumberSlider()` in
  the flash-resident `widget_factory.cpp`, with the default poll and destroy thunks.
- A drag never navigates. The touch tracker is independent of LVGL and would call a horizontal drag
  across a slider a swipe, so the slider registers with `page_modal` from press to release.

## Widget kinds (`WidgetType`)

`src/pages/widget_types.def` lists every kind the page manager can build, in the order of
`enum class WidgetType` (the enumerator's value), with a one-line comment each. This is the long
description of each. The page manager's table of create, poll and destroy functions is built from
the same list ([developing.md](../developing.md#add-a-widget-kind)). The list's third column,
`owns_long_press`, is `true` for the kinds that act on a touch (`kNT4CommandButton`, `kNT4Selectable`,
`kNT4ButtonGroup`, `kNT4ToggleSwitch`, `kNT4NumberSlider`, `kAlertCount`): a hold on one belongs to
the widget and neither fills the hold ring nor opens the System menu (`input/hold_decision.h`).

| Kind | Class | What it is |
| --- | --- | --- |
| `kNT4BooleanBox` | `NT4BooleanBox` | An LED bound to a boolean topic. |
| `kLocalKeyValue` | `LVPolledKeyValue` | A locally computed value (not an NT4 topic), such as link or connection diagnostics. |
| `kNT4Pose2d` | `NT4Pose2d` | A WPILib `struct:Pose2d` topic (raw, struct-encoded), shown as x, y and rotation. |
| `kNT4ChassisVelocities` | `NT4ChassisVelocities` | A WPILib `struct:ChassisVelocities` topic, shown as vx, vy and omega. |
| `kNT4SwerveChassis` | `NT4SwerveChassis` | A WPILib `struct:SwerveModuleVelocity[]` topic (for example `/DriveState/ModuleStates`), drawn as a top-down 4-wheel swerve diagram. |
| `kNT4DoubleKeyValue` | `NT4DoubleKeyValue` | A plain double-valued topic. |
| `kNT4ControlWordBoolBox` | `NT4ControlWordBoolBox` | An LED bound to one derived field of a WPILib `ControlWord` struct topic (`ControlWordFieldAccessor`, see `wpilib/control_word.h`). |
| `kNT4NumericKeyValue` | `NT4NumericKeyValue` | A double- or int-valued topic whose wire type is not known up front (see `pages/page_loader.h`). |
| `kNT4StringKeyValue` | `NT4StringKeyValue` | A plain string-valued topic. |
| `kNT4VoltageView` | `NT4VoltageView` | A double-valued battery-voltage topic, shown as a bar with a fixed range and good, warning and danger thresholds. |
| `kNT4BandwidthView` | `NT4BandwidthView` | A double-valued bandwidth-in-Mbps topic, shown as a bar over a fixed 0..5 Mbps range with high-is-bad thresholds (the mirror image of `kNT4VoltageView`); see `nt4_widgets/nt4_bandwidth_view.h`. |
| `kNT4NumberBar` | `NT4NumberBar` | A double- or int-valued topic shown as a bar over `WidgetDescriptor::min_value` to `max_value`, with no threshold coloring. |
| `kNT4RadialGauge` | `NT4RadialGauge` | A double- or int-valued topic shown as a 270-degree arc over `min_value` to `max_value`. |
| `kNT4MatchTime` | `NT4MatchTime` | A double-valued match-time-remaining topic, shown as a large `M:SS` countdown with threshold coloring. |
| `kNT4ColorView` | `NT4ColorView` | A string (`#RRGGBB`) or small int-enum-valued topic, shown as an arbitrarily colored LED; see `nt4_widgets/nt4_color_view.h`. |
| `kNT4Field` | `NT4Field` | A WPILib `struct:Pose2d` topic drawn as a top-down field map with the robot's position and heading as a colored square. Meant to fill an entire page; see `nt4_widgets/nt4_field.h`. |
| `kNT4CommandButton` | `NT4CommandButton` | A tap-to-run/cancel button bound to a WPILib 2027 Tunables `Command`'s base path (for example `/Tunables/hi`; not a leaf topic, unlike every kind above). The project's first actionable (write-back) widget; see `nt4_widgets/nt4_command_button.h`. |
| `kNT4Selectable` | `NT4Selectable` | A WPILib 2027 Tunables `Selectable` (for example `/Tunables/Auto Selectable`): the widget shows the current choice and a tap opens a picker of the robot's options (at most 16, each at most 31 bytes). Like `kNT4CommandButton`, `topic` is a base path with no value of its own, and the widget owns ONE prefix subscription (`<base>/`, which delivers options, selected/value and default) and a string publisher (`<base>/selected/tune`); see `nt4_widgets/nt4_selectable.h`. |
| `kNT4ButtonGroup` | `NT4Selectable` | `NT4Selectable` in `SelectableMode::kButtonGroup`: the same Tunables `Selectable` (same topics, same one prefix subscription, same selected/tune publisher) drawn as a button group, one button per option (at most 4), one tap selects. Horizontal in landscape, vertical in portrait. The instance is an `NT4Selectable`, so the page manager polls and deletes it as one. See `widgets/lv_button_group.h`. |
| `kNT4ToggleSwitch` | `NT4ToggleSwitch` | A writable boolean leaf topic (for example `/Tunables/Shooter/Enabled`): the widget shows its value as a switch and a tap writes the opposite back to the same topic. `topic` is the leaf itself (the page manager subscribes it like any readout's); the widget owns a boolean publisher for the writes; see `nt4_widgets/nt4_toggle_switch.h`. |
| `kNT4NumberSlider` | `NT4NumberSlider` | A writable number leaf topic: the widget is a Number Bar whose bar is a slider, over `min_value` to `max_value` in steps of 10^-decimals (decimals -1 = 0), and dragging it writes the number back to the same topic as a double. Owns a double publisher; see `nt4_widgets/nt4_number_slider.h`. |
| `kAlertsList` | `LVAlertsList` | The current set of active Systemcore network Alerts (see `src/alerts/alerts_hub.h`), shown as a scrollable list. Not NT4-bound, like `kLocalKeyValue`; `topic` is unused (nullptr). Meant to fill an entire page, like `kNT4Field`; see `widgets/lv_alerts_list.h` and its table adapter in `src/alerts/alerts_providers.h`. |
| `kSafeAreaCalibration` | `LVSafeAreaCalibration` | Draws corner brackets at the true screen edge and at the current `PAGE_MANAGER_SAFE_AREA_INSET_PX` boundary, to calibrate that constant against the panel's rounded corners on real hardware. Not NT4-bound, like `kAlertsList`; `topic` unused (nullptr). Meant to fill an entire page; see `widgets/lv_safe_area_calibration.h`. |
| `kCameraStream` | `NT4CameraStream` | A live MJPEG camera page filling the page, drawn straight to the panel by core1 (`camera/camera_stream.h`). `topic` is a string topic holding the stream URL (unset: the NT4 server's CameraServer). |
| `kLocalCanStatus` | `LVCanStatus` | Local per-bus health and utilization. |
| `kLocalCanivoreStatus` | `LVCanivoreStatus` | One CANivore's health and utilization; `label` is its CANbus name; the descriptor's `canivore_status_provider`. |
| `kNT4AutoSelectable` | `AutoSelectableWidget` | The robot's autonomous-routine selectable, found at runtime: the first `/Tunables/...` Selectable whose name contains "auto" (`auto_selectable/auto_selectable_discovery.h`). Built as an `NT4Selectable` on the found base path or, until one is found, as a widget saying so. `topic` is unused (nullptr); the label is the widget's key. When the search finds one, the page manager rebuilds the page it is on. |
| `kConnectionSplash` | `LVConnectionSplash` | The "Connecting" / "Reconnecting" screen (spinner, servers being tried, attempt counter). Not NT4-bound, `topic` unused (nullptr); fills its page; see `widgets/lv_connection_splash.h`. |
| `kLocalChannelStatus` | `LVChannelStatus` | A hardware group's fault word and a square per channel (the IO, USB and I2C status widgets); the descriptor's `channel_status_provider`. |
| `kLocalReadout` | `LVReadout` | A short list of labelled readings (the Systemcore readout widgets); the descriptor's `readout_provider`. |
| `kAlertCount` | `LVAlertCount` | The number of active Systemcore alerts, as a widget that opens the "Alerts" page when tapped. Not NT4-bound, like `kAlertsList`; `topic` unused (nullptr). |

Special cases in the poll and destroy tables (`WidgetThunks` in `widget_thunks.h`):

- `kNT4AutoSelectable` is never stored as a widget type. `create_kNT4AutoSelectable()` records what
  it actually built (`kNT4Selectable` or `kLocalKeyValue`), so its own poll and destroy do nothing.
- `kNT4ButtonGroup` and `kNT4Selectable` share `NT4Selectable`'s poll and destroy.
- `kSafeAreaCalibration` has no poll (static once built: its brackets never change while the page is
  up).
- `kAlertCount` and `kConnectionSplash` are destroyed through `X::destroy()`, not `delete`.

## Memory notes

- Large widget objects (a selectable, a button group) come
  from LVGL's pool through `LVPoolAllocated`, not the C heap, because the C heap is small on the
  AMOLED164.
- Widget code that runs once per page change belongs in flash-resident source files, not in an
  object listed in `ld/default_text_excludes.incl.in`.
- The `size_*` and `selectable_*` golden scenes pin how these widgets look.
  `python scripts/widget-sizes.py sel group` (or `--all`) makes contact sheets of a widget at many sizes.
