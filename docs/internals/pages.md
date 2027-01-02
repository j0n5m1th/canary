# Pages: manager, budgets, built-in pages, cameras, custom-page loader

Detail behind the Pages section of [architecture.md](../architecture.md#pages). To add a page, see
[developing.md](../developing.md#add-a-page). The wire format of custom pages is in
[nt4-api.md](../nt4-api.md).

## One page alive at a time

Switching pages tears down the previous page's widgets, and unsubscribes their topics, before
building the next page's. The page set as a whole can therefore describe far more topics than fit in
one subscription set or on one screen.

### The life of a page

The files a page touches, in the order it meets them. A page is a `PageDescriptor`: a built-in one from
the generated `page_registry.cpp`, or a custom one that `page_loader.cpp` built from the robot's JSON
(`page_def_json.c` parses it, `page_kinds.def` lists the kinds it may name).

1. **Chosen.** `page_manager.cpp` resolves a key to a descriptor (`swipe_tiers_find()`) and `switch_to()` calls
   `rebuild_page()`, which is `mounted_page::swap()`: the **Mounted page** module
   (`mounted_page.{h,cpp}`, flash) carries the change out inside one subscription flush
   (`nt4_subscribe_defer_begin/end`, written once, there).
2. **Torn down.** `unmount()` gives back exactly the subscriptions that were granted for each widget
   (it recorded their names at mount), destroys the widget (`widget_factory_destroy()`), deletes the
   container and resets the whole Mounted page to its defaults in one assignment.
3. **Built.** `mount()` checks the grid, creates the container (at the burn-in shift step on screen), then
   for each widget calls `widget_factory_create()` (`widget_factory.cpp`; one `create_<kind>()` per line of
   `widget_types.def`), attaches the "too small" placeholder (`widget_size_guard.cpp`, sizes from
   `widget_min_sizes.h`) and takes the widget's subscriptions (the topics `widget_factory_topics()` says
   the kind reads).
4. **Laid out.** `mount()` places each widget object in the grid for the display's current orientation
   (landscape or portrait); `relayout()` does it again when the display rotates.
5. **Polled.** `page_manager_poll()` calls each widget's poll function from the table in RAM
   (`widget_thunks.h` builds it from `widget_types.def`), tens of thousands of times a second.

The Mounted page is `MountedPage` (`mounted_page.h`): the descriptor, container, layout flags, the
widget inventory (`widget_types`, `widget_instances`, `widget_objects`) and the granted topic names.
It is a plain aggregate held in the open as `mounted_page::g_page` (the pattern of
`robot_contact::detail::g_locked`), because `page_manager_poll()` walks the inventory about 30,000
times a second and a call per widget would cost more than it saves. `page_manager.cpp` keeps what is
about *which* page is up: the active key, the decision memory, the held page, tier replacement and
the page indicator and slide. It asks `mounted_page` to carry a change out and reads the aggregate;
only `resync_active_page()` points `descriptor` at a tier's rebuilt copy of the same page.

`page_manager_replace_page(key, apply)` uses the same swap with a step in the middle (`NextPage`): the
page is unmounted, the loader's `apply()` rewrites what its descriptor points at, and the page is
mounted from the new definition, so no widget or granted topic name ever points at storage being
rewritten.

The cold code (`mount`, `unmount`, `relayout`) stays out of the SRAM-resident `page_manager.cpp`
([memory.md](memory.md#what-past-savings-settled)).

### Building, polling and deleting widgets

Each active widget is kept as a `void *` and the `WidgetType` tag it was recorded as. The page
manager's tables turn the tag back into behavior: `widget_factory_create()` (`widget_factory.cpp`)
calls the `create_<enumerator>()` function for the descriptor's type, `poll_widget()` calls that
type's poll function and `unmount()` calls `widget_factory_destroy()`. The tables are generated from
`src/pages/widget_types.def`, the same list that generates `enum class WidgetType`.

- The poll table is in RAM (`CANARY_IN_RAM`, see `src/compiler_attrs.h`): `page_manager_poll()` polls
  every widget about 30,000 times a second. The create and destroy table runs once per page change
  and stays in flash, in `widget_factory.cpp`, so none of that code costs SRAM.
- `widget_factory_create()` records what was built, which is not always what was asked for: a
  `kNT4AutoSelectable` descriptor becomes a `kNT4Selectable` or a `kLocalKeyValue` widget. The recorded
  type is what is polled and deleted, so `kNT4AutoSelectable` itself has no poll or destroy.
- The exceptions (no `poll()`, `X::destroy()` instead of `delete`, `kNT4Selectable` and `kNT4ButtonGroup` sharing one class) are
  `WidgetThunks` specializations in `widget_thunks.h`, listed in
  [widgets.md](widgets.md#widget-kinds-widgettype).

### Grid gaps and the safe-area inset

Without an explicit gap LVGL packs grid tracks edge to edge, so widgets that fill their cell touch
while widgets with leftover cell space look spaced, purely by accident of their content. The page
container therefore sets `pad_row` and `pad_column` to `PAGE_MANAGER_GRID_GAP_PX`, and `pad_all` to
`PAGE_MANAGER_SAFE_AREA_INSET_PX` (which also keeps content clear of the panel's rounded corners).
The edge and inner gaps are equal on purpose: with the standard grids (8 x 4 landscape, 4 x 8
portrait) the cells come out the same size in both orientations (51 x 62 px against 62 x 51 on the AMOLED164)
and in whole pixels.

### Subscription budget

The subscription set (`src/nt4/nt4_subscriptions.{h,c}`) is refcounted. Each `nt4_subscribe()` takes
one reference to a topic name. The name leaves the set, and the updated list goes to the server,
only when its last reference is released. Several widgets often want the same topic (several
`NT4ControlWordBoolBox`es on one `ControlWord`, or `NT4Pose2d` and `NT4SwerveChassis` on
`/DriveState/Pose`). Without refcounting, the first to let go would unsubscribe the rest.

- Every granted `nt4_subscribe()` (it returns `false` when the set is full) needs exactly one
  `nt4_unsubscribe()`. A rejected one is never released.
- The Mounted page (`mounted_page.cpp`) holds every widget's subscriptions: `mount()` takes one
  reference to each topic `widget_factory_topics()` names and records the names that were granted,
  and `unmount()` releases exactly those, before the widget goes. Widgets never subscribe
  themselves.
- What a kind reads is that one rule: most kinds their descriptor topic; the Field its alliance topic
  and the swerve diagram the swerve source's pose topic besides; the command button `<topic>/running`; a
  selectable its single prefix subscription `<topic>/`. The descriptor topic of the command button
  and the selectable is skipped, because it is a base path with no value.
- Permanent subscriptions use `nt4_subscribe_permanent()`. Never route per-page changes through the
  permanent set.
- `NT4_MAX_SUBSCRIPTIONS` is 23 distinct names: 12 permanent, up to `PAGE_MAX_WIDGETS` (9) for the
  page on screen, and 2 spare. The permanent ones are the common `/Canary/` inputs one by one
  (`ActivePage`, `ExcludedPages`, `AccentColor`, `RenderOrientation`, `Pages/`, and in development
  builds `BootselMode`, `LogSave`, `LogExport`, `DevMatch`), this Board's own `/Canary/Devices/<id>/`
  prefix, `/CameraPublisher` and `/DriverStation/ControlWord`. Raising `PAGE_MAX_WIDGETS` or adding a permanent subscription means
  raising `NT4_MAX_SUBSCRIPTIONS` to match.

`tests/pages/test_page_activation_memory.cpp` cycles every built-in page, and a custom page using
every NT4 widget kind, through the real page manager and set. It checks that each page takes exactly
its distinct topics and returns them all. `tests/pages/test_mounted_page.cpp` drives the Mounted page
module directly: mount and unmount leave every refcount where it started, a full set refuses some and
unmount releases only what was granted, swaps (page to page, and in place) hold exactly the new
page's topics, an invalid grid mounts nothing, and the swap's middle step runs between unmount and mount.

## Switching pages

`page_manager_poll()` tracks the NT4 connection and the request, and `src/pages/active_page_decision.{h,cpp}`
(pure, flash-resident, host-tested in `test_active_page_decision`) decides which page that means; the
poll switches to the answer. The request comes from `page_request_get()` (`src/pages/page_request.h`),
which puts the board's own `ActivePage`, when not empty, over the common `/Canary/ActivePage`, and a
swipe over both until what they ask for changes. Below, "the request" is that result. The cases:

- **Just connected:** show the page the request names, or `Pre-Match` if it names no known page.
  Wherever this list says `Pre-Match`, an excluded one is stepped past (`swipe_tiers_default_key()`).
- **Still connected:** follow later changes. A request for a page that does not exist yet (a custom
  page still resolving) is not looked up every pass. It is retried when a new custom page registers. The
  "known not to exist" memory is dropped when the request moves to the page on screen or to nothing, and
  at every connect and disconnect.
- **Just disconnected:** show `Connecting` (reading `Reconnecting`), whatever the request
  last said. Its value survives a reconnect, so it could be stale, and a disconnected board cannot
  switch pages by NT4 anyway.
- **Still disconnected:** stay on `Connecting`, unless the user opened `diagnostics` from the System
  menu (`page_manager_show_diagnostics()`).
- **While the held page is open:** none of the above. `diagnostics`, opened from the System menu, is a
  Held page: `page_manager_show_held_page()` marks it only if it is really on screen, a connect, a
  disconnect and the robot's requests leave it alone, and any page change clears the mark. The poll does
  not even ask the decision (one flag test). Leaving it (`page_manager_leave_diagnostics()`, in
  `held_page.cpp`) takes the first page `active_page_leave_candidates()` offers that can be
  shown: the page it was opened over, then the robot's request, then `Pre-Match`; the splash alone
  with no server. A request that arrived (or a page set that changed) while it was open is then
  marked seen (`page_manager_discard_pending_page_inputs()`), so it does not override the return on
  the next poll; only a later one moves the page. A robot that names `diagnostics` itself gets an ordinary page, not a held one;
  `page_manager_diagnostics_open()` is the one query for "is the diagnostics page up".

A lone board also serves `/Canary/ActivePage` (`src/canary_nt4/nt4_solo.c`), initialized to `""`,
but only if
the topic has no value yet, so a controlling app's selection is never overwritten. A switch's
unsubscribe-old and subscribe-new steps are batched into one subscription update with
`nt4_subscribe_defer_begin()` and `_end()` in `switch_to()`.

Without the batching, one full-list resend per widget dominated a page switch that coincides with
a reconnect.

`page_manager_poll()` runs every loop iteration, so it looks only at the two `ActivePage` value
generations until something can have changed (a new value, including the board's own publish, a new
page set, or a connection edge), and only then calls the decision, so the decision's code stays in
flash. The decision skips `swipe_tiers_find()` while the requested key is already known
not to exist and no page was added since. That state is normal and can last indefinitely (a controlling
app selecting a custom page whose definition has not arrived), and the lookup was about 2 us per pass,
about 6% of the connected loop under `CANARY_LOOP_PROFILE`. The "requested page not found (yet)" log
line is written once per distinct key, not per pass; it is normal for a moment after selecting a
custom page, and a problem only if the same key keeps being requested and never resolves.

### Navigation position

A swipe requests its target through `page_manager_request_page()` (`page_request_swipe()`), which
also makes it the navigation position (`page_manager_navigation_key()`) until the next page change:
the page on screen lags the request until the poll runs, and a second swipe fired before then must
step from the first one's target. The gesture router keeps no state of its own. Both functions live in
`swipe_navigation.cpp` (flash), which also keeps the slide direction the next page change uses; the page last shown in each Swipe tier is remembered there too
(`swipe_tiers_remember()`), at the swipe and whenever the position is asked.

### Swipe tiers

`src/pages/swipe_tiers.{h,cpp}` owns the three Swipe tiers (built-in, custom, cameras): a table of
borrowed descriptor arrays, set through `swipe_tiers_set()` by `page_manager_init()` (built-in) and by
`page_manager_register_custom_pages()` / `_camera_pages()`, which `page_loader.cpp` and
`camera/camera_pages.cpp` call whenever their set changes (so `pages` never includes `camera/`,
ADR 0009). Everything that needs the table asks the module: `swipe_tiers_find()` (key lookup, built-in
then custom then cameras), `swipe_tiers_key_collides()` (the loader and camera discovery refuse a key
an earlier tier already holds), `swipe_tiers_locate()` (the page indicator), `swipe_tiers_pages()` (the
`Status/PageKeys` value), `swipe_tiers_step()` and `swipe_tiers_step_vertical()` (what a
left/right or up/down swipe lands on, with `swipe_tiers_remember()` keeping the page last shown in each
tier). A swipe target is any page not marked `hidden` or excluded. Owners rewrite their arrays in
place, so a holder of a descriptor across a registration finds the page again by key
(`resync_active_page()` in `page_manager.cpp` does). The module is flash-resident: it runs per page
change or per swipe, not per poll.

### Excluded built-in pages

`src/pages/excluded_pages_feed.{h,cpp}` reads `/Canary/ExcludedPages` when its value generation
changes, turns the names into a bit mask over the built-in tier (`swipe_tiers_exclusion_bit()`),
adds `Radio` while `pkg_version_client_package_installed()` is false, and calls `page_manager_set_excluded_pages()`, which re-registers the built-in tier. To the rest of the
firmware an excluded page is absent: `swipe_tiers_find()` does not return it and it is not a swipe
target. So leaving an excluded page on screen is the vanished-page fallback, and a request for one
is an unresolved request that is retried when the set changes. The one exception lives in
`swipe_tiers.cpp`: `Pre-Match` is not excluded while nothing else is a swipe target, which is
re-evaluated as custom pages and cameras come and go. Wire contract:
[nt4-api.md](../nt4-api.md#excluding-built-in-pages).

## The Connecting splash

`src/widgets/lv_connection_splash.{h,cpp}` draws it, with wording in the pure
`lv_connection_splash_format.h`. The widget knows only its own plain `LVConnectionSplashModel`
(defined in that header); `src/diagnostics/connection_status.cpp` fills it from the network
rotation and the NT4 client each poll, and builds the splash (`connection_splash_create()`).
It shows:

- a spinner and a title: `Connecting` the first time, `Reconnecting` once a connection has been up
  this power cycle;
- a detail line: `Waiting for the USB link`, `Looking for the robot`, `Server is answering`,
  `No answer, retrying` or `Lost the robot connection`;
- the one server being tried (name and address), highlighted once the USB link is up;
- `Attempt N - next server in S s`, where N is `nt4_connect_attempts()`. The countdown shows only
  before the first connection: after a drop the line is `Attempt N`, also once the rotation has
  resumed (`network_rotation.h`) and the server row is changing;
- the board's Device ID and the hint `Long-press for System menu`.

It is not a swipe target, is not in the page indicator, and uses no subscription slot. To see it,
boot the board with no NT4 server, or stop the server while connected. Tests:
`test_lv_connection_splash` and `test_lv_connection_splash_format`; behavior rows `CONN-001` to
`CONN-010` in [behavior.md](behavior.md). The golden renderer has variants `reconnecting` and
`nousb` for it.

## Built-in page details

- **Pre-Match.** `Auto` is the robot's autonomous selectable, found at runtime. While the page is up
  and none is known, the board holds one subscription to `/Tunables/` and looks, at once and then
  every 5 s, for a `<base>/.type` that is `Selectable` with `auto` in its name in any case
  (`src/auto_selectable/`). The page then rebuilds around an ordinary selectable widget; until then
  the widget says `None found`. `Code Running` is the Systemcore hub's `/Netcomm/Status/HasUserCode`,
  read directly by `systemcore_diag_provide_code_running`. `DS Link` and `FMS Link` are the
  ControlWord's `dsAttached` and `fmsAttached` bits. They read as unknown when no robot code
  publishes a ControlWord. `Alert Count` opens `Alerts` when tapped.
- **Field.** Draws the robot at the swerve source's pose (`@swerve/pose`) on a top-down map, outlined in the alliance color
  from `/DriverStation/IsRedAlliance` (`NT4Field`). The map is fixed to the board: it sits in the
  same place on the panel in all four orientations, so it is upside-down to whoever holds the board
  upside-down. The display rotates with the board, so the map is drawn turned by the amount that
  cancels the rotation (`lv_field::map_turn_for()` in `src/widgets/lv_field_format.h`). Each turn is
  its own pre-turned image (`field26_image`, `_cw`, `_acw`, `_half`), drawn at
  exactly its own size, so LVGL never scales or rotates at runtime. If the page size changes,
  regenerate the images with `scripts/convert-field-image.py` (source: WPILib's 2026 field image,
  `src/img/field26.png`, 4196x2035, cropped to 436x225; 196 KB of flash per turn, 785 KB in total);
  `test_page_activation_memory` fails
  if they are stale. `test_field_placement` checks the turn against LVGL's own
  `lv_display_rotate_point()`.
- **Swerve.** Pose and speeds as text widgets and the module states as a live swerve diagram
  (`src/nt4_widgets/nt4_swerve_chassis.{h,cpp}`). Its sustained redraw rate makes it the page that
  exposes main-loop stalls. Its widgets (and Field's) name topics by role, `@swerve/pose`,
  `@swerve/speeds`, `@swerve/module_states`, which `mounted_page::mount()` resolves through
  `src/swerve/swerve_source.cpp` to the topics of the library in use: CTRE (the default),
  YAGSL or AdvantageKit (one row each in that file's table; adding a library is a new row).
  Detection mirrors the Pre-Match selectable search (`has_swerve_source`, a generation counter and an in-place
  rebuild): while such a page is on screen it holds a subscription to each library's module-states
  topic and, 500 ms after the first value stored since the search began, latches the first library in
  table order (CTRE, YAGSL, AdvantageKit) that has one, releases the subscriptions, and rebuilds the page if the
  library is not CTRE. An NT4 disconnect forgets the latch. Roles are for the built-in pages;
  custom pages name literal topics (the mount would resolve a role there too, but it is not a
  supported use). Behavior row PAGE-055; the topics: [nt4-api.md](../nt4-api.md#swerve-libraries).
- **Radio.** `radio_client.cpp` polls the radio's status endpoint about once a second, only while a
  Radio widget is on screen. SSID, signal, SNR, bandwidth and band all read whichever of the radio's
  two bands (2.4 GHz or 6 GHz) is linked (`isLinked`, not `isEnabled`), with 2.4 GHz as the tiebreak
  (`radio_status_active_band()` in `src/radio/radio_status_parser.h`; behavior rows `RADIO-BAND-*`).
  `Trip` is the board's own HTTP round trip. The page is inert until NT4 connects and the Systemcore
  answers the phone-home query that reveals its address. Its widgets are `local_text` rows backed by
  `radio_provide_*` functions, so the page uses no subscription slot.
- **Overview.** Team number, battery voltage, Systemcore IP addresses, and a CAN summary: buses 0 to
  4 show utilization only when their health and mode are known, a red square when unhealthy, and
  `--` when data is missing. Utilization comes from `/diagnostics/canbusutil` and mode from
  `/diagnostics/canbusinfo`.
- **System.** CPU load, temperature, disk and RAM, the OS image name, and every `IOFaults` field
  collapsed into `none` or a comma-separated list. OS and Faults are the two rows allowed to wrap
  instead of ending in `...`, so the full value always shows. A test in
  `test_page_activation_memory` (`test_every_system_value_is_shown_in_full_in_both_orientations`)
  checks the longest plausible values.
- **SafeAreaCalib.** Corner brackets for tuning `kPageBezelClearancePx`. Never a swipe
  target; select it by writing its key to an `ActivePage` topic. The brackets follow the board's
  rotation. Portrait orientations are host-tested only.

`Overview`, `System` and `Factory` read from the Systemcore hub through `src/systemcore_diag/`, not
from the board's own NT4 connection. A local value is always wired through a provider
(`WidgetDescriptor::double_provider`, `bool_provider`, or a text provider), so it needs no topic.

## Cameras

Discovery (`src/camera/camera_discovery_parser.{h,c}`, pure, and `camera_pages.{h,cpp}`, stateful)
uses a permanent subscription to the `/CameraPublisher` prefix. WPILib's CameraServer publishes
`/CameraPublisher/<name>/streams` as an NT4 `string[]` such as
`["mjpg:http://10.te.am.2:1181/?action=stream"]`. The first `mjpg:` element becomes that camera's
stream URL, kept in the camera's slot and read live by its `kCameraStream` widget
(`WidgetDescriptor::live_text`, `NT4CameraStream::set_url_source()`): no topic, no subscription,
nothing mirrored. It is re-checked every poll, so a camera that restarts on another port updates
without a page rebuild. The page key is `Cam:<name>`; a name whose key would collide with a built-in
or custom page is rejected and logged once. Only a robot program's own CameraServer is discovered.
Wire details: [nt4-api.md](../nt4-api.md#cameras).

The `string[]` values live in a small pool in `nt4_topics.c`: four 512-byte entries (one full
16-option list each) and three 384-byte entries, for the `mjpg:` arrays and
`/Canary/ExcludedPages`. An empty
array takes no entry. An array beyond the pool is refused with a log line, not a crash.

The two-core decode split is described in [architecture.md](../architecture.md#cameras-and-core1).
Measured frame rates and limits: [architecture.md](../architecture.md#camera-limits-and-measured-speed).
To test without a camera, run `python scripts/dev/mjpeg-test-server.py` on a dev host.

## Custom-page loader

`src/pages/page_loader.{h,cpp}` (flash-resident) brings a published page to the screen.

- A topic router (`src/nt4/nt4_router.{h,c}`) lets the loader claim every `/Canary/Pages/...` and `/Canary/Devices/<id>/Pages/...`
  announce and value before the topic table sees it. A page value is far larger than the table's
  128-byte values, so it never enters the table and a full table cannot crowd a page out.
- Each arriving value is parsed into a staging `page_def_t`, compared with the stored page, and if
  different copied into one of 8 slots (`PAGE_LOADER_MAX_PAGES`). A page on screen is replaced in
  place by `page_manager_replace_page()` (rebuilt at most twice a second). An invalid update keeps
  the previous good version.
- A page is removed by publishing `""`, or by an unannounce plus a 2 s grace. After a reconnect, a
  page the server does not re-announce is swept once no page topic announce has arrived for 2
  s (never sooner than 3 s after the subscription went out). Identical re-published values cause no
  rebuild.
- Per-key results and notes go to the `Status/Pages` topic, so a release build, which has no debug
  log, still tells the robot why a page was refused. A page that disappears while on screen falls
  back locally and never writes a request.
- A key defined both commonly and under the board's own prefix takes two slots, and the board's own
  is registered. When that changes which definition the page on screen comes from, the page is
  rebuilt.
- The slots are the storage the custom Swipe tier's descriptors, and so the mounted widgets' topic
  and label strings, point into, so the loader and the page manager share one lifetime rule. A
  definition for the page on screen (`page_manager_active_page_key()`) is only staged on arrival and
  applied from `page_loader_poll()` through `page_manager_replace_page()`, which tears the page
  down first; a page not on screen is rewritten in place at once. A removed page's slot is marked
  `removing` and freed only after a `register_pages()` pass in which `resync_active_page()` has
  moved the page manager off it. `tests/pages/test_custom_page_replacement.cpp` runs the real loader
  and the real page manager together over these cases (replace and remove on screen, the throttle,
  the reconnect sweep, replace off screen).
- The board also produces `Status/Info` (versions, limits), `CurrentPage` and `PageKeys` on
  demand from `src/pages/nt4_status_topics.cpp`.

The parser is one pure C file, `src/pages/page_def_json.{h,c}`. The kinds it accepts are listed
once, in `src/pages/page_kinds.def` (wire name, default label, required and optional members, the
`WidgetType` and the provider the loader wires); the enum, the parser's tables and the loader's
kind-to-widget table are generated from that list. It is tested against a shared corpus
of valid and invalid documents in `tests/data/pages/`, plus a mutation test. The same corpus keeps
`docs/nt4-pages.schema.json` and `scripts/publish-page.py` in agreement with it.

The hub preset kinds (from `brownout_ok` on in `widget_types.def`) show readings from the hub.
They are subscribed on demand: only while a page showing one is on screen, and released 5 s after it
leaves (`src/systemcore_diag/hub_demand.h`), because the hub is a shared, undocumented server and
the Board asks it only for what is on screen.
