# Behavior detail: full Expected text

[behavior.md](behavior.md) keeps each row's Expected cell short; where it was trimmed, the complete
original text is here, keyed by behavior ID. The IDs, the Behavior and Tests columns stay in
[behavior.md](behavior.md). Both are normative; this file is the detail.

<a id="cam-disp-002"></a>
## CAM-DISP-002

Within ~3–4 s the frozen frame is replaced by the page-background backdrop and the caption reads
`"<label>"` with `"No signal - retrying"` on a second line (it wraps further if narrow, so it is
readable in portrait). Board keeps re-dialing every 1 s behind the overlay.

<a id="cam-disp-005"></a>
## CAM-DISP-005

Caption shows the name with the failure status (`Retrying`/`HTTP nnn`/`Bad URL`) on a second line;
the routine `Connecting` of a normal open is not shown (it would grow the caption and repaint over
the first frames); never "No signal" — nothing was drawn, so nothing is stale.

<a id="cam-disp-013"></a>
## CAM-DISP-013

The camera picture is placed in the display's logical frame, below the caption and inside the safe
area, and the board turns it onto the panel exactly as it turns an LVGL flush, so it is upright for
the user in all four orientations. In a portrait orientation the landscape-shaped frame is not turned: it is
fitted into the narrower page (CAM-DISP-014), centered, aspect kept, and the rest of the page is the
standard page background (dark gray, not black). The area and the fit are even-aligned as the panel
requires and are checked against a real LVGL display's own rotation (every panel pixel of a strip
against LVGL's transform). When the board is turned, the whole screen is repainted (twice, 300 ms
apart) because core1 may have drawn a few blocks at the old place, and a blit that would land
outside the display is dropped.

<a id="cam-disp-014"></a>
## CAM-DISP-014

The camera picture is scaled to fit inside the video area (aspect kept, centered, never enlarged
past 1:1), by any ratio, not only the decoder's 1/2 and 1/4 steps: in a portrait orientation its width is
the area's width (a 320x240 frame is 260x194 in the 260x398 area) and in landscape its height is the
area's height (320x240 is 296x222 in the 436x222 area); a frame smaller than the area stays at its
own size. The decoder runs at the smallest downscale (1/1, 1/2, 1/4) that is still at least as big
as the picture, and core1 shrinks each decoded block the rest of the way (nearest neighbor, in place
in the decoder's block buffer, no scratch RAM). Every block edge maps through one even-rounded
boundary function, so adjacent blocks tile the picture with no gap or overlap and every window is
even-aligned as the panel requires; a block that rounds to zero size is skipped. The statistics
report the size actually drawn, which the widget uses to repaint the backdrop when the picture
shrinks.

<a id="cam-disc-001"></a>
## CAM-DISC-001

`/CameraPublisher/<name>/streams` (string[]) with an `mjpg:` element registers page `Cam:<name>`
(1×1 grid, one `kCameraStream` widget) and hands the resolved URL straight to that widget (no topic,
nothing mirrored).

<a id="cam-disc-005"></a>
## CAM-DISC-005

Camera pages own the `Cam:` key prefix: a custom page key starting with it is refused (PAGEDEF-008,
reported in `Status/Pages`), so a custom page can neither shadow nor block a camera.

<a id="cam-disc-011"></a>
## CAM-DISC-011

A camera whose value simply stops updating (robot died but topic table survives) keeps its page —
expiry requires a *republished* value without `mjpg:`. Whole-server loss is NT4-CONN-002's job.

<a id="cam-disc-012"></a>
## CAM-DISC-012

Only `mjpg:` elements are retained (the widget plays MJPEG only); `whep:`/other strings, and any
`string[]` that does not fit, are consumed and dropped without aborting the NT4 frame or counting a
parser error, so the camera is discovered and later values in the frame still apply. A malformed
encoding still fails the frame.

<a id="cam-disc-014"></a>
## CAM-DISC-014

The topic is evicted and reads "no value"; a registered camera's page is removed exactly as if it
had lost its `mjpg:` entry, and it re-registers by itself, even with the same URL, when the topic is
announced again with a value. A never-registered camera stays pending. A reconnect does not
unannounce, so it never expires a camera.

<a id="page-003"></a>
## PAGE-003

Swipe navigation requests the page (`page_request_swipe()`) — never a direct switch —
so the one poll path makes every switch. The request holds until what the topics ask for changes, and a
lone board also writes it to `/Canary/ActivePage`.

<a id="page-004"></a>
## PAGE-004

Fallback = first remaining camera page; if none, `PAGE_MANAGER_DEFAULT_PAGE_KEY` ("Pre-Match"). The
dead page comes down at once, switched locally, even when the owner rebuilds its page array in place
so the fallback now sits at the dead page's old address. The request is not written: it
keeps naming the page that vanished, so the board returns to it when it comes back (a robot
restarting, a camera plugged in again), and `Status/CurrentPage` says what is really shown. A
custom page removed while on screen is handled the same way. Only the Swipe tier that shrank is
consulted — a camera vanishing while on a built-in/custom page disturbs nothing. Whenever a custom
or camera tier is re-registered, the page on screen is re-found by key, so a rotation or
rebuild never uses another page's widgets or layout.

<a id="page-008"></a>
## PAGE-008

Left/right cycle within the current tier (built-in / custom / cameras); up/down step tiers, each
resuming its remembered key, skipping any tier with no page and wrapping round at the ends (so
repeated swipes never dead-end); hidden pages (`PageDescriptor::hidden`, such as `diagnostics`) are never a swipe target.

<a id="page-012"></a>
## PAGE-012

After a page change the screen briefly shows the page name, its position among the current tier's
pages as dots, and which tier is active, then fades out (about 1.5 s). It is never shown for
"diagnostics", never intercepts touch, and a tier with more pages than dots is drawn proportionally.

<a id="page-013"></a>
## PAGE-013

`SafeAreaCalib` is a registered built-in page, selectable by writing its key to
an `ActivePage` topic, but never a swipe target and never counted or shown by the page indicator, so
it can't be landed on by accident. That is its `hidden` flag (`PageDescriptor::hidden`, shared with
`diagnostics` and `Connecting`), not its key: exactly those three built-ins are hidden. It draws red
brackets at the true panel corners and green ones at the bezel clearance, releases every object on
teardown, and keeps the brackets on the true corners when the board is turned between landscape and
portrait.

<a id="page-014"></a>
## PAGE-014

Touch swipes are gestures only: no page, in either orientation and at every position of the burn-in
shift, is dragged or elastically bounced by LVGL when swiped in any of the four directions. The
page's containers (and every object above them up to the screen) are not scrollable, so the burn-in
shift's few pixels of overflow can't be scrolled.

<a id="page-015"></a>
## PAGE-015

When a swipe changes the page the new page glides in over about 0.2 s from the side the swipe is
heading toward: a left swipe from the right, a right swipe from the left, up from below, down from
above. Left/right (and up/down) are exact mirror images at every instant; it eases out and never
overshoots; it ends exactly at rest. Only swipes animate: a page change from robot code, a reconnect
or a fallback, a camera page, and a swipe whose page change doesn't follow within 0.5 s are instant.
Every other page, the Field page included, slides. It can be compiled out
(`--page-transitions off`).

<a id="page-016"></a>
## PAGE-016

The Field page's map asset is converted to the exact size the page draws it at (the page's content
width, at the source field's aspect), so drawing it is a plain copy -- LVGL scales it by exactly 1.0
and never re-scales it per frame. If the page's content size changes the asset size no longer
matches and the test says to regenerate it with `scripts/convert-field-image.py`. The robot is still
drawn in the right place: the map's scale and margin match the real field (16.541 x 8.069 m, an
equal 0.53 m margin on every side), the playing field's corners land on its boundary, and any pose
lands on the same screen pixel
(within one) as with the previous asset.

<a id="page-017"></a>
## PAGE-017

The System menu's Diagnostics row shows the hidden `diagnostics` page
(`page_manager_show_diagnostics()`) and remembers the page it opened over; nothing is published to
NT4, so the robot's own page request is left alone. `page_manager_leave_diagnostics()` (the page's
X, or a swipe right) goes back to that page, each visit to the page it left; a no-op when
diagnostics is not on screen. `page_manager_show_page()` returns false, and changes nothing, for an
unknown key.

<a id="page-019"></a>
## PAGE-019

The Field page does not pin the display to landscape: it rotates with the board and swipes exactly
like any other page. Its map fills the page like the landscape one does and sits in exactly the same
place on the board's panel in all four orientations: the display rotates with the board, so the map is
drawn turned by whatever cancels that (landscape as is, upside-down landscape half-turned, the two
portraits a quarter-turn). That is checked against LVGL's own rotation, not against this code's
reading of it. Each turn is a pre-turned image (nothing is rotated or scaled at runtime) drawn at
exactly its own size, the robot's position and heading are turned with it, and a rotation that
changes no size (landscape to upside-down landscape) re-picks the image too. Camera pages rotate too
(PAGE-022).

<a id="page-020"></a>
## PAGE-020

A tap on a command button acts immediately, with no delay, and a second tap is a second press
(start, then cancel). Where the touch landed comes from LVGL's own pointer, which keeps the last
pressed point after the finger lifts, hit-tested against the page's widgets of a kind that owns a long press (the third column of
`widget_types.def`: command buttons, selectables, switches, sliders, the alert count), and
`hold_opens_menu()` (`src/input/hold_decision.h`) uses it so a long press on such a widget does not open
the System menu, and no ring fills for it. A
selectable widget: the first tap opens its picker, a second tap lands on the overlay (it can neither
pick a row, PAGE-027's settle guard, nor navigate, PAGE-028).

<a id="page-021"></a>
## PAGE-021

Every row of the hidden `diagnostics` page shows its whole value in both orientations, even at the
longest the providers can produce (the NT4 counters string, the network candidate, the firmware
version, the uptime): nothing is replaced by "...", each value sits inside its row and the safe
area, and the rows that need it continue on further lines instead.

<a id="page-022"></a>
## PAGE-022

A camera page does not pin the display to landscape: it rotates with the board, so the touch layer
classifies its swipes in the same frame as on every other page (in a portrait orientation a physical
left/right swipe steps pages, not tiers). The page takes the portrait shape inside the safe area,
its video area is a usable rectangle in both orientations (CAM-DISP-013 covers the picture), and a
drag across it moves nothing (PAGE-014).

<a id="page-023"></a>
## PAGE-023

Each built-in page (every `kBuiltinPages` key, rendered through the real page manager, registry and
widgets with fixed fake values) is rendered headlessly in landscape (456x280) and portrait
(280x456), plus the longest-value cases of `diagnostics` and `System`, the page-change indicator,
and the discovered-camera page chrome, and compared pixel-for-pixel (RGB565 rounding noise of one
step, at most 16 pixels, tolerated) with the PNG in `tests/golden/`. An unintended layout, label,
theme or registry change fails with a diff image under `tools/lv_preview/build/golden-diff/`; an
intended one is accepted with `python ./scripts/golden-images.py update`. Renders are deterministic
(hand-driven clock, fixed inputs). A new built-in page fails until its goldens exist.

<a id="page-024"></a>
## PAGE-024

A tap on an idle command button starts the command and shows the pressed color (`accent_dark`); the
button stays pressed for as long as the command is running and returns to the inactive color when it
is not. A tap while the command is running cancels it (publishes `false`) and the button goes
inactive at once. A tap that starts a command keeps the pressed color for at least 250 ms even if
the robot reports the command finished sooner (an instant command is only running for ~10 ms); after
that the button follows the known state, and a tap during the hold on a command that is already over
starts it again. The state is the widget's own, set by the tap and by every value the robot delivers
(the topic is read only when its value changes), so the stale cached value (the server never echoes
a client's own write, and the robot's confirming `true` is suppressed as a duplicate) can't revert a
tap; a later robot update (command ended, rejected, or started elsewhere) always wins. A tap is
ignored, with no visual change, until NT4 is connected and the clock is synced (an unsynced
timestamp would lose "largest timestamp wins" and the robot would ignore the write).

<a id="page-025"></a>
## PAGE-025

A `selectable` widget (a WPILib 2027 Tunables `Selectable`, e.g. an Auto Selectable)
shows, from `<base>/options`, `<base>/selected/value` and `<base>/default`: `--` (not tappable)
until the options arrive; `no options` (not tappable) for an empty list; the robot's
`selected/value` when it is one of the options (confirmed); that value as-is when it is not (not an
error); the robot's `default`, marked, while nothing is chosen; `--` (tappable) when there is no
value and no default. Tapping a row publishes the option's exact string and the widget shows it as
unconfirmed (warning color, hollow circle) until the robot's `selected/value` changes: the robot's
word always wins (a different value replaces it; any new delivery ends it), writing the value that
is already selected stays confirmed (no echo exists for it), and there is no timeout. Disconnecting
forgets an unconfirmed choice and dims the widget (last value, or `--`). A tap does nothing (one trace
line, no per-tap spam) unless NT4 is connected, the clock offset is known and the string publisher
exists. A widget 300 px or wider is one row (key left, the choice right, then a check or the small
`default` tag or the hollow ring, then a chevron when tappable); a narrower one (the default 4 x 1
footprint, ~218 px) stacks the key, small, above the choice so the choice keeps the room; with under
~200 px the word `default` gives way to the dimmed choice. Long keys and choices end in `...`
(display only), disconnected / unsynced widgets are faded and show no marker or chevron. The pictures
are pinned by golden scenes (`selectable_*`, PAGE-023's gate).

<a id="page-026"></a>
## PAGE-026

The NT4 layer keeps a `<base>/options` string[] whole (every element, no `mjpg:` filtering) up to 16
elements of 31 bytes (16 x 32 = 512 B: one of the string[] pool's four large entries, PAGE-033);
more than 16 are ignored and a longer-than-31-byte option is skipped, never shortened (the board
must write back the robot's exact string), both logged on the trace channel, never an error: a frame
carrying an oversize options value still applies, and no length can overflow a buffer. The order is
the robot's (never sorted). The limits are documented in docs/nt4-api.md.

<a id="page-027"></a>
## PAGE-027

A tap opens the picker only when the tap guard holds and there is at least one option; row taps are
ignored for 300 ms after opening (the second tap of a double tap cannot pick a row) and while a
chosen row is flashing (120 ms, then the picker closes); 30 s without a touch closes it with no
change (any touch restarts the timer); it also closes when NT4 disconnects or the option list
becomes empty. Every timer is wraparound-safe (32-bit millisecond counter). The picker's lifecycle
is pure logic (`SelectablePicker`); the widget destroys it with the page.

<a id="page-028"></a>
## PAGE-028

While a picker is open, swipes (left/right/up/down) must be ignored, and for 450 ms after it closes
(a drag that began inside it ends after it). The decision is pure (`SelectableNavigationGate`,
wrapped by `PageModalState` in `src/widgets/page_modal.h`). The gesture router
(`src/input/gesture_router.cpp`) applies it as a filter in front of the swipe handling: `page_modal_active()` is the whole per-iteration cost
while no picker is open, and `page_modal_suppress_navigation()` runs only while one is, or its
hold-off is. `page_modal_is_open()` says whether one is open. The open/close edge is tracked by the
picker's view, so every way a picker ends (a row tap, the close button, the 30 s idle close, a
disconnect, a page change or diagnostics switch destroying the widget) starts the hold-off, even if
the picker opens and closes between two checks. A swipe that begins in the picker and ends after it
closes is covered by the hold-off.

<a id="page-029"></a>
## PAGE-029

A custom page widget of `type` `"selectable"` (its `topic` is a base path with no value of its own,
at most 48 bytes) becomes a Selectable, 2-8 columns wide and always one row, labeled by its `label`.
The page does not subscribe its descriptor topic: it holds ONE subscription for the widget, the prefix
`<base>/` (every NT4 subscription this board sends is a prefix match, so it delivers `options`,
`default` and `selected/value`), released only if granted (PAGE-033), and one string publisher for
`<base>/selected/tune`; a page change returns every reference and stops the publisher. A base path
too long to form its leaf topics gets none of them.

<a id="page-030"></a>
## PAGE-030

Tapping a selectable widget opens an opaque full-screen overlay on LVGL's top layer (not the page
container, which is shifted for burn-in and swiped, and gets no pixel shift): created after, so
above, the page indicator, so nothing shows through and every touch lands on it, never on a widget
below. Geometry comes from the real display: on the AMOLED (either hold) the content sits inside the
safe-area inset, a 40 px header holds a 56 x 40 close button and the selectable's name, and 48 px
full-width rows fill the rest of the list (about 4.6 visible in landscape, so a half row peeks); on
a display whose short side is under 200 px (the LCD147) there is no header, rows are 44 px and the
close action is the list's last row. Row text is the option's exact string, left-aligned, ending in
`...` when too long (display only); the list opens scrolled so the current option is centered,
scrolls only vertically with a thin 3 px divider-color scrollbar, no elastic bounce and no momentum
(a finger that lifts stops it, so a tap right after a drag can't be mistaken for the tap that stops
a glide); the selected row is `accent_dark` with a check, our own unconfirmed choice is
warning-colored text with a hollow ring, the robot's default is tagged `default`, the row just
tapped flashes for ~120 ms. A tap on a row reports that row; a drag scrolls and never selects, even
on a list too short to scroll; the close button reports a close; any touch, a drag and a held finger
included, counts as activity for the 30 s idle close. The selectable widget, its view and its picker
are allocated from LVGL's pool, not the C heap (the 16 x 32-byte
option list alone is half a KB per selectable). Rows exist only while the picker does (a full
picker of long names costs a lot of pool and returns all of it); closing, destroying the widget
(a page change, a disconnect, diagnostics) or anyone
deleting the overlay leaves nothing on the top layer and no callback behind, and a handler may
delete the picker from inside its own callback. An options change while open rebuilds the rows and
keeps the scroll position; the robot's value moving moves the check; an empty list closes it. A
display rotation while open re-lays the overlay out in place (it is sized 100% of the top layer and
flexed): same objects, new size, still working. Pictures: golden scenes `selectable_picker_*` and
`selectable_pickerfew_*`.

<a id="page-031"></a>
## PAGE-031

LVGL sends CLICKED to the object a press began on whenever the finger lifts without a scroll having
started, and a page is never scrollable, so a swipe that starts on a selectable widget (or a command
button) and lifts while still over it would open the picker (or fire the command) in the middle of a
page swipe. Tappable widgets therefore judge their click with the touch tracker's own rule
(`classify_touch_gesture`, the function the board classifies swipes with): only a press-to-release
path that is a tap (under 24 px in both axes) clicks; a swipe in any direction, a short slow slide,
and anything else never does, while a tap with some finger roll still does. The same guard protects
the picker's rows and close button (a drag on a list too short to scroll can't select). A click that
did not come from the pointer (a synthetic one) is not judged. The swipe itself is still seen by the
tracker and navigates as before.

<a id="page-032"></a>
## PAGE-032

The board drops the gesture of a touch that began on a dark screen, but LVGL does not know the panel
was off and acts on the finger lifting before the board layer has the gesture (the driver completes
both in one read), so it would still click whatever is under the finger. The click guard therefore
asks the board, at click time, whether the touch in progress began while the panel was off
(`BoardDisplayPower::touch_began_dark()`, a non-consuming peek of the flag the gesture path takes
afterwards): if so, a selectable widget, a command button and the picker's rows and close button
ignore the click. The next touch, on the lit screen, is judged afresh. On a board that does not
manage its screen nothing is registered and the screen is never dark.

<a id="page-033"></a>
## PAGE-033

A selectable takes exactly ONE of the on-screen page's NT4 subscription slots: the prefix `<base>/`
(base path plus a trailing slash), shared and refcounted by exact name with another selectable on
the same base, taken in the widget's constructor and released once in its destructor only if the
subscribe was granted. Four 8-wide, one-row selectables therefore fit the 9 page slots with room to
spare (a page is still capped at `PAGE_MAX_WIDGETS` = 9); each decodes its own option list and shows
its own default, and a page change gives back every slot and every publisher. A selectable refused a
slot (set full) shows `--`, releases nothing it did not hold and leaves everyone else's
subscriptions intact. The topic table stores every topic the server announces, however it was
subscribed, so a prefix match fills the same exact-name entries (`<base>/options`, `<base>/default`,
`<base>/selected/value`) the widget reads, and the `/options` suffix rule still routes the string[]
to the option-list decoder. The string[] pool holds four full-size (16 x 31-byte) option lists
beside two camera "streams" arrays; an empty array (a camera `modes`, a
selectable's `[]`) costs no entry; an array beyond the pool is refused. The longest usable
base path is 48 characters (its `/selected/value` must fit the 63-character topic name).

<a id="page-034"></a>
## PAGE-034

The `button_group` widget is the Selectable's data (PAGE-025: `<base>/options` in the robot's order,
`<base>/default`, `<base>/selected/value`) drawn as a Bootstrap-style group of equal buttons that
stretch to fill the widget, instead of a widget plus picker; for lists of at most 4 options (the
default is one of them). Landscape lays the buttons out left to right, portrait top to bottom, one
row per option; a rotation re-flows the same objects in place (nothing is rebuilt, resubscribed or
republished). The key (the entry's `Label`, else the topic's last path segment) sits at the left of
a one-row group and in a small Montserrat 16 strip above the buttons when the widget is at least 72
px tall (two grid rows on either board) and always in portrait; it ends in `...` when it does not
fit. The selected button (the robot's value if it is an option, else the default while the robot has
no value) is `accent_dark` with a check; our own sent-and-unconfirmed choice is warning-colored text
with the hollow ring; the robot's default carries a small dot unless it is the selected button; a
robot value that is not an option selects nothing (the default keeps its dot); unselected buttons
are the surface color with a divider border. Option text is Montserrat 24 when the buttons are tall
enough (40 px) and every option fits, else 20, then smaller as buttons get shorter; one line, `...`
ellipsis (display only: the owner writes the exact option string). More than 4 options show
`Too many options (N)` (warning color, `N+` if the board had to drop some) on a widget with no buttons
and nothing tappable; no options show `no options` and an unannounced list `--`; a dimmed group
(disconnected, clock not synced, no publisher) is faded and shows no glyphs. Tiny sizes never crash
and never give a button a negative size. Buttons are rebuilt only when the option list changes. A
group is allocated from LVGL's pool like a selectable; four fit a page. Pictures: golden scenes
`buttongroup_*`.

<a id="page-035"></a>
## PAGE-035

A custom page widget of `type` `"button_group"` (its `topic` is the same Selectable base path as
`selectable`, at most 48 bytes) becomes a button group labeled by its `label`. Unlike every other
kind its height is limited: a `size` of 1-8 columns by 1-4 rows (a fifth row rejects the page, as
`widgets[i].landscape.size[1]`). The selectable widget stays one row. `scripts/publish-page.py`
applies the same rule.

<a id="page-036"></a>
## PAGE-036

A tap on a button publishes that option's exact string (clock-synced timestamp) to
`<base>/selected/tune` and the group shows the choice unconfirmed (PAGE-025's rules, unchanged: the
robot's later `selected/value` always wins, writing the value already selected stays confirmed, no
timeout) with ~120 ms of press feedback on the tapped button (tick/poll based). There is no picker,
overlay, settle guard, idle timer or navigation suppression in this mode (`request_open()` is never
used); a tap on the already-selected button publishes it again. A tap is ignored (one trace line)
unless NT4 is connected, the clock offset is known and the publisher exists, and for a list over 4
options. The group costs one subscription slot (the prefix `<base>/`, shared by name with another
widget on the same base) and one publisher, released on a page change (PAGE-033); a group refused
its slot shows `--` and releases nothing it did not hold. It reuses the tap rules of the selectable
widget: a swipe that starts on a button never selects it (PAGE-031), a touch that only woke a dark
screen never selects (PAGE-032), and a double tap on the group (key strip included) is two
selections that never open the diagnostics page (PAGE-020).

<a id="page-037"></a>
## PAGE-037

Expected: a valid `#RRGGBB` / `RRGGBB` string becomes the theme accent; an invalid, empty or absent
value gives the default Canary Yellow `#ffef00`; an unchanged value is not re-applied; the topic
arrives through the shared `/Canary/` prefix subscription (no extra slot); not persisted.

<a id="page-038"></a>
## PAGE-038

Expected: with no custom color accent/dark/light are exactly 0xffef00/0xccc000/0xfff233; a custom
color c gives dark = each channel c - c/5 and light = c + (255-c)/5; restoring the default restores
the exact constants, not derived values; accent-dependent colors live in shared theme styles
(selected option, flash, unconfirmed, running fill, bar/indicator fills, page-indicator dots) that
one `apply_accent()` call updates; LED-based widgets (boolean box, color view) follow the accent
through the theme generation counter re-resolving when it moves; a color change needs no page
rebuild.

<a id="page-039"></a>
## PAGE-039

`status: superseded-by:TOUCH-001, SYSMENU-002`. The long press now opens the System menu at 700 ms,
and Update firmware (BOOTSEL) is a hold row there; `lv_bootsel_confirm` and the 5 s hold are gone.

<a id="page-040"></a>
## PAGE-040

`Pre-Match` is the first page after diagnostics and the page shown when NT4 connects with no
`ActivePage` request (PAGE-006). Five widgets on the standard grid: the auto selectable
(landscape 8 x 2 across the top, portrait 4 x 4), then `Code Running`, `DS Link`, `FMS Link` and
`Alert Count` (landscape a 2 x 2 below the selectable, portrait one per row, the count one row
tall), every cell used. `Code Running` is the Systemcore hub's `/Netcomm/Status/HasUserCode` (any
language), mirrored to a local boolean topic; `DS Link` is the ControlWord's `dsAttached` (Driver
Station packets reach the robot, so the Systemcore, radio and DS are linked) and `FMS Link` its
`fmsAttached` (the radio and DS are linked to the FMS); no radio query is used. A box with no value
is the pending state, not false.

<a id="page-041"></a>
## PAGE-041

While `Pre-Match` is on screen and no selectable is known, the board holds one subscription to
`/Tunables/` and scans the topic table (at once, one second after the table gains a topic, then
every 5 s) for a `<base>/.type` whose value is exactly `Selectable` and whose base, after the
prefix, contains `auto` in any case (and is short enough for `NT4Selectable`). The first match is
kept for the session: the search subscription is released, the page is rebuilt once with an
`NT4Selectable` (the usual picker, PAGE-025..) on that base, and leaving and returning neither
searches nor forgets. Until one is found the widget just says `None found`. Leaving the page
before one is found releases the search subscription (one release per grant, PAGE-001).

<a id="page-042"></a>
## PAGE-042

The widget's value is the number of alerts that are active now (not the number the robot knows of),
from the alerts table; it costs no NT4 subscription. A tap -- not a swipe that starts on it, nor a
touch that only woke a dark screen (PAGE-031, PAGE-032) -- opens the `Alerts` page through the
active-page topic, and a double tap on it never opens diagnostics (PAGE-020).

<a id="page-043"></a>
## PAGE-043

A custom-page widget of `type` `"toggle_switch"` (nothing is inferred from a topic's type) binds to
a boolean leaf `topic` that it both shows and writes; any `size` 1-8 by 1-8. The widget is a key and a
pill switch (the switch alone when too narrow, the key shortened when long, key over a larger switch
when tall); it is drawn dimmed in its off position until a value has been seen. A tap on the widget
writes the opposite of what is shown to the same topic (a clock-synced boolean; `true` while the
value is unknown) and shows it at once, because the server never echoes a client's own write; the
topic is read again only when its generation moves, so a stale cached value never reverts a tap and
a later robot value always wins. A tap does nothing (one trace line) unless NT4 is connected, the
clock offset is known and the boolean publisher exists, and an ignored tap leaves no echo behind. A
swipe that starts on it never flips it (PAGE-031), nor does a touch that only woke a dark screen
(PAGE-032), and a double tap on it is two flips, never the diagnostics shortcut (PAGE-020). It costs
the page one subscription (its leaf, taken and returned by page_manager like any readout's) and one
publisher, released on a page change.

<a id="page-044"></a>
## PAGE-044

A custom-page widget of `type` `"number_slider"` binds to a double or int leaf `topic` that it both
shows and writes. Like a number bar it requires `min` and `max` and takes `decimals` (required) and
`unit`; `decimals` is also the step (one decimal moves in tenths, none in whole numbers). Any `size`
1-8 by 1-8. It is a number bar whose bar is a slider, so it takes the number bar's adaptive layout
(header row, shortened or dropped key, thicker bar when tall, vertical when tall and narrow) and
shows `--` until the robot has delivered a value; the handle and reading follow the robot's value
whenever its generation moves (an int topic works too, a value outside the range is pinned to it).
It costs the page one subscription (its leaf) and one double publisher, released on a page change.

<a id="page-045"></a>
## PAGE-045

A drag position maps linearly onto `[MinValue, MaxValue]` and is snapped to the step of `Decimals`
anchored at `MinValue` (three steps of a tenth is exactly 0.3, so the number published is the number
shown); the position never leaves the range. While the finger is down a changed value is published
as a double (clock-synced) at most every 100 ms, the first change at once, and the release publishes
the final value if the last write was not already it; a press and release that never changed the
value, or a drag that returns to where it began without writing, publish nothing. The value a drag
ends on stays until the topic's generation moves; a robot value that arrives mid-drag does not fight
the finger and is not re-read afterwards, and a stale cached value never reverts a drag. Like every
write-back widget it does nothing unless NT4 is connected, the clock offset is known and the
publisher exists: the touch is ignored, the slider snaps back to the last known value and nothing is
sent. A touch that only woke a dark screen, or that turns out to be one after it began, never moves
it (PAGE-032).

<a id="page-046"></a>
## PAGE-046

The touch tracker is independent of LVGL and calls a horizontal drag a page swipe (and a vertical
one a tier swipe), so while a finger is on a slider it holds page navigation off with the same gate
a selectable's picker uses (PAGE-028): the press opens it, the release closes it, and the gate's 450
ms hold-off after covers the swipe the tracker reports at the lift. A touch elsewhere on the page is
not held off. A page change or disconnect that destroys the slider under the finger still closes the
gate (balanced, never left open) and still owes the hold-off.

<a id="page-050"></a>
## PAGE-050

Every custom-page widget follows its own pixel size instead of assuming the standard 4x1. Size rules:
every widget kind takes 1-8 columns by 1-8 rows (button group 1-4 rows), pose2d included; a size off
the grid is still rejected. A numeric or string widget is the plain `key ...... value` row when both
fit; when they do not, the value keeps its room and the key shortens (`...`), then moves above the
value (stacked, centered) if the widget is tall enough, then is dropped (value only); a tall widget
(about 100 px or more) stacks key over a larger value; a value wider than the widget steps down to the
small and then the 14 pt font before it ends in `...`. LED widgets (boolean, color view) show the LED
alone when too narrow for a key and stack key over a larger LED when tall. Bar widgets go compact when
short, shorten then drop the key when narrow, thicken the bar when tall and draw a vertical bar (key
and value above) when tall and narrow. The radial gauge is the largest arc that fits with the key
above it, its reading font following the arc. The match clock and the command-button label take the
largest font that fits (the label wrapping onto more lines). A toggle switch is a key and a pill
switch (the switch alone when too narrow, the key shortened when long, key over a larger switch when
tall); a number slider takes the number bar's layout, its bar a slider. A selectable widget too short
to stack shows its value alone and gives up the chevron when narrow. The built-in pages' rows and
bars are unchanged (their golden images).

<a id="page-051"></a>
## PAGE-051

A custom-page widget whose cell (the declared span at the page's grid and the display's orientation)
is below its kind's minimum size (`src/pages/widget_min_sizes.h`; the table is repeated in
docs/nt4-api.md's "Minimum sizes" and `tests/scripts/test_min_sizes_doc.py` fails if the two differ)
is covered by an opaque widget with a warning symbol and, as far as it fits, `Too small` and the
minimum (`min 96x26`), then the symbol alone, then just the filled widget. The page and every other
widget on it are unaffected, the covered widget keeps running, the cover absorbs taps meant for the
widget beneath it, and it goes away by itself when the cell grows (a display rotation) and returns
when it shrinks, reusing one overlay. A kind with no minimum (a whole-page widget) and a widget at or
above its minimum are never touched. A too-small span is not a reason to reject the page (PAGE-050);
only a span off the grid is.

<a id="page-052"></a>
## PAGE-052

A custom-page widget names `decimals` (an int 0-6, required for numeric, number bar, radial gauge
and number slider) and may name `unit` (at most 7 bytes, appended to the reading; a longer one is
rejected, never cut) and, for a boolean, `invert` (true is the bad state: the LED's two colors
swap). The fields reach the widget descriptor; no other kind accepts them.

<a id="page-053"></a>
## PAGE-053

A custom page's `portrait` member is either its own grid (each side 1-8) and then every widget has a
`portrait` cell (`at` and `size`, no default), or the string `"same"` (and then no widget has one,
and the landscape layout serves both orientations): the page manager switches the page between its two
layouts when the display rotates, without rebuilding or resubscribing. A portrait cell off its grid,
a missing portrait cell, or a `portrait` member on a `"same"` page rejects the page.

<a id="page-054"></a>
## PAGE-054

The widget behind `fault_counts`, `imu_attitude`, `imu_motion`, `net_wlan0`, `net_eth0`, `can_fps`,
`robot_info` and `mc_banks` is a title over label / value rows. It sizes its rows and title for the
cell it is given: it steps the rows down to the smaller font before dropping the title, drops the
title before it drops a row, and shows only the first rows that fit when even that is too short; the
rows left off are simply not drawn. A cell below the widget's minimum (90 x 24, `readout` in
`src/pages/widget_min_sizes.h`) gets the too-small placeholder (PAGE-051).

<a id="conn-001"></a>
## CONN-001

`page_manager_init()` activates the built-in `Connecting` page (key
`PAGE_MANAGER_CONNECTING_PAGE_KEY`, last in `kBuiltinPages`): one 1x1 page with one
`kConnectionSplash` widget and no topic, so it costs no NT4 subscription slot. Switching it in and
out repeatedly leaves the LVGL pool where it was.

<a id="conn-002"></a>
## CONN-002

The title is "Connecting" until a connection has been up this power cycle, then "Reconnecting". One
detail line under it: "Waiting for the USB link" (no USB link yet, which beats every other reason),
"Server is answering" (WebSocket handshake), "No answer, retrying", "Looking for the robot", or
after a drop "Lost the robot connection".

<a id="conn-003"></a>
## CONN-003

One server row: name and address of the network candidate being tried (`systemcore-usb0` 172.27.0.1,
`systemcore-usb1` 172.26.0.1 or `dev-host-dhcp` `.2` of the board's own subnet), highlighted ("selected" look) while
something is being tried; the row follows the rotation to the next candidate. Before the USB link is
up nothing is being tried, so it is not highlighted. A snapshot with no candidates, a bad index or a
missing label never reads out of range (a missing name is "?").

<a id="conn-005"></a>
## CONN-005

Under the rows: "Attempt N", with " - next server in S s" while still looking for the first server
and more than one candidate is configured; nothing before the USB link is up, "Starting" before the
first try. N is the number of NT4 TCP connection attempts since a session was last open (or boot),
so a re-connect counts from 1 again. Fits its buffer at the largest counts.

<a id="conn-006"></a>
## CONN-006

When the connection drops the page manager switches to `Connecting` whatever page was up and
whatever the `ActivePage` request still holds; while NT4 is down a requested page is not shown and
nothing is rebuilt; when the connection returns it lands on the requested (or default) page.

<a id="conn-007"></a>
## CONN-007

While the page opened from the System menu is on screen, the NT4 connection coming up or going down
and the robot's page requests do not move it, however long it stays. Leaving it goes where the state
says: back to the page it was opened over; if that was the Connecting splash and a server has come
up since, the page the robot requests, else the default page; with no server, the splash. A page the
robot names (diagnostics included) is an ordinary page, replaced by the next request. A request made
while the page was open does not override the return on the next poll; only a later one does.

<a id="conn-008"></a>
## CONN-008

In a landscape page (436x222) the spinner sits beside the title and each server row is "name ...
address"; in a portrait page (260x398) the spinner is above the title, rows stack name over address
and the fonts step down, so everything, including the longest server name and attempt line, stays
inside the widget. A resize (the display turning) re-lays it out without rebuilding; deleting it
returns every LVGL object; the spinner is not clickable.

<a id="devst-001"></a>
## DEVST-001

The `diagnostics` page rows are, in order, Firmware, Uptime, ID / USB IP, NT4 Status, NT4 Diagnostics,
Network, Alerts Status (one column, one row each; portrait: the NT4 counters two
rows tall). The two dropped rows (LVGL Heap, Debug Log) are not shown.

<a id="devst-003"></a>
## DEVST-003

The line at the end of the System menu's list reads
"Running firmware v<version> (<commit>)" (the same
string as the diagnostics Firmware row), so someone about to flash can tell it from the release they
are about to install.

<a id="devst-004"></a>
## DEVST-004

The firmware version is the repo-root `VERSION` file, read by CMake; the Board reports `v<version>`
(`-dev` on a development build) and the git revision; `scripts/release_manifest.py` defaults its
`--version` to the same file.

<a id="sub-003"></a>
## SUB-003

`NT4_MAX_SUBSCRIPTIONS` slots; 12 permanent names (the common `/Canary/` inputs one by one -- ActivePage,
ExcludedPages, AccentColor, RenderOrientation, the page definitions and the development controls --,
the board's own `/Canary/Devices/<id>/` prefix, the `/CameraPublisher` prefix, and `/DriverStation/ControlWord` for the screen policy, shared with the
FMS page; sent as their own subscription, SUB-005); the on-screen page gets 9 (`PAGE_MAX_WIDGETS`)
and two slots are kept spare (12 + 9 + 2 = cap 23, as `src/nt4/nt4_subscriptions.h` computes it).
`Pre-Match` costs 3 (the Code Running mirror, the ControlWord and, until a selectable is found, the
`/Tunables/` search -- replaced by the selectable's own `<base>/`). Camera pages cost exactly 1; a
selectable costs 1 (PAGE-033).

<a id="sub-005"></a>
## SUB-005

The permanent names (`/Canary/`, `/CameraPublisher`, the ControlWord) go out under subuid 1, once
per connection; the page on screen's names under subuid 2. A page change re-sends only subuid 2 (or
unsubscribes it when the page needs no topics), so the server does not re-send every current
`/Canary/` value -- page definitions included -- on each page change. A name both kinds hold is in
the permanent subscription.

<a id="nt4-conn-010"></a>
## NT4-CONN-010

A server `unannounce` (id AND name matching) frees the topic's slot and string[] pool entry, so
announce/unannounce churn never fills the 256-topic table (`X` stays 0). By-name lookups report it
absent; cached refs re-resolve (never read another topic's value); a re-announce under a new id/type
works; unknown/stale-id unannounces and the board's own `*_local` topics are never evicted. A
WebSocket reconnect alone does not evict.

<a id="nt4-conn-011"></a>
## NT4-CONN-011

Through the real binary-frame decoder, a string[] on a topic whose name ends in `/options`, or on the
topic registered with `nt4_binary_frame_keep_whole()` (NT4-LAYER-002), keeps every element in order (not just `mjpg:` ones); beyond 16 elements, or an element over 31 bytes, is
dropped (trace-logged), never fails the frame or overflows; it shares the string[] pool, so a
full pool keeps the previous value and drops the new one; camera `streams` arrays keep their
`mjpg:` filtering unchanged.

<a id="nt4-conn-012"></a>
## NT4-CONN-012

`nt4_publish_string_start/_set/_stop` share the dynamic publisher pool (9 slots, pubuids 110-118)
with the bool publishers: the topic is declared `"type":"string"` with `{"retained":true}`,
re-declared on every reconnect while live, written with a clock-synced timestamp, a no-op (false)
while not connected, and `NT4_INVALID_PUBUID` on exhaustion or a too-long topic; a bool pubuid can
never free or write a string slot and vice versa. The widgets' use of it (publisher started/stopped
with the widget, nothing sent while disconnected) is host-tested against the fake; the wire
declaration and the reconnect re-declare live in `nt4_publishers.c`; its glue test
(`tests/netglue/test_nt4_ws_tx.c`) drives Canary's fixed publishers and the bool and double ones, not
the string pool
(verify that on hardware against a real server).

<a id="nt4-rx-001"></a>
## NT4-RX-001

A string value of `NT4_STRING_VALUE_MAX` (128) bytes or more, or a raw value over 128 bytes, is
dropped and counted (`oversize_values`, `O` in the diagnostics line); every other record in the same
frame still applies. A string of 127 bytes is kept. `str32` (`0xDB`) strings are decoded, in values
and in string[] elements.

<a id="nt4-rx-002"></a>
## NT4-RX-002

A record whose type has no decoder (float, numeric arrays, ...) is stepped over whole
(`nt4_msgpack_skip()`, nested arrays and maps included) and counted (`unsupported_values`, `N` in
the diagnostics line); the records after it still apply. A record whose value does not match its
type tag is a parser error, but likewise only that record is lost. Only bytes that are not msgpack
at all stop the frame.

<a id="nt4-rx-003"></a>
## NT4-RX-003

A binary WebSocket frame that cannot fit in `s_rx` is no longer skipped whole: the whole records at
the front of the buffer are decoded and consumed as bytes arrive
(`nt4_binary_frame_apply_prefix()`), so only a single record bigger than the buffer is lost,
counted as oversize (`O`); ntcore sends each large value in a frame of its own, so that costs only
that value (`R` in the diagnostics line counts streamed frames). Verified on hardware against a
WPILib sim with 6,000-byte values. Decoding the frame in pieces applies exactly what one whole call
would, at every split point. The lwIP glue in `networktables_ws.c` streams it the same way through the fake lwIP
(`tests/netglue/test_nt4_ws_rx.c`).

<a id="nt4-route-001"></a>
## NT4-ROUTE-001

A registered router (`nt4_router.h`) classifies every announced name: a claimed topic (the page
loader's `/Canary/Pages/<key>`) never takes a table slot, its announce/unannounce and values go to
the router, a string value in place and whole at any length the record holds, a value of another
type reported as such; every other topic is unchanged, and with no router everything goes to the
table.

<a id="nt4-rx-004"></a>
## NT4-RX-004

`nt4_publisher_send_string()` publishes a string of up to `NT4_STRING_PUBLISH_MAX` (600) bytes, so a
full-length debug line reaches the log topic (it was silently dropped over 210 bytes); the frame is
built in one buffer (`ws_finish_binary_frame_in_place()`).

<a id="loader-001"></a>
## LOADER-001

A valid value on `/Canary/Pages/<key>` becomes a registered custom page at once (no publish order,
nothing to wait for), selectable by key like a built-in. The topic never takes a topic-table slot
and a definition far over the table's 128-byte values (pretty-printed, up to 8,000 bytes) arrives
whole. Every key's result is in `Status/Pages`, valid JSON with its strings escaped and
never over the publish limit.

<a id="loader-002"></a>
## LOADER-002

A definition that fails to parse is reported as `path: reason`; if the key had a good version it
stays on screen, and the status adds `(previous kept)`. A republish that parses to the same page
(any whitespace or key order) changes nothing: no re-registration, no rebuild.

<a id="loader-003"></a>
## LOADER-003

A changed definition of the page on screen rebuilds it in place on the main loop (never in the
receive path), at most every 500 ms, the latest definition winning; a page not on screen is updated
without a rebuild.

<a id="loader-004"></a>
## LOADER-004

Publishing `""` removes a page at once (its key stays, with a status saying so). An unannounced page
stays for a 2 s grace period, so a publisher restarting keeps it, then goes, key and all. Across a
reconnect (on Systemcore a robot-code restart restarts the server) pages stay and an unchanged
republish rebuilds nothing; a page the server does not announce again is removed once page announces
have been quiet for 2 s, never sooner than 3 s after the connection opened. A page on screen that
goes away is replaced locally (PAGE-004).

<a id="loader-005"></a>
## LOADER-005

At most 8 pages (a 9th is reported as not shown, and fits once one goes); a key that breaks the key
rules (PAGEDEF-008), a built-in page's key, a topic announced as anything but `string`/`json`, or a
value of another type is reported per key; page topics beyond the 10 tracked are noted.

<a id="loader-006"></a>
## LOADER-006

The custom tier is ordered by `order`; `hidden` makes a page no swipe target and its `order` is
ignored; each widget's kind, topic, label, cells, decimals, unit, invert and range become its
descriptor; `"portrait": "same"` gives one layout; `can_status` reads no topic.

<a id="loader-007"></a>
## LOADER-007

Two visible custom pages with the same `order` would make the swipe target ambiguous, so the first
by key keeps its place and the other is held but not registered (not a swipe target, not
selectable); its status line reads `not shown: order N is already used by "<key>"` and it is shown
as soon as the clash goes (the other page changes its `order`, is hidden, or is removed). A hidden
page's `order` is ignored, so it never clashes.

<a id="loader-008"></a>
## LOADER-008

The kinds `battery`, `eth0_ip`, `wifi_ip`, `team_number`, `radio_ssid`, `code_running`,
`ds_connected`, `fms_connected`, `alert_count`, `usb_ok`, `rsl_ok`, `io_ok`, `i2c_ok`, `display_ok`,
`imu_ok`, `brownout_ok`, `io_link_ok`, `code_ready`, `watchdog_active`, `rail_3v3`, `io_rate`,
`console_line`, `console_error`, `crash_info`, `fault_counts`, `imu_attitude`, `imu_motion`,
`net_wlan0`, `net_eth0`, `can_fps`, `robot_info` and `mc_banks` read a value the board gets itself,
so the page names no `topic` (one is rejected as forbidden) and its `label` is optional (the kind's
own name for it when absent). The loader wires each to the source the built-in pages use: the
Systemcore battery, `eth0` and WiFi addresses, team number, the radio's SSID, whether robot code is
running, the driver station and FMS flags of the control word, and the active alert count; the
Systemcore's hub readouts are wired as boolean boxes (`brownout_ok`, `io_link_ok`, `code_ready`,
`watchdog_active`), one-line text widgets (`rail_3v3`, `io_rate`, and the wrapping `console_line`,
`console_error`, `crash_info`) and readout widgets (`fault_counts`, `imu_attitude`, `imu_motion`,
`net_wlan0`, `net_eth0`, `can_fps`, `robot_info`, `mc_banks`).

<a id="pagedef-001"></a>
## PAGEDEF-001

RFC 8259 only: a malformed document, trailing data, a bad escape, a lone surrogate, a control
character, `\u0000` or invalid UTF-8 is rejected with a code and the path it is at; a leading UTF-8
BOM is skipped; a document over 8,000 bytes is `too_large`, one of exactly 8,000 is read.

<a id="pagedef-002"></a>
## PAGEDEF-002

An unknown member (`"decimal"`), a member repeated in one object, a value of the wrong JSON type
(including `null`), or a missing required page member (`version`, `order`, `landscape`, `portrait`,
`widgets`) rejects the page; a `version` other than 1 is `unsupported_version`.

<a id="pagedef-003"></a>
## PAGEDEF-003

`type` is one of the public kinds (docs/nt4-api.md's per-kind table lists them); a board-only kind
is `builtin_only`, anything else `unknown_kind`. Each kind's fields are required or forbidden
exactly as docs/nt4-api.md's per-kind table says (`decimals` for the number kinds, `min`/`max` for
the bar, gauge and slider, no `topic` for `can_status`, `invert` only for `boolean`); the firmware
fills nothing in.

<a id="pagedef-004"></a>
## PAGEDEF-004

Integers only where integers go (`2.0` is `not_integer`) and within their ranges (huge values
saturate, never wrap); strings within their UTF-8 byte limits (topic 63, label 31, unit 7); a topic
with a character NT4 names cannot hold, or a command button / selectable base path too long for the
topic it derives, is `bad_topic`; `min`/`max` finite with `min < max`.

<a id="pagedef-005"></a>
## PAGEDEF-005

`"portrait": "same"` forbids per-widget portrait blocks; a portrait grid requires one on every
widget; a `button_group` is at most 4 rows; every cell lies inside its grid; no two widgets share a
cell in either layout.

<a id="pagedef-007"></a>
## PAGEDEF-007

Thousands of deterministic mutations of every valid corpus page (byte flips, insertions, deletions,
truncations) never crash the parser, never read past the given length, and always return a valid
error code with NUL-terminated path and detail.

<a id="pagedef-009"></a>
## PAGEDEF-009

Every valid corpus page validates against `docs/nt4-pages.schema.json` and parses; every invalid one
is rejected by the parser with the expected code and path, and by the schema too unless marked as a
cross-field rule the schema cannot express; the schema's limits equal the parser's constants.

<a id="field-002"></a>
## FIELD-002

Fitting the map image to the widget repeats while resizing it keeps asking for another pass, but at
most 4 passes: a size that never settles leaves a stale size rather than freezing the main loop. A
normal resize still settles on the fitted size.

<a id="sysdiag-001"></a>
## SYSDIAG-001

Connect only while the primary NT4 client is connected; retry after 3 s; keep connecting/HTTP/open
states callback-driven. The connecting state and the upgrade wait each have a 10 s deadline (from the
connect attempt, and from the accepted connection); an open link is dropped after 90 s of silence. All
close the socket and take the same 3 s retry. Phone-home discovery and status summaries retain their 5 s and 4 s cadences.

<a id="sysdiag-002"></a>
## SYSDIAG-002

Per-bus CAN-FD/CAN 2.0 mode is shown only when its `canbusinfo` flag is known; utilization uses the
first `canbusutil` component (plus the second on a CAN-FD bus) and requires known healthy status and
bus mode; missing data remains unavailable.

<a id="sysdiag-003"></a>
## SYSDIAG-003

On the Overview CAN widget a bus whose health is unhealthy shows `ERR` in the danger color in place of
its utilization (text, not only color) and returns to a normal readout when it recovers; unknown
health shows `--`, never `ERR`. Readings are one truncated decimal (`3.1%`), `100%` when saturated.
Nothing wraps or overflows the widget in either orientation: wide widgets show the five buses side by
side, narrow ones (portrait) one bus per row with the reading right-aligned, switching with the
widget's width on rotation without rebuilding.

<a id="sysdiag-004"></a>
## SYSDIAG-004

An unknown `canbusinfo` CAN-FD flag on one bus leaves only that bus without a mode (and so without
utilization); every later bus with a known flag still shows its mode and utilization. All-known and
all-unknown behave as before.

<a id="sysdiag-005"></a>
## SYSDIAG-005

A classic CAN bus's utilization is the first `canbusutil` component only (the hub's second one is
exactly first/100 there; an FD bus adds both). `systemcore_diag_compat_check()` reports expected hub
topics that are missing (never announced), retyped (value arrived with another wire type) or
valueless, and `systemcore_diag_format_compat()` renders them as one truncation-safe line; the
client logs it once per hub session after ~16 s open, and logs
`untested OS version X (validated: Y)` once when `/sys/osver` is not in
`kSystemcoreDiagValidatedOsVersions`.

<a id="sysdiag-006"></a>
## SYSDIAG-006

`/Netcomm/Status/HasUserCode` is one of the hub topics the board tracks (a boolean, wire type 0):
its value follows the robot program starting and stopping, and it takes part in the drift check
(SYSDIAG-005). The client mirrors it, when it changes, to the local boolean topic
`/Canary/Systemcore/CodeRunning` (a pinned local boolean topic, `nt4_topics_set_bool_local()`) that
the Pre-Match page's `Code Running` box reads (absent until the hub has delivered a value). The
mirroring call itself runs on the board only (lwIP transport): checked on hardware, where the log
shows every hub slot valid.

<a id="sysdiag-007"></a>
## SYSDIAG-007

A custom page can place the CAN widget with `type` `"can_status"` (any `size` from 1x1 to 8x8; 8x2
suits the full readout); `topic` is forbidden for it. There is no mode field: the widget chooses what
to draw from its pixel size. It shows the readout (columns when wide, rows when tall, in the large
font or, when cramped, the compact one, dropping the title before shrinking the font) when that
fits, and otherwise five health LEDs along its longer side (lit accent: healthy, red: unhealthy,
gray: unknown, bus number inside when it fits), so a small declared footprint gets the LED strip.

<a id="sysdiag-008"></a>
## SYSDIAG-008

Apart from the core topics (the `Overview`, `System` and `Factory` pages', subscribed for the whole
session), each hub topic group (power, IO link, CAN fault counters, IMU, network, CAN fps, robot,
console, motor-controller banks) is subscribed only while a widget that reads it has asked within
the last 5 s (`hub_demand.h`, polled by the widget), and is unsubscribed after that; nothing is
subscribed or unsubscribed while the hub connection is not open, a new connection subscribes only
the groups wanted at that moment, and a group's values are forgotten when it is let go. A widget
shows `--` until its group's first value arrives (a tenth of a second per topic of its group after
its page opens).

<a id="log-001"></a>
## LOG-001

Primary = blocking UART + UDP + the `Status/DebugLog` NT4 topic (low-frequency events only);
trace = UDP queue only (anything frequent, including the raw-value hex dumps). There is no
`/Canary/RawValueDebug` topic.

<a id="log-004"></a>
## LOG-004

A raw/struct topic is hex-dumped on the trace channel for its first value and then at most once per
second per topic, with the count of updates in between; only the first 8 raw topics are tracked (a
further one is stored but never dumped, however often it updates); the rate-limit state follows the
topic id when topics are unannounced, and a topic-table reset forgets it.

<a id="rel-001"></a>
## REL-001

With `CANARY_RELEASE=1` (`scripts/build.py --release`) `debug_log_linef()`,
`debug_log_trace_linef()`, `debug_log_line()` and the early-boot `debug_log_uart_printf()` are
unevaluated expressions: no call, no format string in the image, and their arguments are not
evaluated (so must not have side effects); the format is still checked against the arguments and a
variable used only by a log call still counts as used. Code that builds a log line before logging it
(`board_touch_trace()`, `BoardDisplayPower::log_*`, `boot_trace_line*`) starts with
`if (CANARY_RELEASE) return;`. The dev build and every host test have `CANARY_RELEASE=0` and are
unchanged.

<a id="rel-002"></a>
## REL-002

`scripts/check-release-image.py` reads the staged `.uf2` (payloads joined in address order, so a
string straddling two blocks is found), discovers every `[Tag] ` log prefix used by a log or printf
call in the source tree, and fails (exit 1) if any, or any of a few tag-less message fragments, is
in the image; it refuses to pass vacuously when no tags are found (exit 2). `build.py --release`
runs it on both images and fails the build on a leak. On-screen text such as the `[MED]` alert
prefix is not matched.

<a id="rel-003"></a>
## REL-003

Uses its own `build-release/` (the dev `build/` is untouched), `-DCANARY_RELEASE=ON`, Release type,
no binary-info strings; refuses `--stack-watermark`, `--pc-sample` and a non-Release type (and CMake
refuses the diagnostic options and the camera bench fixtures for anyone configuring by hand); copies
ONLY the `.uf2` files and a `SHA256SUMS.txt` to `dist/release/` (the default board unless
`--board all`; the distributed release set is staged by `scripts/release.py build` instead, for
the default board only, and tested by `tests/scripts/test_release.py`); the symbol-bearing `.elf` stays in
`build-release/` and is never shipped. The post-mortem boot trace (the USB manufacturer string) is
kept in a release image, since it is the field-diagnosis tool; only its `[boot]` log replay is
removed.

<a id="rel-005"></a>
## REL-005

A release build maps the checkout, build, SDK and home directories away (`-ffile-prefix-map`, set in
`CMakeLists.txt` before LVGL and the SDK are added, so it reaches them too), so `__FILE__` text
holds no user name or folder layout. `scripts/check-release-image.py` fails the build on this
checkout's path, the user's home directory, or anything shaped like an absolute path (a drive
letter, `/Users/`, `/home/`).

<a id="disp-003"></a>
## DISP-003

Press/release → tap (under 24 px of movement), or an axis-dominant swipe that is either a drag of at
least 80 px or a fast flick (at least 40 px, at 300 px/s or more, within 300 ms). A short, slow drag
and an ambiguous diagonal are `kNone`, never guessed.

<a id="disp-009"></a>
## DISP-009

The screen is on unless a rule in the table in `display_power_policy.h` says otherwise: robot
enabled + moving dims after 15 s; enabled + FMS + moving dims after 15 s and turns off after 60 s;
disabled + still dims after 60 s and turns off after 600 s; everything else, and any held-on page (a
camera page), stays on. A touch, swipe or page change turns it on at once and restarts the clock, as
does the situation changing. An unknown robot (NT4 not connected, no ControlWord) keeps the screen
on, so a board on a bench is never left dark. Timing survives the millisecond counter wrapping.
Individual levels and the whole feature can be switched off in `display_power_config.h` /
`-DCANARY_DISPLAY_POWER_MANAGEMENT=OFF`.

<a id="disp-013"></a>
## DISP-013

The policy's level becomes panel commands: darker is a ramp of 5% per 50 ms, brighter is one instant
command; the panel itself is switched off only when brightness reaches 0 and switched on, in the
same command, before it is raised again; a command is sent only when the state changes and is
retried if the panel bus was busy; a touch that began on a dark screen is reported once so its
gesture can be dropped (it woke the screen; it must not also change page); each level change is
logged with its reason, and each change of situation (the robot state, motion or a held-on page
changing) is logged as `[display] situation A -> B`. With management switched off no command is ever
sent.

<a id="disp-014"></a>
## DISP-014

The board subscribes to `/DriverStation/ControlWord` once (a permanent subscription that shares a
slot with the FMS page) and passes the decoded robot state to the screen policy at most every 250
ms. While NT4 is not connected, or there is no value yet, or the value is malformed, the robot is
reported as unknown (disabled) -- a topic's last value outlives a disconnect and is never trusted.

<a id="disp-010"></a>
## DISP-010

A sample counts as motion by either of two rules, regardless of the sensor's configured range. JUMP:
it differs from the previous sample by about 0.12-0.2 g or more (a lift, knock or turn). VIBRATION:
the running average of the samples' distance from a slow gravity estimate (the "vibration level",
sampled every 200 ms) is above 1/50 of the sample's size (~0.02 g), off again below 1/80, with a
single stray sample capped so one bump cannot fake it. Sustained low-amplitude shaking (a robot
driving at a constant speed, which the jump rule alone misses) and a slow tilt or carry therefore
count; sensor noise on a still board, flat or tilted, never does. A bump or the end of vibration is
quiet again within ~4 s. The screen policy treats the board as moving for 5 s after the last such
sample. Once every 10 s a `[imu]` line on the UDP trace channel reports the window's mean and peak
vibration level, the biggest jump and how many samples moved, for tuning on a robot.

<a id="disp-015"></a>
## DISP-015

`status: superseded-by:TOUCH-001`. The double tap is gone: every tap is reported at once as a plain
tap, and the diagnostics page is reached from the System menu. The touch controller is still read
every 10 ms (`kTouchReadPeriodMs`), now for the hold feedback.

<a id="disp-018"></a>
## DISP-018

The orientation is read from `/Canary/RenderOrientation` and the board is told only when the
resolved value changes (a repeat, or `dynamic` when already dynamic, is not re-applied); an invalid,
empty or cleared value reverts to `dynamic`; the last value stays in effect across an NT4
disconnect; it uses the shared `/Canary/` prefix subscription (no extra slot); not persisted across
boots.

<a id="disp-019"></a>
## DISP-019

Setting a pinned orientation turns the AMOLED164 display at once (no debounce) and the IMU stops
changing it (motion/wake still work); setting `dynamic` hands control back to the IMU, which
re-settles within its 500 ms debounce. The LCD147 ignores the topic.

<a id="disp-020"></a>
## DISP-020

`RobotContactLock` (`src/robot_contact/robot_contact_lock.h`) is locked exactly while a known
ControlWord says the robot is enabled (DS attached, not e-stopped). It fails safe: a connection
whose ControlWord has not arrived is locked for `kUnknownGraceMs` (5 s) after connecting (a board
that boots or reconnects in the middle of a match learns the state before it writes; past the grace
the topic is plainly not published and it unlocks), and a connection that drops while the robot was
last seen enabled stays locked for `kHoldAfterEnabledMs` (10 s). A board that has never seen an
enabled robot and has no connection is unlocked (crashed robot code is what Restart Robot Code is
for). A reconnect starts the grace over; the millisecond clock wrapping never unlocks early.
`robot_contact_poll()` (`src/robot_contact/robot_contact.cpp`) applies it at once when the ControlWord
changes and otherwise every 250 ms; the NT4 client does not host the lock.

<a id="disp-021"></a>
## DISP-021

The lock does not hold NT4 values back: the board (`canary_nt4/nt4_canary_publishers.c`) keeps publishing its own topics
(`Status/*`, the debug-log republish, a lone board's `/Canary/ActivePage`) and declaring publishers whether or
not the robot is enabled. A widget write cannot come from anywhere but a touch, and the lock drops every
touch (DISP-024). Every robot-bound request starts behind `robot_contact::may_contact_robot()`
(`src/robot_contact/robot_contact.h`): the Systemcore control request (TCP 1740), the System menu's
Restart/Reboot/Update firmware, the network BOOTSEL request, the periodic phone-home, radio, package
check and hwmon and Wi-Fi AP status GETs, and the saved-log fetch/export. A running exchange is let
finish -- the saved-log fetch is the one that also stops mid-exchange the moment the robot becomes
enabled.

<a id="disp-022"></a>
## DISP-022

A tap on a toggle or command button, a drag on a number slider, and a Selectable's picker (open
picker closes) do nothing while locked, exactly like an unsynced clock; the System menu rows other
than Diagnostics report "Robot is enabled" (or "Checking the robot's state" while the lock holds an
unknown robot) and refuse a hold that commits after the lock came on. Unlocking makes the very next
tap act.

<a id="boot-005"></a>
## BOOT-005

During boot every `boot_trace_mark()` feeds the 4 s watchdog, so each boot stage gets its own
allowance rather than the whole boot sharing one; once the main loop starts
(`boot_trace_main_loop_started()`) marks stop feeding it and `canary_usb_task()` does, every
iteration, so the hot loop pays no peripheral write per mark.

<a id="boot-006"></a>
## BOOT-006

A `true` already on the server when a connection opens (inside the first 2 s, `kConnectGraceMs`) is
stale and does not reboot the board, however long it stays `true`; it is re-armed by the value being
seen `false` (or absent) and then `true` again, so a real request needs a false-then-true. A `true`
first seen after the window reboots. A reconnect starts a new window, and nothing reboots while
disconnected.

<a id="perf-005"></a>
## PERF-005

The once-per-second `loop:` line ends with `heapmin=NNNN lvmax=NN%`: the lowest free C heap (the
main-SRAM headroom at runtime) and LVGL's pool peak, computed in the flash-resident
`memory_watermarks.cpp`.

<a id="radio-band-004"></a>
## RADIO-BAND-004

SSID/Signal/SNR still show band24's (unlinked) data so the page stays informative, but the "Band"
row reads `"none"` — the fallback-to-band24 behavior and the label's `"none"` are two different
functions, not one.

<a id="drive-001"></a>
## DRIVE-001

Every announced topic is stored with its type (including `struct:SwerveModuleVelocity[]`); a raw
`Pose2d`, a bool, the 8-byte ControlWord and a `string[]` (only its `mjpg:` entry kept) decode to
exactly what was sent; no frame is counted as damaged or unknown. After the NT4.1 pong, the board's
timestamp for a value it publishes is the server's time (never its own small clock) and is at least
as new as anything the server stamped; every topic's source timestamp only moves forward.

<a id="drive-002"></a>
## DRIVE-002

Disabled-with-DS, enabled teleop, e-stopped, and back to disabled each light exactly the right FMS
boxes (IsEnabled / IsEStopped / IsFMSAttached / IsDSAttached, and IsRedAlliance following its topic)
and give the screen policy's feed a known, enabled-or-not robot, within the widgets' own poll
limits.

<a id="drive-003"></a>
## DRIVE-003

At rest, along a straight line, and around an arc: the Pose widget reads the published x / y / heading
(one of the last ~200 ms of poses while moving, exactly the final pose when stopped), the Speeds
widget the published chassis speeds, and the swerve diagram's layout is turned by the heading of the
tick whose module states it holds, each wheel arrow along that module's steer angle plus the heading
and as long as its speed says (same tick for pose and modules, whatever order the records arrive
in).

<a id="drive-004"></a>
## DRIVE-004

While the robot publishes a pose every 20 ms, the Pose widget repaints at most every 200 ms (about 10
times in 2 s, x only growing during a forward drive) and the swerve diagram at most every 33 ms
(about 60 times, not 100).

<a id="drive-005"></a>
## DRIVE-005

A bad record marker and a payload cut short each count one parser error and store nothing partial; a
record of a type that cannot be decoded is stepped over (counted as unsupported, NT4-RX-002) and a
value for an unknown id is counted, and in both cases the valid record after it still applies; the
stream applies normally afterwards; records in any order within a frame give the same result.

<a id="drive-006"></a>
## DRIVE-006

After the server unannounces the Pose topic it reads as no value by name, by cached ref and by
generation, a late frame for its old id is counted unknown and ignored (the records after it still
apply), the other topics and the subscriptions are untouched, and the widgets keep showing the last
pose they were given (today's behavior). Announced again under a new id the pose reaches the Pose
widget and the diagram again.

<a id="drive-007"></a>
## DRIVE-007

On the landscape Field page the map widget holds the published pose and alliance and the robot's
pixel position follows the real field-to-pixel mapping. Across FMS -> Swerve -> Field -> FMS the
subscription set is exactly each page's own topics plus ActivePage (3 / 5 / 4 / 3), with no rejected
subscribe.

<a id="touch-001"></a>
## TOUCH-001

A press held `>= 700 ms` (`kLongPressMs`) with the finger inside the tap-slop square for the WHOLE
press is a long press. The tracker arms it while the finger is still down and reports it exactly
once, at the mark, so the menu opens then, not on release. A finger that left the slop square, even
if it came back, is a drag and never arms. The release of an armed press reports nothing more (no
second long press, no tap, and no swipe if the finger then moves). Two quick taps are two plain
taps: there is no double tap. A hold with no sample at the mark (a dropped read) still reports on
release by its duration.

<a id="touch-002"></a>
## TOUCH-002

While a finger rests still toward a long press (`hold_in_progress()`), the board reports where it
came down and for how long, so a ring can fill from `kHoldFeedbackStartMs` (300 ms, a brief touch
shows nothing) to `kLongPressMs`. It ends when the finger lifts, moves out of the slop square (and
stays ended if it comes back) or the press arms. The touch controller is read every 10 ms, so the
ring advances in many steps.

<a id="touch-003"></a>
## TOUCH-003

One `[touch] ...` line per lift on the UDP trace channel (kind, duration, travel; a long press says
it opened the System menu at 700 ms), for tuning the gestures from real touches. It fits the board's
200-byte buffer for every gesture and costs nothing per poll.

<a id="sysmenu-001"></a>
## SYSMENU-001

The menu lists Diagnostics (a tap), Restart Robot Code, Reboot Systemcore, Save logs, Export logs
and Update firmware (each a hold). Diagnostics only involves the board and is always available;
every other row, Update firmware included, is refused while the Robot-contact lock holds — the robot
is enabled ("Robot is enabled"), or cannot yet be told apart from an enabled one ("Checking the
robot's state") — so the board never drops off the USB bus in the middle of a match. Restart and
Reboot need a Systemcore answering on port 1740 (a dev PC or a simulation has nothing there;
being NT4-connected is not enough), a robot that is not enabled and no FMS attached; the reason is
shown on the row ("Not connected to a Systemcore" wins, then "FMS is attached", then "Robot is
enabled"). An unknown robot state (ControlWord unreadable) does not block them: that is when robot
code is not running, which is what Restart is for.

<a id="sysmenu-002"></a>
## SYSMENU-002

Touch-down highlights the row in the same frame; after 250 ms of holding still the fill starts; at
1.5 s the action commits, once. Lifting early or moving past the slop cancels and never commits
later; a release before the fill started is a tap, which shows the row's hint instead. Lifting after
the commit neither undoes nor repeats it. Times survive the millisecond counter wrapping.

<a id="sysmenu-005"></a>
## SYSMENU-005

A request shows "Sending..." on its row (the fill stays full), then "Requested" for 1.5 s, after
which the menu closes; a failure shows why ("Couldn't reach the Systemcore", a write failure, a
timeout) for 3 s and never closes the menu, then the rows come back; no other hold row can start
meanwhile. A finished result is dismissed when the menu closes (and again when it opens), so a menu
reopened after "Requested" starts clean instead of closing itself again at once. Update firmware
shows "Rebooting..." for 200 ms (one frame) and then resets into BOOTSEL. A start the client refuses on the spot fails at once with the client's reason; a reset the Robot-contact lock refuses (the robot was enabled during the one frame) fails with "The robot is enabled".

<a id="sysmenu-006"></a>
## SYSMENU-006

Diagnostics, Restart Robot Code, Reboot Systemcore, Save logs, Export logs and Update firmware, top
to bottom, each hold row with its hint ("Hold to restart", "Hold to reboot", "Hold to save the
logs", "Hold - becomes a USB drive", "Hold - the board goes dark") and Diagnostics with none;
every row sits inside the safe-area margin and the first three are reachable without scrolling in
landscape and portrait, the X in the header's corner. A row that is not usable is dimmed with its
reason on its sub-line, is not a touch target (it does not even highlight) and does nothing; it
works again when the owner re-enables it. The running firmware is named at the end of the list.

<a id="sysmenu-007"></a>
## SYSMENU-007

A menu built with a finger already down (the long press) lets no row highlight, fill or commit
however long that finger stays, and starts listening only after it lifts and 450 ms have passed
since the menu opened; a finger that lifts at once still waits out the 450 ms.

<a id="sysmenu-008"></a>
## SYSMENU-008

The row highlights in the same frame as the touch; its sub-line says "Keep holding to ..." and its
fill starts after 250 ms and grows to the commit at 1.5 s, which reports the action once (a finger
still down, or lifted later, reports nothing more). Lifting early or moving past the slop cancels,
drains the fill and commits nothing, however long the finger then stays. A tap shows the hint in the
warning color for 800 ms and acts on nothing. While an action is in progress its row stays full and
says so, no other hold row can start, and when it ends without success the row takes another hold.

<a id="sysmenu-009"></a>
## SYSMENU-009

A tap on Diagnostics opens it; a tap on the X closes the menu without acting; both ignore a touch
before the menu is listening, and the X has the same 14 px invisible touch margin as the diagnostics
X. 20 s without a touch reports the menu idle, and any touch restarts the time. Opening and closing
it 20 times leaves the LVGL pool where it was and the top layer empty; the menu survives its overlay
being deleted under it.

<a id="touch-004"></a>
## TOUCH-004

The ring that fills under a finger resting toward the long press is centered on the finger (kept
inside the screen edge in both orientations), fills from empty to full over the hold and never past it,
never takes a touch (the page under it still gets the press), and gives everything back when
deleted.

<a id="diag-001"></a>
## DIAG-001

A 56 x 44 px X sits in the top right corner inside the safe-area margin, on the top layer (so it
belongs to no page and every touch elsewhere reaches the page), in both orientations. A touch within 14 px
of it on every side counts as a touch on it (an invisible margin: the drawn button is unchanged). It
acts on a tap only 450 ms after it appears (the finger that opened the page); building and deleting
it leaks nothing.

<a id="ctrl-001"></a>
## CTRL-001

Restart robot code is the 4-byte frame `00 02 1b 00` and reboot is `00 02 1b 01` on TCP port 1740:
length u16BE (2), type 0x1b, the request byte, as the Driver Station sends them. One request is the 11-byte greeting followed at once by that
frame, 15 bytes in ONE write: verified against a real Systemcore, where it restarted the robot
program (twice).

<a id="ctrl-002"></a>
## CTRL-002

One short-lived connection per request: the whole request is written the moment the connection opens
(a real Systemcore closes every port-1740 connection about 0.5 s after it opens, so waiting for its
reply first made every command miss), and the connection stays open 500 ms so the write is on the
wire. The Systemcore closing after the write is the normal end and counts as success.

<a id="ctrl-003"></a>
## CTRL-003

A refused or reset connection, a close before the request was written, a write failure or 5 s
without finishing ends the request as failed, with its reason. A close or error after the request
was written is success (a reboot kills the connection). Only one request runs at a time. Times
survive the millisecond counter wrapping.

<a id="flow-001"></a>
## FLOW-001

Powered on with no server, the Connecting splash is up and swipes (all four directions) do nothing.
Connecting shows the default page; a dropped link shows the splash again at once; coming back
returns to the page the robot last asked for (the default if it never asked).

<a id="flow-002"></a>
## FLOW-002

Left is next, right is previous, wrapping at both ends, never landing on a hidden page (diagnostics,
SafeAreaCalib, Connecting). Every change is an `ActivePage` request, the slide-in animation
runs to its end on the simulated clock, and a second swipe made before the first has landed
continues from the page the first asked for.

<a id="flow-003"></a>
## FLOW-003

With only the built-in tier nothing happens. With custom pages (published over NT4 as a robot would)
and camera pages, up goes built-in -> custom -> cameras -> built-in and down the other way; each
tier is entered at the page last shown in it, and left/right inside the custom tier cycles its
pages.

<a id="flow-004"></a>
## FLOW-004

The Pre-Match widget shows the number of active alerts; a tap on it opens the Alerts page through the
same request path as a swipe, so swiping carries on from there. A swipe that merely starts on the
widget swipes instead, and a long press on it belongs to the widget (it does not open the System menu).

<a id="flow-006"></a>
## FLOW-006

After the robot selects a page, the next swipe is relative to that page, not to the one the person
last swiped to; a request for an unknown page leaves the screen alone and swiping still works.

<a id="flow-007"></a>
## FLOW-007

Holding a finger still opens the menu at the 700 ms mark with the finger still down (not before, and
not by an early release); a controller NACK of up to three reads mid-hold does not cancel it. A
swipe right closes it and leaves the page where it was; no swipe navigates behind it, nor in the
hold-off after it closes; afterwards swiping works again.

<a id="flow-008"></a>
## FLOW-008

Tapping Diagnostics opens the page without touching the robot's request; page swipes do not leave
it; a swipe right or its X returns to the page it opened over; it stays up through a connection drop
and return.

<a id="disp-024"></a>
## DISP-024

While the Robot-contact lock holds (the robot is enabled, or cannot be told apart from enabled),
`robot_contact_touch_poll()` (`src/input/robot_contact_touch.cpp`) keeps the touchscreen off and the
border up.

- **Edge into the lock:** every LVGL input device is reset (a press in flight is released) and
  disabled, so widget taps and drags do nothing. Gestures (swipe, long press) come from the
  board driver, not LVGL, so `app_loop_ui_step()` drops them while `robot_contact_touch_blocked()`,
  and the hold ring is not drawn. The touch itself still counts as activity for the screen's dim
  policy, so it still wakes a dimmed screen.
- **Edge out:** input is re-enabled at once and the border is hidden.
- **When the border shows:** only while the lock holds and the robot is known to be enabled, which
  needs a connected NT4 link. Not on the Connecting splash after a drop (touch stays off for
  `kHoldAfterEnabledMs` but nothing is connected), and not while the robot's state is still unknown;
  it goes away the moment the robot disables, the link drops or the lock lifts.
- **The border:** `LVRobotEnabledBorder` (`src/widgets/lv_robot_enabled_border.h`): four 4 px strips along the edges and four quarter arcs at the rounded corners (radius
  `corner_radius_for_bezel(bezel_clearance)`, 28 px on the AMOLED), accent fill on `lv_layer_top()`. It
  is laid out from the display's size and again when that changes, so in portrait the sides span the
  full height. Its opacity is a triangle wave between 48 and 255 with a 2 s period, stepped by 8 and
  looked at every 20 ms, so only the eight pieces are redrawn, about 50 times a pulse. It never
  reaches zero opacity.
- **Closing screens:** the System menu and the diagnostics page (both left by touch only) are closed
  once the robot is known to be enabled, checked every 250 ms, not during the unknown-state grace.
- **Unknown state:** the first `kUnknownGraceMs` after connecting to a robot that publishes no
  ControlWord, touch is off and no border shows. After a reconnect the cached ControlWord is not
  trusted until it is stored again, and a new connection is evaluated at once, not on the next
  250 ms tick.
- **Not covered:** a page change written over NT4 is not touch and is not blocked. The border is up
  on camera pages too: the video is blitted inside the page's safe-area margin, clear of the edge
  strips (checked on the board with a live stream).

<a id="flow-009"></a>
## FLOW-009

Right after the board connects to a robot that publishes no ControlWord, the lock holds for
`kUnknownGraceMs`: a swipe and a long press do nothing, while a page written over NT4 still shows. Past
the grace a swipe changes the page and a long press opens the System menu.

<a id="page-056"></a>
## PAGE-056

`/Canary/ExcludedPages` (string[]) names built-in pages by key; other names, hidden pages included,
are ignored, and a value that is not a string[] excludes nothing. The list replaces the previous one
and is held in RAM only. An excluded page is absent from swiping, the page indicator,
`Status/PageKeys` and key lookup, so a request for it waits as an unknown key does, and the
page on screen being excluded gives way like a vanished page (PAGE-004). Where the default page is
meant (connect, leaving diagnostics, a vanished page) an excluded `Pre-Match` is stepped past.
`Pre-Match` is not excluded while no other page is a swipe target.

<a id="page-018"></a>
## PAGE-018

Both pages use the standard 8 x 4 grid (4 x 8 in portrait), with widgets that fill every cell:
landscape pairs the widgets two to a row (Radio ends with the bandwidth bar; System is CPU | Temp,
Disk | RAM, then OS and Faults each across a whole row), portrait stacks them one per row (System's
OS and Faults two rows apiece). Widgets tile the whole safe area without overlapping. A value is
right-aligned against its widget's far edge on one line and ordinary values are never truncated; a
Radio SSID too long for its widget ends in `...`. Every System value is shown in full in both
orientations, even the longest plausible ones (a 31-character OS name, a 99.9% load beside a 100.0
degree temperature, every fault at once): the OS and Faults rows are the only ones that may wrap (OS
to two lines in portrait, Faults to two lines in landscape and three in portrait), nothing ends in
`...`, and each label, its text and its widget stay inside the safe area.

<a id="rel-004"></a>
## REL-004

In a release image `boot_trace_mark("label")` records a code `(BOOT_TRACE_FILE_ID << 16) | __LINE__`
and does not evaluate or store the label; after a watchdog reboot the post-mortem USB manufacturer
string reads `mk<file>:<line>` (a dev image still prints the label). A file that marks must define
`BOOT_TRACE_FILE_ID` (a release build fails to compile without it) and be in the table in
`src/boot_trace.h` and `scripts/boot-trace-decode.py`, which turns a code back into the source line
(`--rev` for the release's git revision). The decoder and the table agreeing with the sources is
checked by the decoder's python tests.

<a id="cam-disp-015"></a>
## CAM-DISP-015

The stream counts frames it skipped for being larger than a frame buffer. For 5 s after the last
one the buffer size is named, so a stream that is too big for the board is not a silent loss.
States: none; caption while a picture draws (`>N KB skipped` replaces the camera name in the
one-line caption; the longer `Frames >N KB skipped` is 279 px at the caption's 24 pt font, wider than
the 268 px portrait caption, and a taller caption would be painted over by core1's blits); centered
with no picture (nothing decoded yet, or the stream stalled), a label of its own with the full advice
`Frames over N KB skipped (lower stream size or quality)` wrapped in the middle of the page. The
state follows whether a picture is drawing. No state changes the video area (a footer strip was
tried and dropped). A count that restarts at 0 after a reopen is not a skipped frame. The labels are
evaluated at the widget's 100 ms check (the warning shows, switches between caption and centered,
and the fault text appears within one check; the name returns 5.0-5.1 s after the last skipped frame); the stall
observer still runs once a second, so "No signal" timing is unchanged. A check that changes nothing
does not set or repaint either label, including a camera name that LVGL cuts with dots.
