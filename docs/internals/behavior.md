# Behavior — Expected behaviors and requirements

Every behavior has a unique ID so tests (and issue trackers, and commit
messages) can link to exactly one. Test column lists the host tests that
verify the behavior; "manual" means verified on hardware (see each
behavior's notes) with no automated coverage — those are the gaps a new
test should close first.

Conventions:
- IDs are stable: never renumber, never reuse. Retired behaviors get
  status `superseded-by:<ID>`.
- One behavior per row. If a row needs "and", it's probably two rows.
- Keep each Expected line short enough to paste into a test comment. Where a row ends in `[more]`,
  the complete Expected text (still normative) is in [behavior-detail.md](behavior-detail.md), under
  the row's ID.

## 1. Camera stream — display while viewing

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| CAM-DISP-001 | Live stream renders | Frames decode and blit to the panel outside LVGL; the caption is just the camera's name (`"<label>"`), centered (a skipped-frame warning replaces it or is a separate centered label, CAM-DISP-015); the stats are not shown on screen (they stay in the debug log). | `test_mjpeg_stream`, `test_camera_jpeg` (parse/decode); manual (mjpeg-test-server + board) |
| CAM-DISP-002 | Stream stalls while page is up (camera powered off / network died, `streams[]` unchanged) | Within ~3–4 s the frozen frame is replaced by the page-background backdrop and the caption reads `"<label>"` with `"No signal - retrying"` on a second line (it wraps further if narrow, so it is readable in portrait). [more](behavior-detail.md#cam-disp-002) | `test_camera_connection` (predicate); manual (kill server → overlay) |
| CAM-DISP-003 | Clean server close (FIN) while page is up | Same visible result as CAM-DISP-002 — the overlay is driven by frame staleness, not connection state, so both look identical on screen. | `test_camera_connection`; manual |
| CAM-DISP-004 | Stream recovers (same URL) | Video resumes with no user action; caption returns to just the name. | `test_camera_connection` (recovery); manual (restart server) |
| CAM-DISP-005 | Stream dies before the first frame ever decoded | Caption shows the name with the failure status (`Retrying`/`HTTP nnn`/`Bad URL`) on a second line. [more](behavior-detail.md#cam-disp-005) | `test_camera_connection` (kPending) |
| CAM-DISP-006 | Stall threshold boundary | Quiet for ≤ 3000 ms is still live (the same `kCameraStallMs` the connection reconnects on, `>` comparison); the overlay must not pre-empt a healthy-but-quiet stream. | `test_camera_connection` |
| CAM-DISP-007 | Stream reopened | Tracker resets to pending on `frames_decoded == 0` (stats zeroed by `camera_stream_open()`); first frame of the new stream reads as progress. | `test_camera_connection` |
| CAM-DISP-008 | `now_ms()` wrap | A clock wrap between observations never reads as a stall (unsigned elapsed math). | `test_camera_connection` |
| CAM-DISP-009 | Frame size shrinks | The previous, bigger frame's leftover edges are cleared (one backdrop repaint). | manual |
| CAM-DISP-010 | Board without blit support (`BoardInfo.supports_blit` false) | Caption says the camera page is not supported; no buffers allocated, no stream opened. | `test_nt4_camera_stream_unsupported`; manual (a board without blit) |
| CAM-DISP-011 | Out of memory for frame buffers | Caption shows `Camera: out of memory`; page stays otherwise functional. | manual |
| CAM-DISP-012 | URL topic empty | Widget falls back to `http://<nt4-server-ip>:1181/?action=stream` (a robot's own CameraServer), and follows the server IP as the board rotates network candidates. | manual |
| CAM-DISP-013 | The picture is upright and in place in every orientation | The camera picture is placed in the display's logical frame, below the caption and inside the safe area, and the board turns it onto the panel exactly as it turns an LVGL flush. [more](behavior-detail.md#cam-disp-013) | `test_camera_layout`; manual (picture on the board in each hold) |
| CAM-DISP-014 | The picture is as big as the page allows | The camera picture is scaled to fit inside the video area (aspect kept, centered, never enlarged past 1:1), by any ratio. [more](behavior-detail.md#cam-disp-014) | `test_camera_layout`; manual (picture size and quality on the board) |
| CAM-DISP-015 | A frame larger than the frame buffer is skipped | For 5 s after the last one the page says so: `>N KB skipped` replaces the name in the one-line caption while pictures draw, `Frames over N KB skipped (lower stream size or quality)` is a label wrapped and centered on the page when none does (N is the buffer size); it appears, switches and clears at the 100 ms check (within one check of the cause, 5.0-5.1 s after the last skip), the name returns, the video area never changes, and neither label is set again when unchanged (even a name cut with dots). [more](behavior-detail.md#cam-disp-015) | `test_nt4_camera_stream`; manual (a stream above the buffer size) |

## 2. Camera discovery and page lifecycle (hot-plug)

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| CAM-DISC-001 | Camera with an `mjpg:` entry discovered | `/CameraPublisher/<name>/streams` (string[]) with an `mjpg:` element registers page `Cam:<name>` (1×1 grid, one `kCameraStream` widget). [more](behavior-detail.md#cam-disc-001) | `test_camera_pages` |
| CAM-DISC-002 | No `mjpg:` entry, never had one | Slot stays pending forever: no page, no expiry log, no registration churn on republish. | `test_camera_pages` |
| CAM-DISC-003 | Multi-homed publisher | Prefer the `mjpg:` entry whose host equals `nt4_server_ip()` (exact host boundary, not string prefix); fall back to the first `mjpg:` entry otherwise. | `test_camera_discovery_parser`, `test_camera_pages` |
| CAM-DISC-004 | URL changes (camera restarts on another port) | Mirror topic follows within one poll; page is NOT re-registered (value-only change). | `test_camera_pages` |
| CAM-DISC-005 | Key collision | Camera pages own the `Cam:` key prefix: a custom page key starting with it is refused (PAGEDEF-008, reported in `Status/Pages`). [more](behavior-detail.md#cam-disc-005) | `test_page_def_json`, `test_page_loader` |
| CAM-DISC-006 | Slot pool full (8 cameras) | Extra cameras dropped with one log line, retried silently never. | manual (pool-full path logged once) |
| CAM-DISC-007 | New camera appears mid-session | Discovered on the next `nt4_revision()` bump without reboot; page becomes swipeable. | `test_camera_pages`; manual |
| CAM-DISC-008 | Viewed camera's `streams[]` republished without `mjpg:` (unplugged from robot) | Page is removed (slot expires, `last_url` cleared); logged once. | `test_camera_pages` |
| CAM-DISC-009 | Expired camera returns (same name, even same URL) | Re-registers automatically — slot stays tracked after expiry because NT4 never deletes topics and a freed slot could never be found again. | `test_camera_pages` |
| CAM-DISC-010 | Expiry is per-camera | One camera expiring never unregisters another; surviving pages don't churn. | `test_camera_pages` |
| CAM-DISC-011 | Topic never deleted, value stale | A camera whose value simply stops updating (robot died but topic table survives) keeps its page — expiry requires a *republished* value without `mjpg:`. [more](behavior-detail.md#cam-disc-011) | manual |
| CAM-DISC-012 | `streams[]` larger than the board stores (a Systemcore publishes `whep:` and `mjpg:` elements for each camera) | Only `mjpg:` elements are retained (the widget plays MJPEG only). [more](behavior-detail.md#cam-disc-012) | `test_binary_frame` |
| CAM-DISC-013 | More `mjpg:` entries than fit the string[] limits | The first ones that fit are kept (value is truncated, not rejected); the picker then falls back to the first retained `mjpg:` entry if the one matching the board's NT4 address was cut. | `test_binary_frame` |
| CAM-DISC-014 | Camera's `streams` topic is unannounced by the server (CameraServer shut down cleanly) | The topic is evicted and reads "no value"; a registered camera's page is removed exactly as if it had lost its `mjpg:` entry, and it re-registers by itself, even with the same URL. [more](behavior-detail.md#cam-disc-014) | `test_camera_pages` |

## 3. Page system

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| PAGE-001 | One page at a time | Exactly one page's widgets exist on screen; switching fully unmounts (widgets deleted, subscriptions released) before mounting the next. | `test_page_activation_memory`, `test_page_widget_alloc_failure`, `test_mounted_page` |
| PAGE-002 | NT4-driven switching | The `ActivePage` request's string selects the page by key while connected; unknown keys leave the current page in place and are logged once, retried only when the page set changes. | `test_page_activation_memory` |
| PAGE-003 | Firmware-originated switches use the same path | Swipe navigation requests the page (`page_request_swipe()`) — never a direct switch — so one poll path owns every switch a person asks for. A swipe holds until what is asked of the board changes; a lone board also writes it to `/Canary/ActivePage`. [more](behavior-detail.md#page-003) | `test_page_requests`, `test_page_activation_memory` |
| PAGE-004 | Viewed camera page vanishes | Fallback = first remaining camera page; if none, `PAGE_MANAGER_DEFAULT_PAGE_KEY` ("Pre-Match"). [more](behavior-detail.md#page-004) | `test_active_page_decision`, `test_page_activation_memory` (both cases); manual (TestCam→limelightsc2→FMS) |
| PAGE-005 | Disconnect | Switches to the `Connecting` splash (CONN-006) regardless of ActivePage's last value (topic values survive reconnects by design and may be stale). | `test_active_page_decision`, `test_page_activation_memory` |
| PAGE-006 | Reconnect | Switches to ActivePage's value if it names a page, else "Pre-Match". | `test_active_page_decision`, `test_page_activation_memory` |
| PAGE-007 | Requested page not yet defined | Not re-resolved every iteration (hot-path cost); switched to on the first poll after it registers. | `test_active_page_decision`, `test_page_activation_memory` |
| PAGE-008 | Swipe navigation | Left/right cycle within the current tier (built-in / custom / cameras). [more](behavior-detail.md#page-008) | `test_swipe_tiers`, `test_page_activation_memory` |
| PAGE-009 | Portrait/landscape rotation | Active page's widgets are re-placed (same objects, same subscriptions), not rebuilt. | `test_page_activation_memory` |
| PAGE-010 | Grid limits | A page wider/taller than `PAGE_MANAGER_MAX_GRID_COLS/ROWS` is a registry bug — asserted, not clamped. | `test_page_registry_static` |
| PAGE-011 | Widget dispatch completeness | Every `WidgetType` line in `widget_types.def` has a `create_<enumerator>()` function and a row in the poll table (`page_manager.cpp`) and the create and destroy table (`widget_factory.cpp`); a missing function fails the build, and any other `switch` over `WidgetType` has no `default:`. | compile-time (a missing `create_` function; `static_assert` on the table lengths; `-Werror=switch` in the firmware and host builds, `/we4062` on MSVC) |
| PAGE-012 | Page position indicator | After a page change the screen briefly shows the page name, its position among the current tier's pages as dots, and which tier is active, then fades out (about 1.5 s). [more](behavior-detail.md#page-012) | `test_page_activation_memory`, `test_swipe_tiers`, `test_lv_page_indicator`, `test_lv_page_indicator_format` |
| PAGE-013 | Calibration page is a bench tool | `SafeAreaCalib` is a registered built-in page, selectable by writing its key to an `ActivePage` topic, but never a swipe target and never counted or shown by the page indicator. [more](behavior-detail.md#page-013) | `test_lv_safe_area_calibration`, `test_page_activation_memory`, `test_swipe_tiers`, `test_page_registry_static` |
| PAGE-014 | A swipe never drags the page | Touch swipes are gestures only: no page is dragged or bounced by LVGL when swiped, in either orientation and at every position of the burn-in shift. [more](behavior-detail.md#page-014) | `test_page_activation_memory` |
| PAGE-015 | Swipe animation | When a swipe changes the page the new page glides in over about 0.2 s from the side the swipe is heading toward: a left swipe from the right, a right swipe from the left, up from below, down from above. [more](behavior-detail.md#page-015) | `test_page_transition`, `test_page_activation_memory` |
| PAGE-016 | The Field map is drawn without scaling | The Field page's map asset is converted to the exact size the page draws it at (the page's content width, at the source field's aspect). [more](behavior-detail.md#page-016) | `test_field_placement`, `test_page_activation_memory` |
| PAGE-017 | The System menu opens diagnostics, and its X leaves it | The System menu's Diagnostics row shows the hidden `diagnostics` page (`page_manager_show_diagnostics()`) and remembers the page it opened over. [more](behavior-detail.md#page-017) | `test_page_activation_memory`; the X and the swipe on the board are manual |
| PAGE-018 | Radio and System on the standard grid | Both pages use the standard 8 x 4 grid (4 x 8 in portrait) with widgets that fill every cell and tile the whole safe area without overlapping; values are right-aligned on one line and never truncated (a Radio SSID too long for its widget ends in `...`). [more](behavior-detail.md#page-018)  | `test_page_registry_static`, `test_page_activation_memory` |
| PAGE-019 | The Field page rotates like every other page, and its map stays in one place on the panel | The Field page does not pin the display to landscape: it rotates with the board and swipes exactly like any other page. [more](behavior-detail.md#page-019) | `test_field_placement`, `test_lv_field`, `test_page_activation_memory` |
| PAGE-020 | A command button acts at once; a long press on a widget that acts on a touch is its own | A tap on a command button acts immediately, with no delay, and a second tap is a second press (start, then cancel). [more](behavior-detail.md#page-020) | `test_page_activation_memory`, `test_hold_decision` (which kinds own a hold, and the hold decision) |
| PAGE-021 | The diagnostics page shows its longest values in full | Every row of the hidden `diagnostics` page shows its whole value in both orientations, even at the longest the providers can produce (the NT4 counters string, the network candidate, the firmware version, the uptime). [more](behavior-detail.md#page-021) | `test_page_activation_memory` |
| PAGE-022 | A camera page rotates and swipes like any other page | A camera page does not pin the display to landscape: it rotates with the board. [more](behavior-detail.md#page-022) | `test_page_activation_memory` |
| PAGE-023 | Every built-in page's picture is pinned by a golden image | Each built-in page (every `kBuiltinPages` key, rendered through the real page manager, registry and widgets with fixed fake values). [more](behavior-detail.md#page-023) | review-only: script gate (`python ./scripts/golden-images.py check`, or `run-tests.py --golden`), not a ctest case |
| PAGE-024 | A command button follows its command's state, and a tap while it runs cancels | A tap on an idle command button starts the command and shows the pressed color (`accent_dark`). [more](behavior-detail.md#page-024) | `test_command_button_state`, `test_page_activation_memory`; on-hardware check against a real robot is manual |
| PAGE-025 | A selectable's widget follows the robot's value and shows what it has sent | A `selectable` widget (a WPILib 2027 Tunables `Selectable`, e.g. an Auto Selectable) shows, from `<base>/options`, `<base>/selected/value` and `<base>/default`. [more](behavior-detail.md#page-025) | `test_selectable_state`, `test_lv_selectable`, `test_page_activation_memory` |
| PAGE-026 | A selectable holds at most 16 options of at most 31 bytes, in the robot's order | The NT4 layer keeps a `<base>/options` string[] whole (every element, no `mjpg:` filtering) up to 16 elements of 31 bytes (16 x 32 = 512 B: one of the string[] pool's four large entries, PAGE-033). [more](behavior-detail.md#page-026) | `test_selectable_state`, `test_option_list`, `test_page_activation_memory` |
| PAGE-027 | The selectable's picker opens, settles, selects and closes by the book | A tap opens the picker only when the tap guard holds and there is at least one option. [more](behavior-detail.md#page-027) | `test_selectable_state`, `test_page_activation_memory` |
| PAGE-028 | Page navigation is suppressed while a selectable's picker is open | While a picker is open, swipes (left/right/up/down) must be ignored, and for 450 ms after it closes (a drag that began inside it ends after it). [more](behavior-detail.md#page-028) | `test_selectable_state`, `test_page_modal`, `test_page_activation_memory`; the gesture router's filter itself is manual |
| PAGE-029 | `selectable` is a custom-page widget kind | A custom page widget of `type` `"selectable"` (its `topic` is a base path with no value of its own, at most 48 bytes) becomes a Selectable, 2-8 columns wide and always one row. [more](behavior-detail.md#page-029) | `test_page_activation_memory` |
| PAGE-030 | The selectable's picker is a full-screen modal on the top layer, built only while open | Tapping a selectable widget opens an opaque full-screen overlay on LVGL's top layer (not the page container, which is shifted for burn-in and swiped, and gets no pixel shift): created after. [more](behavior-detail.md#page-030) | `test_lv_selectable`, `test_page_activation_memory` |
| PAGE-031 | A swipe never clicks a tappable widget | LVGL sends CLICKED to the object a press began on whenever the finger lifts without a scroll having started, and a page is never scrollable. [more](behavior-detail.md#page-031) | `test_touch_click_guard`, `test_lv_button_group`, `test_lv_selectable`, `test_page_activation_memory` |
| PAGE-032 | A touch that only woke a dark screen does not click | The board drops the gesture of a touch that began on a dark screen. [more](behavior-detail.md#page-032) | `test_lv_selectable`, `test_lv_button_group`, `test_page_activation_memory`, `test_board_display_power`; manual (the order of events on the real panel) |
| PAGE-033 | A selectable costs one subscription slot; four fit on a page | A selectable takes exactly ONE of the on-screen page's NT4 subscription slots: the prefix `<base>/` (base path plus a trailing slash). [more](behavior-detail.md#page-033) | `test_page_activation_memory`, `test_option_list`, `test_subscriptions` |
| PAGE-034 | A button group shows a Selectable as one button per option and re-flows with the display | The `button_group` widget is the Selectable's data (PAGE-025: `<base>/options` in the robot's order, `<base>/default`, `<base>/selected/value`). [more](behavior-detail.md#page-034) | `test_selectable_state`, `test_lv_button_group`, `test_page_activation_memory` |
| PAGE-035 | `button_group` is a custom-page widget kind, 2-8 columns by 1-4 rows | A custom page widget of `type` `"button_group"` (its `topic` is the same Selectable base path as `selectable`, at most 48 bytes) becomes a button group labeled by its `label`. [more](behavior-detail.md#page-035) | `test_page_def_json` |
| PAGE-036 | A button tap selects at once through the selectable's owner | A tap on a button publishes that option's exact string (clock-synced timestamp) to `<base>/selected/tune` and the group shows the choice unconfirmed (PAGE-025's rules, unchanged: the robot's later `selected/value` always wins, writing the value already selected stays confirmed, no timeout). [more](behavior-detail.md#page-036) | `test_selectable_state`, `test_page_activation_memory` |
| PAGE-037 | The accent color is read from `/Canary/AccentColor` | Expected: a valid `#RRGGBB` / `RRGGBB` string becomes the theme accent; an invalid, empty or absent value gives the default Canary Yellow `#ffef00`; an unchanged value is not re-applied. [more](behavior-detail.md#page-037) | Tests: `test_accent_color`, `test_accent_color_feed` |
| PAGE-038 | The default accent trio is exact and a custom accent derives its shades | Expected: with no custom color accent/dark/light are exactly 0xffef00/0xccc000/0xfff233. [more](behavior-detail.md#page-038) | Tests: `test_accent_color`, `test_accent_theme` |
| PAGE-039 | Retired: the 5 s long press and the BOOTSEL confirmation modal | `status: superseded-by:TOUCH-001, SYSMENU-002`. The long press now opens the System menu at 700 ms, and Update firmware (BOOTSEL) is a hold row there. [more](behavior-detail.md#page-039) | retired |
| PAGE-040 | Pre-Match is the default page and shows readiness at a glance | `Pre-Match` is the first page after diagnostics and the page shown when NT4 connects with no `/Canary/ActivePage` value (PAGE-006). [more](behavior-detail.md#page-040) | `test_page_registry_static`, `test_page_activation_memory`, `test_scripted_drive`, golden images |
| PAGE-041 | The auto selectable is found at runtime | While `Pre-Match` is on screen and no selectable is known, the board holds one subscription to `/Tunables/` and scans the topic table (at once, one second after the table gains a topic, then every 5 s). [more](behavior-detail.md#page-041) | `test_auto_selectable_discovery`, `test_page_activation_memory` |
| PAGE-042 | Alert Count shows the active alerts and opens the Alerts page | The widget's value is the number of alerts that are active now (not the number the robot knows of), from the alerts table; it costs no NT4 subscription. [more](behavior-detail.md#page-042) | `test_lv_alert_count`, `test_alerts_table`, `test_page_activation_memory` |
| PAGE-043 | `toggle_switch` is a writable boolean widget | A custom-page widget of `type` `"toggle_switch"` (nothing is inferred from a topic's type) binds to a boolean leaf `topic` that it both shows and writes; any `size` 1-8 by 1-8. [more](behavior-detail.md#page-043) | `test_toggle_switch_state`, `test_lv_toggle_switch_layout`, `test_page_activation_memory` |
| PAGE-044 | `number_slider` is a writable number widget with a range and a step | A custom-page widget of `type` `"number_slider"` binds to a double or int leaf `topic` that it both shows and writes. [more](behavior-detail.md#page-044) | `test_number_slider_state`, `test_page_activation_memory` |
| PAGE-045 | A slider drag writes the snapped value, throttled, and a press that moves nothing writes nothing | A drag position maps linearly onto `[MinValue, MaxValue]` and is snapped to the step of `Decimals` anchored at `MinValue` (three steps of a tenth is exactly 0.3, so the number published is the number shown). [more](behavior-detail.md#page-045) | `test_number_slider_state`, `test_page_activation_memory` |
| PAGE-046 | A drag on a slider never navigates | The touch tracker is independent of LVGL and calls a horizontal drag a page swipe (and a vertical one a tier swipe). [more](behavior-detail.md#page-046) | `test_page_activation_memory` |
| PAGE-050 | Custom-page widgets adapt to their footprint | Every custom-page widget follows its own pixel size instead of assuming the standard 4x1. [more](behavior-detail.md#page-050) | `test_lv_key_value_layout`, `test_lv_adaptive_layouts` |
| PAGE-051 | A too-small cell shows a placeholder, never a rejected page | A custom-page widget whose cell (the declared span at the page's grid and the display's orientation) is below its kind's minimum size (`src/pages/widget_min_sizes.h`; the table is repeated in docs/nt4-api.md's "Minimum sizes" and `tests/scripts/test_min_sizes_doc.py` fails if the two differ). [more](behavior-detail.md#page-051) | `test_widget_size_guard`; golden images `size_*` |
| PAGE-052 | Custom-page readings can be formatted | A custom-page widget names `decimals` (an int 0-6, required for numeric, number bar, radial gauge and number slider) and may name `unit` (at most 7 bytes, appended to the reading; a longer one is rejected, never cut). [more](behavior-detail.md#page-052) | `test_lv_key_value_format` |
| PAGE-053 | Custom pages can have a portrait layout | A custom page's `portrait` member is either its own grid (each side 1-8) and then every widget has a `portrait` cell (`at` and `size`, no default). [more](behavior-detail.md#page-053) | `test_page_def_json`, `test_page_loader` |
| PAGE-054 | A readout widget shows as many rows as fit | The widget behind `fault_counts`, `imu_attitude`, `imu_motion`, `net_wlan0`, `net_eth0`, `can_fps`, `robot_info` and `mc_banks` is a title over label / value rows. [more](behavior-detail.md#page-054) | `test_lv_readout_layout`, `test_lv_readout` |
| PAGE-055 | The swerve library is detected at runtime | While a page that names a swerve source role (`Swerve`, `Field`) is on screen, the board holds a subscription to each library's module-states topic (CTRE, YAGSL, AdvantageKit); the first to receive a fresh value, after a short settle, becomes the source the page reads, the search is released and the page is rebuilt if it was built on another. Until then, and after an NT4 disconnect, CTRE's topics are read. | `test_swerve_source`, `test_swerve_page` |
| PAGE-056 | The robot can exclude built-in pages | A built-in page named in `/Canary/ExcludedPages` is not swipeable, listed or selectable, and is left at once if on screen; `Pre-Match` stays while there is nothing else to show. [more](behavior-detail.md#page-056) | `test_excluded_pages`, `test_swipe_tiers`, `test_active_page_decision` |
| PAGE-057 | Radio needs the Systemcore package | `Radio` is excluded until the package check finds the package, and again when a check finds it gone; the robot's list cannot bring it back. A check that settles nothing, or a dropped link, changes nothing. | `test_excluded_pages`, `test_pkg_version_client` |

## 3a. Connecting splash and device status

Before the first NT4 connection, and whenever a connection drops, the board shows the `Connecting`
page (a spinner, the servers it is trying, an attempt counter) instead of leaving a stale page up.
Firmware version and other device state live on the hidden `diagnostics` page.

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| CONN-001 | Boot shows the splash, not a stale page | `page_manager_init()` activates the built-in `Connecting` page (key `PAGE_MANAGER_CONNECTING_PAGE_KEY`, last in `kBuiltinPages`). [more](behavior-detail.md#conn-001) | `test_page_activation_memory`, `test_page_registry_static` |
| CONN-002 | The splash says what is going on | The title is "Connecting" until a connection has been up this power cycle, then "Reconnecting". One detail line under it. [more](behavior-detail.md#conn-002) | `test_lv_connection_splash_format`, `test_lv_connection_splash` |
| CONN-003 | Only the server being tried is shown | One server row: name and address of the network candidate being tried (`systemcore-usb0` 172.27.0.1, `systemcore-usb1` 172.26.0.1 or `dev-host-dhcp` `.2` of the board's own subnet). [more](behavior-detail.md#conn-003) | `test_lv_connection_splash_format`, `test_lv_connection_splash` |
| CONN-004 | While reconnecting the same single row is the locked server | Just after a connection drops the candidate is still locked, so the one row is that server; after 30 s without a connection the rotation resumes and the row follows the server being tried. The title stays "Reconnecting" and there is no countdown. | `test_lv_connection_splash_format`, `test_lv_connection_splash` |
| CONN-005 | Attempt counter | Under the rows. [more](behavior-detail.md#conn-005) | `test_lv_connection_splash_format`, `test_lv_connection_splash` |
| CONN-006 | A drop returns to the splash and stays there | When the connection drops the page manager switches to `Connecting` whatever page was up and whatever `/Canary/ActivePage` still holds. [more](behavior-detail.md#conn-006) | `test_active_page_decision`, `test_page_activation_memory` |
| CONN-007 | Diagnostics holds through connection changes | While the page opened from the System menu is on screen, the NT4 connection coming up or going down and the robot's page requests do not move it, however long it stays. [more](behavior-detail.md#conn-007) | `test_active_page_decision`, `test_page_activation_memory` |
| CONN-008 | The splash fits both orientations | In a landscape page (436x222) the spinner sits beside the title and each server row is "name ... address". [more](behavior-detail.md#conn-008) | `test_lv_connection_splash` |
| CONN-009 | The splash is not a swipe target | `Connecting` is never a swipe target nor counted by the page indicator (like `diagnostics` and `SafeAreaCalib`). | `test_swipe_tiers`, `test_page_activation_memory` |
| CONN-010 | Attempt count source | `nt4_connect_attempts()` increments in `begin_connect()` and is zeroed when a session opens. | `test_nt4_ws_lifecycle` (the real `networktables_ws.c` through the fake lwIP) |
| DEVST-001 | Diagnostics leads with the firmware | The `diagnostics` page rows are, in order, Firmware, Uptime, ID / USB IP, NT4 Status, NT4 Diagnostics, Network, Alerts Status (one column, one row each; portrait: the NT4 counters two rows tall). [more](behavior-detail.md#devst-001) | `test_page_registry_static` |
| DEVST-002 | Uptime text | Time since power-up in its two most significant units: `41s`, `7m 12s`, `2h 05m`, `3d 4h`; always short enough for its row. | `test_diagnostics_uptime` |
| DEVST-003 | The System menu names the running firmware | The line at the end of the System menu's list reads "Running firmware v<version> (<commit>)" (the same string as the diagnostics Firmware row). [more](behavior-detail.md#devst-003) | `test_lv_system_menu` |
| DEVST-004 | One version number | The firmware version is the repo-root `VERSION` file, read by CMake; the Board reports `v<version>` (`-dev` on a development build) and the git revision. [more](behavior-detail.md#devst-004) | `test_firmware_version` (built twice: development and release) |

## 4. Subscriptions

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| SUB-001 | Balanced refcounting | Every *granted* `nt4_subscribe()` is released exactly once when its holder leaves; a page visit never leaks or over-releases a slot. | `test_page_activation_memory` (subscription balance), `test_mounted_page`, `test_custom_page_replacement`, `test_subscriptions` |
| SUB-002 | Rejected subscribe never released | A widget whose subscribe was refused (set full) must not have its topic released on teardown — that would unsubscribe its other holder. | `test_page_activation_memory`, `test_mounted_page` |
| SUB-003 | Budget | `NT4_MAX_SUBSCRIPTIONS` slots; 12 permanent names (the common `/Canary/` inputs, the board's own device prefix, the `/CameraPublisher` prefix and `/DriverStation/ControlWord`; sent as their own subscription, SUB-005); the on-screen page gets 9 and two slots stay spare (cap 23). [more](behavior-detail.md#sub-003) | `test_page_activation_memory`; manual (S5/13 steady across soak, since raised to a cap of 23) |
| SUB-005 | Permanent and page subscriptions are separate | The permanent names (`/Canary/`, `/CameraPublisher`, the ControlWord) go out under subuid 1, once per connection; the page on screen's names under subuid 2. [more](behavior-detail.md#sub-005) | `test_subscriptions`; manual (wire messages, `networktables_ws.c`) |

## 5. NT4 connectivity

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| NT4-CONN-001 | Client role | Board always dials out as an NT4 client to port 5810; never hosts a server. | `test_handshake` |
| NT4-CONN-002 | Dead server detected | No WS pong within 3× the server ping interval (~90 s) drops the connection → diagnostics page (PAGE-005). | `test_ws_session` (the 90 s boundary, the clock wrap, and peer data restarting it), `test_nt4_ws_lifecycle` (the glue closes and retries at it); manual (the diagnostics page on a real stall) |
| NT4-CONN-003 | Values survive reconnect | Topic table is deliberately NOT cleared on reconnect; a reconnected session sees last-known values until the server republishes. | `test_topics` |
| NT4-CONN-004 | Timestamped publishes | Every published value carries a clock-synced server-time timestamp — never `0`, never a raw local read. | `test_clock_sync` |
| NT4-CONN-005 | Own-publish visibility | A lone board's `ActivePage` publish is mirrored locally (ntcore doesn't echo a client's own value back), so the topic reads what was swiped. | `test_nt4_ws_tx`, `test_page_activation_memory` |
| NT4-CONN-006 | Revision semantics | `nt4_revision()` bumps only on a brand-new topic or type-changing re-announce — never on value updates or on removal (an unannounce, NT4-CONN-010). Discovery scans are gated on it. | `test_topics` |
| NT4-CONN-007 | RNDIS receive contract | `tud_network_recv_cb()` returns true only for a frame actually queued; TinyUSB re-arms the OUT endpoint otherwise (regression: silent permanent receive wedge). Every queued frame gets exactly one `tud_network_recv_renew()` from `service_traffic()`; a full ring, a zero-length frame and an empty pbuf pool are refused. Pinned through the real `usb_netif.cpp` in `tests/netglue/test_usb_netif.cpp`. | `test_usb_netif`; manual (Systemcore soak) |
| NT4-CONN-008 | Transmit queue | All outgoing frames go through the transmit queue; `tud_network_xmit_cb()` assumes every ref is a queued frame. `linkoutput` queues without calling `tud_task()` (`ERR_MEM` when eight are waiting, `ERR_IF` over the MTU, `ERR_USE` while USB is not ready) and the queue is sent in order while TinyUSB can take a frame; pinned in `tests/netglue/test_usb_netif.cpp`. | `test_usb_netif` |
| NT4-CONN-009 | Failed TCP connect attempt | An immediate `tcp_connect()` error returns the client to retry state; the next dial is scheduled after the normal 2 s delay. | `test_transport_lifecycle` (failed-attempt state), `test_nt4_ws_lifecycle` (the glue aborts the pcb and retries) |
| NT4-CONN-010 | Unannounce evicts | A server `unannounce` (id AND name matching) frees the topic's slot and string[] pool entry, so announce/unannounce churn never fills the 256-topic table (`X` stays 0). [more](behavior-detail.md#nt4-conn-010) | `test_topics`, `test_announce` |
| NT4-CONN-011 | An `<anything>/options` string[] (and the registered topic, NT4-LAYER-002) is kept whole, within 16 x 31 bytes | Through the real binary-frame decoder, a string[] on a topic whose name ends in `/options` keeps every element in order (not just `mjpg:` ones). [more](behavior-detail.md#nt4-conn-011) | `test_option_list` |
| NT4-CONN-012 | The board can publish a retained string topic from a bounded pool | `nt4_publish_string_start/_set/_stop` share the dynamic publisher pool (9 slots, pubuids 110-118) with the bool publishers: the topic is declared `"type":"string"` with `{"retained":true}`. [more](behavior-detail.md#nt4-conn-012) | `test_page_activation_memory`; manual (wire declaration, reconnect re-declare) |
| NT4-CONN-013 | A publisher declaration that could not be queued is retried | A `publish` (or `unpublish`) the send path refused with `ERR_MEM` stays owed and is sent about 50 ms later, on the same connection; a send that can never succeed is logged once and not retried. The board writes no value before every fixed publisher is declared. The netglue transmit test drives it through the real glue. | `test_publisher_declare`, `test_nt4_ws_tx` |
| NT4-CONN-014 | A reconnect forgets the previous session's topic ids | When the session ends, every topic keeps its name and last value but loses its id, so an id the new server reuses for another topic feeds only that topic, never the earlier one (pinned `/Canary/` topics included); a re-announce restores the id. | `test_topics`, `test_nt4_ws_lifecycle` |
| NT4-CONN-015 | The lone board | After 3 s of a connection with no other board's `Status/Info`, a board publishes `/Canary/Status/*` and `/Canary/ActivePage`; it withdraws them when another appears. | `test_nt4_solo`, `test_nt4_ws_tx` |
| NT4-CONN-016 | A reused topic id goes to its new topic | When the server announces an id that another entry still holds (no unannounce comes for a topic the board only published, and a pinned entry refuses one), that entry loses the id and keeps its name and value. | `test_topics` |
| NT4-CONN-017 | The board hears its common status topics removed | The names-only device watch also covers `/Canary/Status/`, so the server unannounces what a lone board withdraws. Without it, the server later leaves a new topic unannounced to that board. | `test_nt4_ws_tx` |
| NT4-RX-001 | A long string or raw value costs only itself | A string value of `NT4_STRING_VALUE_MAX` (128) bytes or more, or a raw value over 128 bytes, is dropped and counted (`oversize_values`, `O` in the diagnostics line). [more](behavior-detail.md#nt4-rx-001) | `test_binary_frame`, `test_msgpack` |
| NT4-RX-002 | A value of an unsupported type costs only itself | A record whose type has no decoder (float, numeric arrays, ...) is stepped over whole (`nt4_msgpack_skip()`, nested arrays and maps included) and counted (`unsupported_values`, `N` in the diagnostics line). [more](behavior-detail.md#nt4-rx-002) | `test_binary_frame`, `test_msgpack`, `test_nt4_ws_rx` (a mismatched record in a whole and in a streamed frame) |
| NT4-RX-003 | A binary frame larger than the receive buffer is decoded record by record | A binary WebSocket frame that cannot fit in `s_rx` is no longer skipped whole: the whole records at the front of the buffer are decoded and consumed as bytes arrive. [more](behavior-detail.md#nt4-rx-003) | `test_binary_frame` (prefix decoding), `test_ws_session` (the session's streaming mode), `test_nt4_ws_rx` (the glue streams it through the fake lwIP, in 1460-byte and tiny segments) |
| NT4-ROUTE-001 | A module can take topics away from the table | A registered router (`nt4_router.h`) classifies every announced name: a claimed topic (the page loader's `/Canary/Pages/<key>`) never takes a table slot. [more](behavior-detail.md#nt4-route-001) | `test_router` |
| NT4-RX-004 | Long published strings are not dropped | `nt4_publisher_send_string()` publishes a string of up to `NT4_STRING_PUBLISH_MAX` (600) bytes, so a full-length debug line reaches the log topic (it was silently dropped over 210 bytes). [more](behavior-detail.md#nt4-rx-004) | `test_ws_frame` (in-place frame); manual (a full-length string through `send_string_value()` has no glue test) |

## 5b. NT4 layering

| ID | Behavior | Spec | Tests |
|----|----------|------|-------|
| NT4-LAYER-001 | The WebSocket and NT4 client is general | Nothing under `src/ws_session/` or `src/nt4/` includes a `canary_nt4/` or `identity/` header or names Canary, in code or comments (the `CANARY_*` build macros aside). | review: a Python check (`tests/scripts/`, the module boundary file), run by `run-tests.py` and CI; the link checker scans only C/C++ tests |
| NT4-LAYER-002 | The decoder keeps whole the string[] topics it is told about | The topic registered with `nt4_binary_frame_keep_whole()` keeps every element, as a `<base>/options` list does; any other string[] keeps its `mjpg:` elements. Canary registers `/Canary/ExcludedPages`. | `test_excluded_pages`, `test_option_list` |
| NT4-LAYER-003 | The publishers take the application's topics through one client | An application registers callbacks for a session opening and closing, declarations, polls and log lines, and publishes under its own pubuids. With none registered, only the widgets' publishers go out. Canary's status topics, lone-board names and device watch are one such client. | `test_nt4_publisher_client` |
| NT4-LAYER-004 | The general client takes little from the project | Beside its own modules, lwIP, the Pico SDK and the C library, it includes only `debug_log.h`, `compiler_attrs.h`, `cstr_copy.h`, `lwip_tcp_close.h`, `network/tcp_queue.h` and `tusb.h`. | review: a Python check (`tests/scripts/`, the module boundary file), run by `run-tests.py` and CI; the link checker scans only C/C++ tests |

## 6. Custom pages (robot-published, `/Canary/Pages/<key>`)

One NT4 string topic per page, its value the page's JSON definition (section 6a).
`src/pages/page_loader.cpp` holds them; `Status/Pages` reports every key's result.

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| LOADER-001 | A definition becomes a page, live | A valid value on `/Canary/Pages/<key>` becomes a registered custom page at once (no publish order, nothing to wait for), selectable by key like a built-in. [more](behavior-detail.md#loader-001) | `test_page_loader` |
| LOADER-002 | Bad updates and unchanged republishes | A definition that fails to parse is reported as `path: reason`; if the key had a good version it stays on screen, and the status adds `(previous kept)`. [more](behavior-detail.md#loader-002) | `test_page_loader` |
| LOADER-003 | Pages change in place | A changed definition of the page on screen rebuilds it in place on the main loop (never in the receive path), at most every 500 ms, the latest definition winning. [more](behavior-detail.md#loader-003) | `test_page_loader`, `test_custom_page_replacement`; manual (on hardware, against a real server) |
| LOADER-004 | Pages go away | Publishing `""` removes a page at once (its key stays, with a status saying so). An unannounced page stays for a 2 s grace period, so a publisher restarting keeps it, then goes, key and all. [more](behavior-detail.md#loader-004) | `test_page_loader`, `test_custom_page_replacement` |
| LOADER-005 | Limits and bad topics are reported | At most 8 pages (a 9th is reported as not shown, and fits once one goes). [more](behavior-detail.md#loader-005) | `test_page_loader` |
| LOADER-006 | The definition is exactly what is drawn | The custom tier is ordered by `order`. [more](behavior-detail.md#loader-006) | `test_page_loader` |
| LOADER-007 | Visible pages never share an `order` | Two visible custom pages with the same `order` would make the swipe target ambiguous, so the first by key keeps its place and the other is held but not registered (not a swipe target, not selectable). [more](behavior-detail.md#loader-007) | `test_page_loader` |
| LOADER-008 | A preset names no topic | The kinds `battery`, `eth0_ip`, `wifi_ip`, `team_number`, `radio_ssid`, `code_running`, `ds_connected`, `fms_connected`, `alert_count`, `usb_ok`, `rsl_ok`, `io_ok`, `i2c_ok`, `display_ok`. [more](behavior-detail.md#loader-008) | `test_page_loader`, `test_page_def_json` |

## 5a. More than one Board

[ADR 0020](../adr/0020-several-boards-on-one-robot.md); the rules are in
[the NT4 API](../nt4-api.md#more-than-one-canary).

| ID | Behavior | Expected | Tests |
| --- | --- | --- | --- |
| MULTI-001 | Two Boards on one host | Each enumerates with its own MAC and subnet, connects, and shows the page asked of it; swiping one does not move the other. | manual |
| MULTI-002 | A swipe is the board's own | A swipe on one of several boards changes only its screen, survives a dropped connection, and ends when the request for that board changes. | `test_page_requests` |
| MULTI-003 | A board's own value overrides | A non-empty `/Canary/Devices/<id>/` `ActivePage`, `AccentColor` or `RenderOrientation` beats the common topic; `""` falls back. | `test_accent_color_feed`, `test_page_requests`, `test_render_orientation_feed` |
| MULTI-004 | Pages for one board | `/Canary/Devices/<id>/Pages/<key>` loads on that board only, replaces a common page with the same key (reported `device/<key>`) and wins an order clash. | `test_custom_page_replacement` |
| MULTI-005 | Device ID | Derived from the chip's unique id: the same ID, MAC address and `/29` subnet on every boot. | `test_device_identity` |

## 6a. Page definitions (JSON, page schema version 1)

The format a robot program publishes as `/Canary/Pages/<key>` (NT4 API version 2), parsed by the pure
`src/pages/page_def_json.c` and described by `docs/nt4-pages.schema.json`; both are checked against
the shared corpus `tests/data/pages/`. The page loader that uses it arrives in a later phase.

| ID | Behavior | Expected | Tests |
|---|---|---|---|
| PAGEDEF-001 | Strict JSON | RFC 8259 only: a malformed document, trailing data, a bad escape, a lone surrogate, a control character, `\u0000` or invalid UTF-8 is rejected with a code and the path it is at. [more](behavior-detail.md#pagedef-001) | `test_page_def_json` |
| PAGEDEF-002 | Structure | An unknown member (`"decimal"`), a member repeated in one object, a value of the wrong JSON type (including `null`), or a missing required page member (`version`, `order`, `landscape`, `portrait`, `widgets`). [more](behavior-detail.md#pagedef-002) | `test_page_def_json` |
| PAGEDEF-003 | Widget kinds and their fields | `type` is one of the public kinds (docs/nt4-api.md's per-kind table lists them); a board-only kind is `builtin_only`, anything else `unknown_kind`. [more](behavior-detail.md#pagedef-003) | `test_page_def_json` |
| PAGEDEF-004 | Values | Integers only where integers go (`2.0` is `not_integer`) and within their ranges (huge values saturate, never wrap); strings within their UTF-8 byte limits (topic 63, label 31, unit 7). [more](behavior-detail.md#pagedef-004) | `test_page_def_json` |
| PAGEDEF-005 | Layouts | `"portrait": "same"` forbids per-widget portrait blocks; a portrait grid requires one on every widget; every cell lies inside its grid and no two widgets share one. [more](behavior-detail.md#pagedef-005) | `test_page_def_json` |
| PAGEDEF-006 | Equivalent documents parse identically | Pretty-printed, minified and key-reordered forms of one page give byte-identical parse results (`memcmp`), which is what lets the loader ignore an unchanged republish. | `test_page_def_json` |
| PAGEDEF-007 | Robustness | Thousands of deterministic mutations of every valid corpus page (byte flips, insertions, deletions, truncations) never crash the parser, never read past the given length. [more](behavior-detail.md#pagedef-007) | `test_page_def_mutation` |
| PAGEDEF-008 | Page key | 1 to 31 bytes of valid UTF-8, no `/`, no character an NT4 name cannot hold, not starting with `Cam:` (reserved for camera pages). | `test_page_def_json` |
| PAGEDEF-009 | Schema and parser agree | Every valid corpus page validates against `docs/nt4-pages.schema.json` and parses. [more](behavior-detail.md#pagedef-009) | review: a Python check (`tests/scripts/`, the page schema file), run by `run-tests.py` and CI; the link checker scans only C/C++ tests |

## Field rendering

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| FIELD-001 | Strip-clipped primitives | Field line/triangle rasterization produces pixel-identical output with small render strips and a full-height draw buffer. | `test_lv_field` |
| FIELD-002 | Re-fit loop is bounded | Fitting the map image to the widget repeats while resizing it keeps asking for another pass. [more](behavior-detail.md#field-002) | `test_lv_field` |

## 7. Alerts (Systemcore diagnostics hub)

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| ALERT-001 | Port-1740 protocol | Greeting mandatory; frames decode per the reverse-engineered spec. Port 1740 is the Driver Station's channel: only the System menu's explicit restart/reboot request uses it, never the alerts. | `test_alerts_protocol` |
| ALERT-002 | Table semantics | Active/clear lifecycle, dedup, bounded table. | `test_alerts_table` |
| ALERT-003 | Empty state | List shows "No active alerts" placeholder when the table is empty. | `test_lv_alerts_list` |
| ALERT-004 | Alerts come from the hub, never from port 1740 | The alerts are the diagnostics hub's `/Netcomm/Alerts/<group>/<level>/<id>/{active,text}` topics, one entry per alert from its two topics; a new subscription reuses the entries, a snapshot drops what the hub no longer has, and an interrupted one keeps what was known. The board never polls TCP 1740, which would replace a real Driver Station's connection. | `test_alerts_hub` |
| ALERT-005 | Hub frames feed the alerts table | Announces (names up to 80 characters), un-announces and value records for alert topics reach the table, and a retyped or unrelated record never desyncs the records after it. | `test_systemcore_diag_protocol`, `test_hub_client` (an announce and its values through the glue) |
| ALERT-006 | A removed local entry leaves no stale hub topic | When the board removes its own alert entry (the package alert) and forgets the hub topics pointing at that slot, a later un-announce or value for those topics never touches the alert the slot holds next. | `test_alerts_hub` |

## 7a. Page builder package version (Systemcore)

The page builder package (IPK, `ipk/`) is installed on the Systemcore this board is attached to and
serves its own `/version.json`; the board compares it with its firmware version and raises a
standard alert (`src/pkg_version/`). The lwIP client (`pkg_version_client.cpp`) is host-tested
against a fake lwIP (`tests/netglue/test_pkg_version_client.cpp`). The hub publish in
`systemcore_diag_pkg_alert.cpp` is not.

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| PKGVER-001 | Semantic version comparison | `X.Y.Z` (an optional leading `v`; a `-` or `+` suffix such as `-rc.1` is ignored) compares as a major mismatch (different major), a minor mismatch (same major, different minor or patch) or a match. Strict semantic versioning: no special rule for 0.x. Anything else does not parse. | `test_pkg_version` |
| PKGVER-002 | Reading the package's version | Only a 2xx response whose body has a plain string `"version"` that fits is a version. A complete answer that is not the package's (a non-2xx status such as a 404 or a redirect, which `HttpGet` ends as `kHttpError` with that status before any body byte, whereas bytes that are not HTTP at all, `kHttpError` with status 0, change nothing; or a whole body with no or a non-string or escaped version) means "not installed"; anything that may merely be cut short (empty, a partial head, a body shorter than its `Content-Length`, which `HttpGet` ends as `kTruncated`, a chunked body, which it also ends as `kTruncated` because it does not decode the framing, or a version string cut off) is unknown and changes nothing, so a transfer that ends early never clears the alert. | `test_pkg_version`, `test_pkg_version_client` |
| PKGVER-003 | The alert | No package, matching versions or an unreadable version: no alert. A minor or patch difference is a low alert and a major difference a medium one, with text that always fits the 80-byte alert text. | `test_pkg_version` |
| PKGVER-004 | Publishing it on the hub | The alert is the standard `/Netcomm/Alerts/Canary/<level>/page-builder-version.<board id>/{active,text}` pair (the id carries the board's own unique id, so two boards never share a topic), published with NT4 `publish`/`unpublish` messages (a JSON array) and value messages `[pubuid, timestamp, type, value]` whose timestamp is in the hub's own time base, measured with an NT4 time exchange on that connection, and never 0. | `test_pkg_version` |
| PKGVER-005 | Keeping the hub in step | A new alert is published; only a changed text sends only the text; a level change unpublishes the old pair and publishes the new one in one step; a cleared alert is only unpublished; a new hub connection publishes again. | `test_pkg_version` |

## Systemcore diagnostic hub

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| SYSDIAG-001 | Hub scheduling | Connect only while the primary NT4 client is connected; retry after 3 s; a connect that is never answered, or a hub that accepts and never answers the upgrade, is dropped 10 s after the connect began and retried; keep connecting/HTTP/open states callback-driven. [more](behavior-detail.md#sysdiag-001) | `test_systemcore_diag_schedule`, `test_hub_client` (the glue connects only while the main link is up, retries after 3 s, and drops an unanswered connect and an unanswered upgrade at 10 s) |
| SYSDIAG-002 | CAN status snapshot | Per-bus CAN-FD/CAN 2.0 mode is shown only when its `canbusinfo` flag is known. [more](behavior-detail.md#sysdiag-002) | `test_systemcore_diag_protocol` |
| SYSDIAG-003 | CAN widget readouts | On the Overview CAN widget a bus whose health is unhealthy shows `ERR` in the danger color in place of its utilization (text, not only color) and returns to a normal readout when it recovers. [more](behavior-detail.md#sysdiag-003) | `test_lv_can_status`, `test_lv_can_status_format` |
| SYSDIAG-004 | CAN mode flags are per bus | An unknown `canbusinfo` CAN-FD flag on one bus leaves only that bus without a mode (and so without utilization); every later bus with a known flag still shows its mode and utilization. [more](behavior-detail.md#sysdiag-004) | `test_systemcore_diag_protocol` |
| SYSDIAG-005 | Hub drift check | A classic CAN bus's utilization is the first `canbusutil` component only (the hub's second one is exactly first/100 there; an FD bus adds both). [more](behavior-detail.md#sysdiag-005) | `test_systemcore_diag_protocol` |
| SYSDIAG-006 | The hub reports whether robot code is running | `/Netcomm/Status/HasUserCode` is one of the hub topics the board tracks (a boolean, wire type 0): its value follows the robot program starting and stopping. [more](behavior-detail.md#sysdiag-006) | `test_systemcore_diag_protocol`, `test_topics`; manual (hub mirror on the board) |
| SYSDIAG-007 | CAN widget on a custom page | A custom page can place the CAN widget with `type` `"can_status"` (any `size` from 1x1 to 8x8; 8x2 suits the full readout); `topic` is forbidden for it. [more](behavior-detail.md#sysdiag-007) | `test_lv_can_status_layout`; golden images `can_*` |
| SYSDIAG-008 | Hub readout topics are subscribed only while a widget needs them | Apart from the core topics (the `Overview`, `System` and `Factory` pages', subscribed for the whole session), each hub topic group (power, IO link, CAN fault counters, IMU, network, CAN fps, robot, console, motor-controller banks). [more](behavior-detail.md#sysdiag-008) | `test_hub_demand`, `test_hub_client` and `test_hub_status_requests` (a widget read on the wire), `test_systemcore_diag_protocol` |
| SYSDIAG-009 | A CANivore widget on a custom page | A custom page can place one CANivore with `type` `"canivore"` (`label` required: the CANbus name, shown as the title; `topic` forbidden). The board reads the hub's `/diagnostics/can<N>` counters, picks the interface the name matches (a name of the form `can5`) or else the lowest one the hub has sent, and shows an estimated utilization (frame and byte deltas against a 1 Mbit/s / 10 Mbit/s FD frame model), the frame rate, `ERR` in the danger color for 5 s after an error or drop counter rises, and `--` until two updates have arrived. [more](../nt4-api.md#canivore) | `test_canivore`, `test_lv_canivore_status`, `test_systemcore_diag_protocol` |
| SYSDIAG-010 | The CANivore widget follows its footprint | The widget shows its title, the reading and the frame rate when there is room, drops the frame rate and then the title as the widget shortens, uses the small font when narrow, and shows one health LED when too small for text (min 20 x 20). | `test_lv_canivore_status_layout` |
| SYSDIAG-011 | What the Systemcore told the Board is forgotten when the Systemcore goes away | While the NT4 link is down, and after it comes back (the same Systemcore or another one, Candidate rotation), the Board shows nothing it learned from the earlier **Systemcore session**: the phone-home addresses (the Factory page's WiFi and Eth IPs), the radio reading, the USB hub and I2C readings, the WiFi access point, and the board never polls a radio address taken from an earlier session. The phone-home query goes out within 100 ms of a new session. The alerts table is kept on purpose (the next snapshot replaces it), and so is the Package alert. | `test_systemcore_session` |
| SYSDIAG-012 | The hub link rides out a full send buffer | A send the TCP send buffer refuses (`ERR_MEM`) on the hub link is owed, not a failure: the upgrade request, each core subscribe (the open burst resumes where it stopped, a topic the hub accepted is never sent twice), an on-demand subscribe or let-go, the alerts subscribe, the keepalive ping and each step of the package alert are tried again about 50 ms later (the next poll for the cold ones) and the link stays open on its one connection. Only a hard error closes it. The same rule runs under the Robot program's connection (`NT4-CONN-013`); it belongs to the shared **WebSocket session** (`ws_session_settle()`). | `test_hub_client` (every write of the hub's traffic refused in turn), `test_hub_demand` (an owed on-demand topic retried), `test_ws_session` (the session's owed-send rule) |

## 8. Debug log

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| LOG-001 | Two channels | Primary = blocking UART + UDP + the `Status/DebugLog` NT4 topic (low-frequency events only); trace = UDP queue only (anything frequent, including the raw-value hex dumps). [more](behavior-detail.md#log-001) | `test_debug_log` |
| LOG-002 | UDP transport independent | UDP logging works regardless of NT4 connection state and never blocks the loop. | `test_debug_log`; manual (udp-log-listen) |
| LOG-003 | No hot-path primary logging | `debug_log_linef()` never called per-item in a hot path (8 ms/line UART + NT4 republish; once-per-topic stalled a keepalive in the field). | review convention |
| LOG-004 | Raw-value hex dump | A raw/struct topic is hex-dumped on the trace channel for its first value and then at most once per second per topic, with the count of updates in between. [more](behavior-detail.md#log-004) | `test_topics` |

### Release builds (the firmware that is distributed)

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| REL-001 | A release build carries no debug-log text | With `CANARY_RELEASE=1` (`scripts/build.py --release`) `debug_log_linef()`, `debug_log_trace_linef()`. [more](behavior-detail.md#rel-001) | `test_debug_log_release` (linked with no log code at all) |
| REL-002 | The release image is checked for leftover log text | `scripts/check-release-image.py` reads the staged `.uf2` (payloads joined in address order, so a string straddling two blocks is found). [more](behavior-detail.md#rel-002) | manual / python: the release-image unit tests under `tests/scripts/` (run by `run-tests.py`, not CTest); the check itself runs on every release build |
| REL-003 | `build.py --release` builds and stages only what is distributed | Uses its own `build-release/` (the dev `build/` is untouched), `-DCANARY_RELEASE=ON`, Release type, no binary-info strings. [more](behavior-detail.md#rel-003) | manual (`python scripts/build.py --release`, then `report-memory.py --build-dir build-release`) |
| REL-004 | A release image's boot trace carries codes, not labels | In a release image `boot_trace_mark("label")` records a code `(BOOT_TRACE_FILE_ID << 16) \| __LINE__` and does not store the label; the post-mortem USB manufacturer string reads `mk<file>:<line>`, decoded by `scripts/boot-trace-decode.py`. [more](behavior-detail.md#rel-004)  | `test_debug_log_release`; python: the decoder's unit tests under `tests/scripts/` (run by `run-tests.py`) |
| REL-005 | A release image carries no build-machine paths | A release build maps the checkout, build, SDK and home directories away (`-ffile-prefix-map`, set in `CMakeLists.txt` before LVGL and the SDK are added, so it reaches them too). [more](behavior-detail.md#rel-005) | manual / python: the release-image unit tests under `tests/scripts/`; the check itself runs on every release build |

## 9. Display / drivers

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| DISP-001 | CO5300 column-256 window split | `flush()` and `blit()` (via `co5300::plan_windows()`) split any window crossing column address 256 (panel drops the first column otherwise). | `test_co5300_pixel_ops` |
| DISP-002 | Pixel format ops | Per-driver byte order/pixel transforms correct. | `test_co5300_pixel_ops`, `test_st7789_pixel_ops` |
| DISP-003 | Touch gestures | Press/release → tap (under 24 px of movement), or an axis-dominant swipe that is either a drag of at least 80 px or a fast flick (at least 40 px, at 300 px/s or more, within 300 ms). [more](behavior-detail.md#disp-003) | `test_touch_gesture` |
| DISP-004 | IMU orientation | Orientation classification drives LVGL auto-rotate (→ PAGE-009), unless `/Canary/RenderOrientation` pins an orientation (→ DISP-016..019). | `test_imu_orientation` |
| DISP-005 | I2C bus safety | Only `i2c_*_timeout_us()` variants; a held bus is reported via `take_bus_error()` and recovered by `canary_board_poll()` — never a frozen board. A single FT3168 NACK is normal. | manual |
| DISP-006 | Cross-core panel writes | Anything writing the panel off core0 goes through `canary_board_blit()`'s bus lock (camera decoder is the only such writer). | review convention |
| DISP-007 | AMOLED address-window alignment | Starts and inclusive spans are rounded so both axes begin and span an even number of pixels. | `test_display_window_ops` |
| DISP-008 | LCD address-window mapping | CASET receives logical X, RASET receives logical Y; the 34-pixel column offset follows the narrow axis for all rotations. | `test_display_window_ops` |
| DISP-009 | Screen on / dim / off policy | The screen is on unless a rule in the table in `display_power_policy.h` says otherwise: robot enabled + moving dims after 15 s. [more](behavior-detail.md#disp-009) | `test_display_power_policy`, `test_board_display_power`, `test_page_activation_memory` |
| DISP-012 | Robot state from the ControlWord | "Enabled" is the enable bit with a driver station attached and no e-stop; FMS attachment is reported separately; a missing or short value is an unknown, not-enabled robot. | `test_robot_state` |
| DISP-013 | Screen output | The policy's level becomes panel commands: darker is a ramp of 5% per 50 ms, brighter is one instant command. [more](behavior-detail.md#disp-013) | `test_board_display_power` |
| DISP-014 | ControlWord feed | The board subscribes to `/DriverStation/ControlWord` once (a permanent subscription that shares a slot with the FMS page) and passes the decoded robot state to the screen policy at most every 250 ms. [more](behavior-detail.md#disp-014) | `test_robot_contact`, `test_display_power_feed` |
| DISP-010 | Motion detection | A sample counts as motion by either of two rules, regardless of the sensor's configured range. JUMP: it differs from the previous sample by about 0.12-0.2 g or more (a lift, knock or turn). [more](behavior-detail.md#disp-010) | `test_imu_motion`, `test_board_display_power` |
| DISP-011 | Burn-in pixel shift | The page content is nudged at most 2 px, one orbit step every 2 minutes, so lit pixels do not stay on the same pixels for hours. | `test_display_pixel_shift`, `test_page_activation_memory` |
| DISP-015 | Retired: double tap | `status: superseded-by:TOUCH-001`. The double tap is gone: every tap is reported at once as a plain tap, and the diagnostics page is reached from the System menu. [more](behavior-detail.md#disp-015) | retired |
| DISP-016 | Render orientation value | `/Canary/RenderOrientation` is one of `dynamic`, `landscape`, `portrait`, `landscape-flipped`, `portrait-flipped` (exact, case-sensitive); an invalid, empty or absent value is `dynamic`. | `test_render_orientation` |
| DISP-017 | Override rotation | A pinned orientation maps to the matching AMOLED164 rotation (the strings are the rotation names); `dynamic` pins none. | `test_amoled164_mappings` |
| DISP-018 | Render orientation feed | The orientation is read from `/Canary/RenderOrientation` and the board is told only when the resolved value changes (a repeat, or `dynamic` when already dynamic, is not re-applied). [more](behavior-detail.md#disp-018) | `test_render_orientation_feed` |
| DISP-019 | Override on the board | Setting a pinned orientation turns the AMOLED164 display at once (no debounce) and the IMU stops changing it (motion/wake still work). [more](behavior-detail.md#disp-019) | manual (AMOLED164 + NT4 client) |
| DISP-020 | Robot-contact lock: the board is read-only while the robot is enabled | `RobotContactLock` (`src/robot_contact/robot_contact_lock.h`) is locked exactly while a known ControlWord says the robot is enabled (DS attached, not e-stopped). [more](behavior-detail.md#disp-020) | `test_robot_contact_lock`, `test_robot_contact` |
| DISP-021 | Robot-contact lock: the board starts no request to the robot while locked | While locked, every robot-bound request (the Systemcore control request, the network BOOTSEL request, the periodic phone-home, radio, package check and status GETs, the saved-log fetch) waits behind `robot_contact::may_contact_robot()`. NT4 values (`Status/*`, the debug log, the active page) keep flowing. [more](behavior-detail.md#disp-021) | `test_systemcore_control_client` (the port-1740 request), `test_hub_phonehome` (the phone-home query), the gate tree scan in tests/scripts (every connection opener asks the gate; nothing under src/nt4/ includes the lock module, so NT4 values are never held back); manual (the System menu actions, the network BOOTSEL request and the radio query) |
| DISP-022 | Robot-contact lock: actions are unavailable while locked | A tap on a toggle or command button, a drag on a number slider, and a Selectable's picker (open picker closes) do nothing while locked, exactly like an unsynced clock. [more](behavior-detail.md#disp-022) | `test_system_menu_state`, `test_page_activation_memory` |
| DISP-023 | AMOLED164 flush strips go out from two driver buffers | Every flush is copied out of LVGL's one render buffer into one of two driver strip buffers, alternating; LVGL gets its buffer back at once, and the next strip is never copied into the buffer a DMA transfer is still reading. | `test_strip_buffers`; manual (all four orientations, AMOLED164) |
| DISP-024 | Robot-contact lock: touch is off and a pulsing border shows | While locked, the board ignores all touch: swipes, long presses, taps on widgets, the hold ring. While the robot is known to be enabled (a connected link, not the splash and not the unknown-state grace), a pulsing accent-colored border frames the panel, following its rounded corners and full height in both orientations (it keeps pulsing, never fully dark), until the lock lifts, when touch works again at once. The System menu and diagnostics page close once the robot is known to be enabled. Page changes over NT4 still work; the border is up on camera pages too. [more](behavior-detail.md#disp-024) | `test_lv_robot_enabled_border_format`, `test_lv_robot_enabled_border` (geometry, corners, portrait; the touch and menu behavior is FLOW-009) |

## 10. Boot, watchdog, USB

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| BOOT-001 | Watchdog post-mortem | A hang/crash reports its location through the USB manufacturer string (visible in host dmesg). | manual (hang-forensics skill) |
| BOOT-002 | RNDIS is configuration #1 | Windows enumerates without Code 28 (Linux is unaffected — Linux-only testing can miss this). | manual (validate-usb-ethernet) |
| BOOT-003 | Remote BOOTSEL | A client writing `/Canary/BootselMode` `true` reboots the board into the bootloader over NT4 (the board only subscribes to the topic; it publishes nothing). | manual (trigger-bootsel, used this session) |
| BOOT-004 | Network candidate rotation | Board cycles USB-Ethernet candidates until one links; NT4 follows the candidate that wins (`nt4_server_ip()` changes with it — see CAM-DISP-012). A locked candidate without a connection for 30 s is released and the cycling resumes with the next one; a reconnect inside that time restarts the count. | `test_usb_netif` (each candidate applied to the netif and NT4, then locked); manual (a real host's link coming up) |
| BOOT-005 | Boot marks feed the watchdog | During boot every `boot_trace_mark()` feeds the 4 s watchdog, so each boot stage gets its own allowance rather than the whole boot sharing one. [more](behavior-detail.md#boot-005) | `test_boot_trace_policy` |
| BOOT-006 | A stale BootselMode `true` is ignored | A `true` already on the server when a connection opens (inside the first 2 s, `kConnectGraceMs`) is stale and does not reboot the board, however long it stays `true`. [more](behavior-detail.md#boot-006) | `test_bootsel_trigger_policy` |

## 11. Performance invariants

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| PERF-001 | Generation-gated polling | A widget's `poll()` reads a topic only when `nt4_value_generation_ref()` moves; per-iteration code uses `nt4_is_connected()`, not `strcmp(nt4_status(), ...)`. | review convention; manual (`loop:` line) |
| PERF-002 | Hot code in SRAM | Per-iteration code listed in `ld/default_text_excludes.incl.in`; watch `XIP misses/s` on the once-per-second `loop:` line. | manual |
| PERF-005 | Memory low-water marks on the `loop:` line | The once-per-second `loop:` line ends with `heapmin=NNNN lvmax=NN%`: the lowest free C heap (the main-SRAM headroom at runtime) and LVGL's pool peak. [more](behavior-detail.md#perf-005) | manual (`loop:` line) |
| PERF-003 | Draw callbacks per-redraw | Custom LVGL `draw()` queues only calls intersecting `_clip_area`; geometry computed once per redraw, not per strip. | review convention |
| PERF-004 | LVGL pool headroom | Page activation never exhausts `LV_MEM_SIZE` (the boot-hang regression class). | `test_page_activation_memory` |

## 12. Radio (FRC radio VH-109 WiFi link stats)

All rows below are covered by `src/radio/radio_status_parser.c` (pure, host-tested); the lwIP HTTP
transport (`radio_client.cpp`) that feeds it real bytes is host-tested separately against a fake
lwIP (`tests/netglue/test_radio_client.cpp`).

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| RADIO-SHOW-001 | Never an old or empty reading | With no current reading (no answer yet, the last request failed, the Systemcore session ended, or nothing had asked for 5 s) `Reachable` is `No`, every other row is `--` and the bandwidth bar is empty. While the Robot-contact lock stops polling (DISP-021), the last reading stays up. | `test_radio_client`, `test_nt4_numeric_gauges` |
| RADIO-PARSE-001 | Real captured body: top-level fields | `status`, `version`, `teamNumber` parse correctly. | `test_radio_status_parser` |
| RADIO-PARSE-002 | Real captured body: band24 fields | `ssid`, `isLinked`, `dataAgeMs`, `bandwidthUsedMbps` parse correctly. | `test_radio_status_parser` |
| RADIO-PARSE-003 | Real captured body: band6 detected | `networkStatus6`'s presence is recorded even though this bench capture's band6 is otherwise sparse. | `test_radio_status_parser` |
| RADIO-PARSE-004 | Linked band, full numeric fields | signal/noise/SNR/rx-rate/tx-rate/bandwidth/data-age all parse to their real values, not just the bench capture's zeros. | `test_radio_status_parser` |
| RADIO-PARSE-005 | `bandwidthUsedMbps` on both bands | Parses independently per band; a value above the widget's 5 Mbps ceiling is preserved unclamped (clamping is the widget's job, not the parser's). | `test_radio_status_parser` |
| RADIO-PARSE-006 | Empty object `{}` | Parses OK; every `have_*` flag stays false rather than defaulting to present. | `test_radio_status_parser` |
| RADIO-PARSE-007 | Insignificant whitespace | Spaces/tabs/newlines between tokens don't affect the parse. | `test_radio_status_parser` |
| RADIO-PARSE-008 | Unknown and secret fields | An unrecognized field (a future firmware addition) and a secret (`hashedWpaKey`) are both skipped without corrupting neighboring fields; the secret is never captured into the struct at all. | `test_radio_status_parser` |
| RADIO-PARSE-009 | Wrong-typed top-level field | A field whose value isn't the expected JSON type is skipped without desyncing the parse of the fields after it. | `test_radio_status_parser` |
| RADIO-PARSE-010 | Wrong-typed field inside a band object | Same tolerance nested one level down — the field itself isn't captured, but its band-object siblings still are. | `test_radio_status_parser` |
| RADIO-PARSE-011 | Body truncated mid-string-value | Returns `INCOMPLETE`, not `ERROR` — feed more and retry. | `test_radio_status_parser` |
| RADIO-PARSE-012 | Body truncated mid-object | Same: `INCOMPLETE`. | `test_radio_status_parser` |
| RADIO-PARSE-013 | Malformed JSON (not an object, or garbage) | Returns `ERROR`, distinct from `INCOMPLETE` — never returned by the real client, which always parses a whole body. | `test_radio_status_parser` |
| RADIO-PARSE-014 | Empty input (0 bytes) | Returns `INCOMPLETE`, not `ERROR`. | `test_radio_status_parser` |
| RADIO-PARSE-015 | String value longer than the fixed buffer | Truncates silently at `RADIO_STATUS_STRING_MAX - 1` bytes rather than failing the whole parse. | `test_radio_status_parser` |
| RADIO-PARSE-016 | Backslash escape sequences (`\"`, `\t`, ...) | Decode correctly in string values. | `test_radio_status_parser` |
| RADIO-PARSE-017 | Hostile deep nesting (arrays/objects ~1400 levels) in unknown or band values | Returns `ERROR` once nesting exceeds 8 levels, without recursing further (stack is 4 KB). | `test_radio_status_parser` |
| RADIO-PARSE-018 | Modest nesting inside unknown members | Still parses; later members are read normally. | `test_radio_status_parser` |
| RADIO-ADDR-001 | Radio address derived from eth0 | `10.TE.AM.2` (the Systemcore's own eth0 address) → `10.TE.AM.1` (the radio), for more than one team number — not a hardcoded split. | `test_radio_status_parser` |
| RADIO-ADDR-002 | eth0 address not on the FRC `10.x.x.x` segment | Rejected, nothing written to `out`. | `test_radio_status_parser` |
| RADIO-ADDR-003 | Malformed eth0 address string | Wrong octet count, trailing garbage, empty string, `NULL` — all rejected. | `test_radio_status_parser` |
| RADIO-ADDR-004 | Output buffer too small for the derived address | Rejected — no truncated/partial write. | `test_radio_status_parser` |
| RADIO-BAND-001 | Both bands linked | 2.4 GHz wins (SSID/Signal/SNR/Bandwidth and the "Band" row all read band24), even though a real VH-109 associates one band at a time and shouldn't produce this case. | `test_radio_status_parser` |
| RADIO-BAND-002 | Only 6 GHz linked, 2.4 GHz merely enabled | 6 GHz wins despite 2.4 GHz's normal priority — `isEnabled` is never consulted, only `isLinked`. | `test_radio_status_parser` |
| RADIO-BAND-003 | Only 2.4 GHz linked | 2.4 GHz wins. | `test_radio_status_parser` |
| RADIO-BAND-004 | Neither band linked, both present | SSID/Signal/SNR still show band24's (unlinked) data so the page stays informative. [more](behavior-detail.md#radio-band-004) | `test_radio_status_parser` |
| RADIO-BAND-005 | Neither band linked, only band6 present | Falls back to band6 (band24 absent entirely); label still `"none"`. | `test_radio_status_parser` |
| RADIO-BAND-006 | Neither band present at all | Data rows have nothing to read (`NULL`); label still `"none"`. | `test_radio_status_parser` |
| RADIO-BAND-007 | Called with no status yet (`NULL`) | Safe: `NULL`/`"none"`, no crash. | `test_radio_status_parser` |

## 13. Resource diagnostics

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| STACK-001 | Stack watermark fill and scan | Seeding changes only the requested range; reported use reaches from the deepest overwritten word to stack top. | `test_stack_watermark` |

## 14. Scripted drive (end-to-end replay on the host)

`test_scripted_drive` replays `tests/data/drive_scenario.txt` -- a CTRE-swerve robot announcing its
topics, enabling, driving a line and an arc at 50 Hz, restarting its Pose publisher, e-stopping,
plus damaged frames -- through the real announce/binary-frame processors into the real topic table,
and polls the real page manager and NT4 widgets on a real LVGL display with a hand-driven clock.
Only the lwIP transport is faked.

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| DRIVE-001 | A server's announces and value frames reach the board's table intact | Every announced topic is stored with its type (including `struct:SwerveModuleVelocity[]`). [more](behavior-detail.md#drive-001) | `test_scripted_drive` |
| DRIVE-002 | The FMS page and the screen policy follow the ControlWord and the alliance | Disabled-with-DS, enabled teleop, e-stopped, and back to disabled each light exactly the right FMS boxes (IsEnabled / IsEStopped / IsFMSAttached / IsDSAttached, and IsRedAlliance following its topic). [more](behavior-detail.md#drive-002) | `test_scripted_drive` |
| DRIVE-003 | The Swerve page shows the drive | At rest, along a straight line, and around an arc: the Pose widget reads the published x / y / heading (one of the last ~200 ms of poses while moving, exactly the final pose when stopped). [more](behavior-detail.md#drive-003) | `test_scripted_drive` |
| DRIVE-004 | A 50 Hz stream is coalesced | While the robot publishes a pose every 20 ms, the Pose widget repaints at most every 200 ms (about 10 times in 2 s, x only growing during a forward drive). [more](behavior-detail.md#drive-004) | `test_scripted_drive` |
| DRIVE-005 | Damaged, unknown and reordered frames never stop later ones | A bad record marker and a payload cut short each count one parser error and store nothing partial. [more](behavior-detail.md#drive-005) | `test_scripted_drive` |
| DRIVE-006 | Unannounce and re-announce through the widgets | After the server unannounces the Pose topic it reads as no value by name, by cached ref and by generation. [more](behavior-detail.md#drive-006) | `test_scripted_drive` |
| DRIVE-007 | The Field page places the robot, and page changes keep subscriptions balanced | On the landscape Field page the map widget holds the published pose and alliance and the robot's pixel position follows the real field-to-pixel mapping. [more](behavior-detail.md#drive-007) | `test_scripted_drive` |

## 15. Touch gestures, the System menu and Systemcore control

The gesture vocabulary: swipes navigate, a long press opens the System menu, and each action in it is
confirmed by holding its row. There is no double tap and no 5 s hold.

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| TOUCH-001 | A long press opens the System menu | A press held `>= 700 ms` (`kLongPressMs`) with the finger inside the tap-slop square for the WHOLE press is a long press. [more](behavior-detail.md#touch-001) | `test_touch_gesture` |
| TOUCH-002 | A resting finger shows hold feedback | While a finger rests still toward a long press (`hold_in_progress()`), the board reports where it came down and for how long, so a ring can fill from `kHoldFeedbackStartMs` (300 ms, a brief touch shows nothing). [more](behavior-detail.md#touch-002) | `test_touch_gesture` |
| TOUCH-003 | Every finger-lift prints a trace line | One `[touch] ...` line per lift on the UDP trace channel (kind, duration, travel; a long press says it opened the System menu at 700 ms), for tuning the gestures from real touches. [more](behavior-detail.md#touch-003) | `test_touch_trace` |
| SYSMENU-001 | Rows and when a row is available | The menu lists Diagnostics (a tap), Restart Robot Code, Reboot Systemcore, Save logs, Export logs and Update firmware (each a hold). Diagnostics only involves the board and is always available; every other row, Update firmware included, is refused while the Robot-contact lock holds. [more](behavior-detail.md#sysmenu-001) | `test_system_menu_state` |
| SYSMENU-002 | A hold row confirms by holding, with staged feedback | Touch-down highlights the row in the same frame; after 250 ms of holding still the fill starts; at 1.5 s the action commits, once. [more](behavior-detail.md#sysmenu-002) | `test_system_menu_state` |
| SYSMENU-003 | The menu ignores the touch that opened it | The long press opens the menu with the finger still down, wherever it lands. No row reacts until that finger has lifted and 450 ms have passed since the menu opened. | `test_system_menu_state` |
| SYSMENU-004 | The menu closes when left alone | 20 s without a touch closes the menu back to the page it opened over, unchanged; any touch restarts the time. | `test_system_menu_state` |
| SYSMENU-005 | An action on its way is shown and ended | A request shows "Sending..." on its row (the fill stays full), then "Requested" for 1.5 s, after which the menu closes. [more](behavior-detail.md#sysmenu-005) | `test_system_menu_state` |
| SYSMENU-006 | The menu lists the rows in order and fits both orientations | Diagnostics, Restart Robot Code, Reboot Systemcore, Save logs, Export logs and Update firmware, top to bottom, each hold row with its hint ("Hold to restart", "Hold to reboot", ...) and Diagnostics with none. [more](behavior-detail.md#sysmenu-006) | `test_lv_system_menu` |
| SYSMENU-007 | The finger that opened the menu is ignored | A menu built with a finger already down (the long press) lets no row highlight, fill or commit however long that finger stays. [more](behavior-detail.md#sysmenu-007) | `test_lv_system_menu` |
| SYSMENU-008 | A hold row confirms by holding, with staged feedback | The row highlights in the same frame as the touch; its sub-line says "Keep holding to ..." and its fill starts after 250 ms and grows to the commit at 1.5 s. [more](behavior-detail.md#sysmenu-008) | `test_lv_system_menu` |
| SYSMENU-009 | Diagnostics is a tap, the X backs out, idle closes it, nothing leaks | A tap on Diagnostics opens it; a tap on the X closes the menu without acting. [more](behavior-detail.md#sysmenu-009) | `test_lv_system_menu` |
| SYSMENU-010 | Robot actions are refused while a Driver Station is attached | Restart Robot Code and Reboot Systemcore (which use port 1740, the Driver Station's channel) are unavailable, with "Use the Driver Station", whenever the ControlWord reads a Driver Station attached; the enabled, FMS and not-connected reasons still come first, and Diagnostics and Update firmware are unaffected. | `test_system_menu_state` |
| SYSMENU-011 | The saved-logs rows follow their own rules | Save logs needs a Systemcore answering, a robot that is not enabled (FMS attached is fine: that is the after-match case), no camera page up and a flash with a log region. Export logs needs saved logs and an unlocked board, and no Systemcore: the computer is its other end. | `test_system_menu_state` |
| SYSMENU-012 | Boards take turns to save logs | A fetch waits until no other board is saving and no lower Device ID is waiting, after 3 s of listening; signals kept from before a reconnect do not count. | `test_log_turn` |
| TOUCH-004 | The hold ring | The ring that fills under a finger resting toward the long press is centered on the finger (kept inside the screen edge in both orientations). [more](behavior-detail.md#touch-004) | `test_lv_hold_ring` |
| DIAG-001 | The diagnostics page has an X | A 56 x 44 px X sits in the top right corner inside the safe-area margin, on the top layer (so it belongs to no page and every touch elsewhere reaches the page), in both orientations. [more](behavior-detail.md#diag-001) | `test_lv_exit_button` |
| CTRL-001 | Control request bytes | Restart robot code is the 4-byte frame `00 02 1b 00` and reboot is `00 02 1b 01` on TCP port 1740: length u16BE (2), type 0x1b, the request byte. [more](behavior-detail.md#ctrl-001) | `test_systemcore_control_session` |
| CTRL-002 | A request is one write, then a linger | One short-lived connection per request: the whole request is written the moment the connection opens (a real Systemcore closes every port-1740 connection about 0.5 s after it opens, so waiting for its reply first made every command miss). [more](behavior-detail.md#ctrl-002) | `test_systemcore_control_session` |
| CTRL-003 | Failures end the request; success survives the reset | A refused or reset connection, a close before the request was written, a write failure or 5 s without finishing ends the request as failed, with its reason. [more](behavior-detail.md#ctrl-003) | `test_systemcore_control_session` |

## 16. User workflows (behavioral tests on the simulated board)

`test_user_flows` (`tests/behavior/`) drives a simulated board with a finger: the REAL FT3168 touch
driver on a fake I2C bus feeds the real gesture router (`src/input/gesture_router.cpp`, called from
`app_loop_ui_step()` exactly as on the board), the System menu, the page manager, every built-in page and widget on a real
LVGL display, the page loader, camera discovery and the NT4 decoders. Only the panel, the lwIP
transport and the Systemcore control client are fake. Time is simulated and moves only when a test
runs the board, so a 700 ms long press is exactly 700 ms on any machine and no test sleeps; waits
are bounded `run_until()` on what the user can see. Each case runs in its own process. These rows
describe what a person sees; the unit tests behind the pieces are in the rows above.

| ID | Behavior | Expected | Tests |
|----|----------|----------|-------|
| FLOW-001 | Boot, connect, drop, reconnect | Powered on with no server, the Connecting splash is up and swipes (all four directions) do nothing. [more](behavior-detail.md#flow-001) | `test_user_flows` |
| FLOW-002 | Swiping left/right steps through the tier on screen | Left is next, right is previous, wrapping at both ends, never landing on a hidden page (diagnostics, SafeAreaCalib, Connecting). [more](behavior-detail.md#flow-002) | `test_user_flows` |
| FLOW-003 | Swiping up/down steps between tiers | With only the built-in tier nothing happens. [more](behavior-detail.md#flow-003) | `test_user_flows` |
| FLOW-004 | The Alert Count widget opens the Alerts page | The Pre-Match widget shows the number of active alerts; a tap on it opens the Alerts page through the same request path as a swipe, so swiping carries on from there. [more](behavior-detail.md#flow-004) | `test_user_flows` |
| FLOW-005 | Touches that are not gestures change nothing | A tap on empty glass, a short slow brush (50 px over 1 s) and a diagonal drag change no page and open no menu; a short but quick flick (60 px in 100 ms) does change the page. | `test_user_flows` |
| FLOW-006 | The robot moves the page too | After the robot selects a page, the next swipe is relative to that page, not to the one the person last swiped to. [more](behavior-detail.md#flow-006) | `test_user_flows` |
| FLOW-007 | The System menu | Holding a finger still opens the menu at the 700 ms mark with the finger still down (not before, and not by an early release). [more](behavior-detail.md#flow-007) | `test_user_flows` |
| FLOW-008 | Diagnostics from the menu and back | Tapping Diagnostics opens the page without touching the robot's request; page swipes do not leave it; a swipe right or its X returns to the page it opened over. [more](behavior-detail.md#flow-008) | `test_user_flows` |
| FLOW-009 | Touch is off while the robot is enabled or unknown | Within the grace after connecting to a robot that publishes no ControlWord, a swipe and a long press do nothing; the robot can still move the page over NT4; after the grace touch works. [more](behavior-detail.md#flow-009) | `test_user_flows` |
| FLOW-010 | Swipes skip excluded pages | With pages excluded, left/right steps over them and wraps; excluding the page on screen moves off it without a touch. | `test_user_flows` |

## How tests link to behaviors

Three layers, checked against each other by `scripts/check-behavior-links.py`
(run automatically by `scripts/run-tests.py` before it builds):

1. **`// BEHAVIOR: ID, ID` tags in the test sources** — the source of truth,
   at whatever granularity fits the file. A tag in a file's leading comment
   block covers the whole file (`test_camera_connection.cpp`); a tag on
   the comment lines directly above a `static void test_...` covers that case
   only (`test_camera_pages.cpp` covers several behaviors across its cases).
2. **CTest LABELS** — `tests/behavior_labels.cmake` is *generated* from the
   tags (`python scripts/check-behavior-links.py --write-labels`, and
   `run-tests.py` regenerates it before every configure), so
   `ctest --test-dir tests/build -C Debug -L CAM-DISC-008` runs exactly the
   tests proving that behavior, and `-N -L CAM-DISC` lists the camera-
   discovery ones. Never hand-edit it. The tests defined in `tests/netglue/` are labeled from their
   own generated `tests/netglue/behavior_labels.cmake` (CTest properties are directory-scoped).
3. **This document's Tests column** — states, per row, what covers the ID.
   The audit fails if the tags and the column disagree (`unknown-id`,
   `orphan`, `stale-gap`, `tests-column-mismatch`), so the column can't rot
   silently: add a test without updating the row and the build fails, and so
   does deleting one.

A Tests cell naming no test file — `manual`, `review convention`,
`compile-time` — is a *declared* gap: no tag is expected, and a tag there is
a finding telling you to promote the row.

## Known gaps (no automated test yet)

- CAM-DISP-002/003/004 end-to-end (widget + LVGL repaint) — the staleness
  predicate is unit-tested (`test_camera_connection`) and the wiring is
  hardware-verified only. A host test driving `NT4CameraStream::poll()`
  against a fake `camera_stream_get_stats()` would close this.
- CAM-DISC-006 (pool full), CAM-DISP-009/010/011/012, NT4-CONN-002 (end-to-end),
  BOOT-001..003, DISP-005: hardware/manual only.
