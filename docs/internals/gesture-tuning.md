# Touch gestures, the System menu, auto-rotation, display dimming and tuning

The detail behind [architecture.md](../architecture.md#touch-gestures-rotation-and-display-power).

## Touch and IMU-driven auto-rotation

`FT3168Touch` (`src/drivers/amoled164/ft3168_touch.{h,cpp}`) polls the FT3168 over I2C for
finger count and position and registers an `LV_INDEV_TYPE_POINTER` LVGL input device (tap). It
classifies swipes in software from the same position samples (`src/drivers/common/touch_gesture.h`,
pure and host-tested). It deliberately does not use the FT3168's own hardware gesture-ID register,
which the vendor's own reference demo never exercises either.

The board layer only reports gestures. `handle_swipe_navigation()` in
`src/input/gesture_router.cpp` turns them into page changes by asking the page manager to request a
page (`page_manager_request_page()`, held on the board until what is asked of it changes, and written
to `/Canary/ActivePage` by a lone board; see
[docs/nt4-api.md](../nt4-api.md#setting-the-active-page)). It uses `src/pages/swipe_tiers.{h,cpp}`
(pure, host-tested: the tier table and the page-cycling logic), so it reuses `page_manager`'s
existing NT4-driven page-switching path rather than adding a second, competing one.

There are three swipe tiers, in a fixed cyclic order: built-in (skipping `diagnostics` and
`Connecting`), custom pages, and [discovered cameras](../architecture.md#cameras-and-core1).

- Left/right steps through the set the current page belongs to.
- Up/down steps to the next or previous tier in that order, wrapping around at the ends and
  skipping any tier with no page. With no cameras discovered, swiping stays between the built-in
  and custom tiers and never dead-ends. It resumes whichever page was last shown there, or that
  tier's first page the first time.
- A single tap isn't wired to any built-in behavior.
- A **long press** opens the System menu (below).

A swipe is a drag of at least 80 px (about 6 mm) or a fast flick (at least 40 px, within 300 ms, at
300 px/s or more). A short, slow drag is ignored rather than guessed at, so brushing the screen
doesn't change page. Under 24 px of movement is a tap. `TouchGestureTracker` in `touch_gesture.h`
owns the whole press/move/release sequence, including its timing, and is host-tested end to end.
`SafeAreaCalib` is never a swipe target (select it by writing its key to an `ActivePage` topic), the
same as `diagnostics`.

**The gesture vocabulary: swipes navigate, a long press opens the System menu, and each action in it is confirmed by holding its row.** There is no double tap and no 5 s hold: every tap is reported at once as a plain tap.

- The touch controller is read every 10 ms (`kTouchReadPeriodMs`, set on the touch input's LVGL
  read timer; LVGL's default is 33 ms) so the hold feedback below advances in many steps.
- A touch that only woke a dark screen is dropped.
- A swipe or a dark-wake touch that begins on a widget or button never clicks it.
- Where a touch landed comes from LVGL's own pointer, which keeps the last pressed point after the
  finger lifts (`page_manager_last_touch_is_on_long_press_owner()`). It hit-tests the page's
  widgets of a kind that owns a long press: command buttons, toggle switches, sliders, selectable
  widgets and the alert count. The decision is `hold_opens_menu()`, `src/input/hold_decision.h`.
- While a Selectable's picker is open (and for 450 ms after) **all** navigation is suppressed (see
  [The Selectable](../nt4-api.md#selectable)).

**A long press opens the System menu.** A press held 700 ms (`kLongPressMs` in `src/drivers/common/touch_gesture.h`) with the finger inside the 24 px tap-slop square for the whole press is a long press. The tracker arms it while the finger is still down and the board reports it once, at the mark. Its release reports nothing more, and a finger that then moves does not also swipe. A finger that left the square, even if it came back, is a drag and never arms.

From 300 ms of holding still (`kHoldFeedbackStartMs`) a ring fills under the finger (`src/widgets/lv_hold_ring.{h,cpp}`, driven by `system_menu_poll()` from the tracker's `hold_in_progress()` state through `canary_board_hold()`), so the menu is seen coming. Lifting or moving cancels it.

A long press opens nothing in these cases (the dispatch is in `src/input/gesture_router.cpp`):

- On a widget that acts on a touch (a command button, a toggle, a slider, a selectable widget): the press belongs to that widget.
- While another modal is open.
- Over a live camera page: its frames are blitted straight to the panel and would paint over the menu, so swipe to another page first.

The FT3168 NACKs the occasional read in normal operation. A failed read while a finger is down is therefore held through as that finger staying put, for up to three reads (`FT3168Touch::read_point()`, `kMaxHeldDroppedReads`). Read as "lifted", it would cancel about one hold in ten.

The menu is a full-screen overlay on LVGL's top layer (`src/system_menu/lv_system_menu.{h,cpp}`, the pure logic in `src/system_menu/system_menu_state.h`, the owner and the actions in `src/system_menu/system_menu.{h,cpp}`), registered with `page_modal` so page swipes are suppressed while it is open and for 450 ms after. A header holds the X and the title over a scrolling list: **Diagnostics** (a tap), **Restart Robot Code**, **Reboot Systemcore**, **Save logs**, **Export logs** and **Update firmware** (each a hold), then a line naming the running firmware. The rules, each pinned by `test_system_menu_state` / `test_lv_system_menu` (`docs/internals/behavior.md` SYSMENU-001..011):

- *Hold to confirm, with staged feedback.* The row highlights in the same frame as the touch, its sub-line says "Keep holding to ..." and its fill starts after 250 ms of holding still, and the action commits at 1.5 s, once. Lifting early or moving past the slop cancels and drains the fill; a tap shows the row's hint for a moment and acts on nothing. One action at a time: while one is on its way the other hold rows rest.
- *The finger that opened the menu is ignored.* The long press opens the menu with the finger still down, wherever it lands; no row reacts until that finger has lifted and 450 ms have passed since the menu opened.
- *Availability.* Diagnostics involves only the board and is always available. Every other row, Update firmware included, is refused while the Robot-contact lock holds (the robot enabled, or its state not yet known), so the board never drops off the USB bus mid-match. Restart Robot Code and Reboot Systemcore also need:
  - a Systemcore answering on TCP port 1740 (the Alerts client has a fresh snapshot; a dev PC or a WPILib simulation has nothing there, and being NT4-connected is not enough);
  - a robot that is not enabled, and no FMS attached (both from the ControlWord, `robot_contact::state()`).

  An unavailable row stays in place, dimmed, with its reason on its sub-line ("Not connected to a Systemcore", "FMS is attached", "Robot is enabled"). An unreadable ControlWord (NT4 down) does not block them: that is when robot code is not running, which is what Restart is for.
- *Backing out never performs anything.* The X, a swipe right (`system_menu_try_consume_gesture()`) or 20 s without a touch closes the menu back to the page it opened over, unchanged. Only a vertical drag scrolls the list.
- *Save logs / Export logs* (the saved-logs feature, see [saved-logs.md](saved-logs.md)). Save logs needs a Systemcore answering, a robot that is not enabled (FMS attached is fine: that is the after-match case), no camera page up and a flash with a log region; its row shows "Saving N%", then "Saved" or why it failed. Export logs needs saved logs and a robot that is not enabled (like Update firmware, it involves only the board): it restarts the board as a read-only USB drive, and the row says how many bundles are saved. **The automatic save after an FMS match (a separate, non-menu path) is not tested with a real FMS.** Pure rules in `system_menu_state.h` (`test_system_menu_state`); the store itself is `src/log_store/`.
- *Restart Robot Code / Reboot Systemcore* send the same 4-byte frames the Driver Station's Settings page sends on TCP 1740 (`00 02 1b 00` / `00 02 1b 01`).
  - `src/systemcore_control/systemcore_control_session.h` (pure, `test_systemcore_control_session`) holds the bytes and the one-shot session: connect, then ONE write of the Alerts client's 11-byte hello followed at once by the 4-byte frame, leave the connection open 500 ms, close, give up after 5 s.
  - It cannot wait for the Systemcore's reply first. A real Systemcore sends its snapshot within about 0.2 s and closes every port-1740 connection about 0.5 s after it opened, whatever the client does, so a command sent a second later (the first version did) never arrives and the row says "Couldn't reach the Systemcore".
  - `systemcore_control_client.cpp` is the lwIP glue (a separate connection from the Alerts client's).
  - The row shows "Sending...", then "Requested" and the menu closes, or why it failed ("Couldn't reach the Systemcore", ...) and the rows come back.
  - There is no authentication on that port, so the on-screen hold is the only safeguard, and there is no NT4 or other remote trigger for these actions. Nothing is stored: the board is stateless.
- *Update firmware* resets into USB BOOTSEL (`bootsel_trigger_enter()`, the same path as the NT4 trigger in dev builds, which shows "Rebooting..." for one frame first).

**The diagnostics page** is opened by the menu's Diagnostics row. `page_manager_show_diagnostics()` remembers the page it opened over and publishes nothing to NT4, so the robot's own page request is left alone.

It is closed by an X in its corner or a swipe right (`page_manager_leave_diagnostics()`). That returns to the page it opened over; to the Connecting splash if there is no server; or, if it was opened over the splash and a server has come up since, to the page the robot requests, else `Pre-Match`.

The X is `src/widgets/lv_exit_button.{h,cpp}` placed by `src/pages/diagnostics_exit.{h,cpp}`, which shows it whenever the diagnostics page is on screen. The page's grid keeps that corner clear (`src/pages/builtin/diagnostics.json`). While the page is on screen it is a modal (page swipes do nothing), and neither the NT4 connection coming up or going down nor the robot's page requests move it (`page_manager_show_held_page()`; the requests are acted on once it is left). Host tests: `test_page_activation_memory` (the page logic), `test_lv_exit_button`.

### Tuning the touch gestures

Every finger-lift prints one `[touch]` line on the UDP trace channel (`src/boards/amoled164/board_touch_trace.cpp`, formatted by the host-tested `touch_trace.h`; flash-resident, nothing per poll), so the thresholds (`kLongPressMs`, `kHoldFeedbackStartMs`, the tap-slop square, the swipe distance and flick limits in `src/drivers/common/touch_gesture.h`; `kFillStartMs`, `kConfirmMs`, `kSettleMs` in `system_menu_state.h`) can be tuned from real touches. Watch it with `python ./scripts/udp-log-listen.py --port 6810` (or the Systemcore-side listener in the `systemcore-remote` skill when the board is on a Systemcore) and filter on `[touch]`:

```
[touch] tap dur=80ms travel=3px
[touch] LONG PRESS dur=910ms travel=1px (opened the System menu at 700 ms)
[touch] swipe left dur=120ms travel=95px
[touch] ignored drag dur=400ms travel=50px
```

`dur` is finger down to finger up; `travel` is how far the finger moved during the press. If a natural press-and-hold on the glass prints `ignored drag` or `swipe` instead of `LONG PRESS`, the finger rolled more than the slop square: a larger `kTapMaxMovementPx` (which also loosens what counts as a tap) is the knob. A tap that only woke a dark screen is marked `[woke the screen, dropped]`. Rebuild and flash after changing a constant; `test_touch_gesture` and `test_system_menu_state` pin the boundaries, so update their expected values with it. Never tune any of this without the hardware: the numbers shipped are first guesses (hold 0.7 s, fill from 250 ms, commit at 1.5 s).

**Page indicator.** After any page change a small overlay appears for about 1.5 s (1.2 s hold, then a
fade): the page's name and one dot per page in its tier, the lit dot being the page on screen, plus a
column of bars at the right edge for the tier when more than one tier has pages. It is an
`LVPageIndicator` (`src/widgets/lv_page_indicator.{h,cpp}`, rules in `lv_page_indicator_format.h`)
on LVGL's top layer, so it never intercepts touch. It isn't shown on `diagnostics`, on `Connecting`, on `SafeAreaCalib`,
or on a camera page (camera frames are blitted past LVGL and would overwrite it). `page_manager`
drives it; `scripts/render-preview.py --scene fms_indicator_amoled164` renders it.

**Swipe animation.** When a swipe changes the page, the new page glides in over about 0.2 s from
the side the swipe is heading toward: a left swipe from the right, a right swipe from the left,
up from below, down from above. Left/right (and up/down) are exact mirror images at every instant;
the motion eases out and never overshoots or bounces, and ends exactly at rest. Only the incoming
page moves (no second page is built and no fade is used, since an opacity change needs an extra
full-screen buffer in LVGL). The maths and constants are `src/pages/page_transition.h`, host-tested;
the swipe handler passes the direction it swiped to `page_manager_request_page()` (`swipe_navigation.cpp`). Only swipes animate: a page change made by robot code, a reconnect or
a fallback, a camera page, and any change not following a swipe within 0.5 s are instant. (The Field map is pre-converted to the page's draw size so it slides smoothly: see [gotchas.md](gotchas.md#field-map-asset-is-pre-converted-to-the-pages-exact-draw-size).) To turn
it off, build with `python scripts/build.py --page-transitions off` and reflash. Touch swipes never
*drag* a page: the page's containers are not scrollable (a drag-and-bounce used to appear when the
burn-in shift gave the page container a couple of pixels of scrollable overflow), and
`PAGE-014`'s test simulates drags on every page, orientation and shift position to keep it so.

**Screen on / dim / off (burn-in protection).** The screen should be visible as much as possible;
the only reason to dim or turn it off is to protect the AMOLED, so every rule is an exception to
"on" and anything not named leaves it on. The rules are one table at the top of
`src/display_power/display_power_policy.h`, each situation with a schedule, and every timing is in
`src/display_power/display_power_config.h`:

| Situation | Screen |
| --- | --- |
| robot enabled, attached to the FMS, board moving | dims after 15 s, **off** after 60 s |
| robot enabled, board moving | dims after 15 s |
| robot disabled, board still | dims after 60 s, **off** after 600 s |
| a held-on page (a live camera page) | on |
| anything else (e.g. enabled but sitting still, disabled but being carried, or the robot not known because NT4 is not connected) | on |

A touch, a swipe or a page change (including one made by robot code) turns the screen on at once and
restarts the clock, as does the situation changing.

"Moving" means that, within the last 5 s, an accelerometer sample (read every 200 ms) either jumped
about 0.12-0.2 g from the previous one, or belongs to sustained *vibration*. Vibration is when the
running average of how far samples stray from a slow gravity estimate is above ~0.02 g (back off
below ~0.0125 g). The second rule is what a robot driving at constant speed produces, and a slow
carry or tilt. See [Tuning motion detection](#tuning-motion-detection-on-a-robot).

The robot's state comes from `/DriverStation/ControlWord` (`robot_contact/robot_contact.cpp`; a
permanent NT4 subscription that the FMS page shares). With no NT4 connection (or no ControlWord
value) the robot is *unknown* and the screen stays on.

Darker is a short ramp, brighter is instant; "off" switches the panel itself off (DISPOFF) once the
ramp reaches zero. A touch that begins on a dark screen only wakes it: its gesture is dropped, so a
blind swipe can't change the page. Each change of level is written to the debug trace log with its
reason, e.g. `[display] ON -> DIM (enabled+moving, 15 s)`. Each change of situation is logged too
(`[display] situation other -> disabled+still`), which shows why a bench board is or is not
stepping down.

#### Tuning motion detection on a robot

The motion constants are in `src/drivers/common/imu_motion.h` with the detector, all as fractions
of the sample's own size (about 1 g at rest), so none depends on the sensor range:
`kMotionJumpDivisor` (8: the jump rule), `kVibrationEnterDivisor` (50) and
`kVibrationExitDivisor` (80) (the vibration level's on/off thresholds), `kVibrationCapDivisor`
(16: one sample's stray is capped at 1/16 so a single bump cannot fake vibration),
`kVibrationMeanShift` / `kVibrationLevelShift` (3 and 3: both averages are 8 samples,
1.6 s). The hold time `kMotionHoldMs` (5 s) stays in
`src/display_power/display_power_config.h`. The shipped values rest on assumptions, not measurements: QMI8658 noise
at rest of ~2-3 mg RMS per axis (a vibration level of about 8/1000), and a robot at constant speed
shaking ~0.01-0.05 g RMS per axis (a level of about 25-120/1000).

1. Build and flash as usual, then `python scripts/udp-log-listen.py --port 6810`.
2. Every 10 s the board prints one line, for example
   `[imu] 10 s: vib mean=8 peak=12 jump peak=9 (/1000) moving=0/50 enter=20 exit=12`.
   `vib` is the vibration level and `jump` the biggest sample-to-sample change, in 1/1000 of the
   sample's size (about 1 mg at rest); `moving=a/b` is how many of the window's samples counted as moving.
3. Board still on the table: `vib mean` should sit well under `enter` (expect single digits) with
   `moving=0/50`. If it does not, raise the threshold (a smaller `kVibrationEnterDivisor`) or look for a shaking mount.
4. Robot enabled and driving at a constant speed (not accelerating): `vib mean` should be above `enter`
   and `moving` close to `50/50`. If it reads under `enter`, the vibration there is quieter than assumed:
   lower the threshold (a larger `kVibrationEnterDivisor`, keeping the still `vib peak` at least 2x under it)
   and re-check step 3.
5. The screen then follows the `[display]` lines: `enabled+moving` dims after 15 s.

To turn the whole feature off, build with `python scripts/build.py --display-power off` (or
`-DCANARY_DISPLAY_POWER_MANAGEMENT=OFF`) and reflash: the screen is then never dimmed or turned
off. `kAllowDim` / `kAllowOff` in the config header remove one level at a time. The policy
(`display_power_policy.h`), motion detection (`imu_motion.h`), the robot-state decode
(`robot_contact/robot_state.h`), the panel-output state machine (`board/board_display_power.{h,cpp}`) and the NT4
feed are all host-tested without hardware. A runtime brightness or panel-power change is a panel
command, so it takes the same bus ownership an LVGL flush or camera blit holds.

To limit burn-in further, `page_manager` also nudges the page content by up to
2 px along a slow orbit, one step every 2 minutes (`drivers/common/display_pixel_shift.h`).
`PAGE_MANAGER_SAFE_AREA_INSET_PX` is therefore the calibrated bezel clearance
(`kPageBezelClearancePx`, 8) plus that amplitude, so shifted content never gets closer to
the bezel than what was measured on the panel; a host test checks this on every built-in page, in
both orientations, at every step of the shift.

`QMI8658Imu` (`src/drivers/amoled164/qmi8658_imu.{h,cpp}`) reads the onboard IMU's
accelerometer over the same I2C bus (gyro/magnetometer unused) and classifies which of the
display's 4 rotations should be "up" from the gravity vector
(`src/drivers/common/imu_orientation.h`, pure and host-tested). `board_amoled164.cpp`'s
main-loop poll samples this at the standard ~200ms non-animated-widget cadence and only calls
the display driver's `set_rotation()` once a new orientation has read consistently for 500ms
straight (`ImuOrientationSettler` in the same header: it owns the debounce, resets on a flat or
failed read, and commits nothing while `/Canary/RenderOrientation` pins the rotation; host-tested
in `test_imu_orientation`), so the display doesn't flip mid-transition while the board is being picked up or on a
transient near-45-degree tilt. Confirmed on real hardware across all 4 physical orientations.

The IMU's choice can be overridden over NT4: `/Canary/RenderOrientation` (`dynamic` | `landscape` |
`portrait` | `landscape-flipped` | `portrait-flipped`, see [docs/nt4-api.md](../nt4-api.md#render-orientation)).
`src/orientation/render_orientation_feed.cpp` (flash-resident, generation-gated like the accent feed)
reads it from the shared `/Canary/` prefix subscription and calls
`canary_board_set_render_orientation()`; the pure string parsing is
`src/drivers/common/render_orientation.h` and the mapping to a panel rotation is
`amoled164_override_rotation()`. A pinned orientation calls `set_rotation()` at once and makes
`canary_board_poll()` skip its debounced commit (the accelerometer is still read, for motion/wake);
`dynamic` resets the debounce and hands control back. It is not persisted and survives an NT4
disconnect. On the experimental LCD147 board the call is a no-op (no IMU, rotation fixed at init). Page layout,
the Field map's turn, camera blits and swipe direction all follow the display's rotation, so they
need no knowledge of where it came from.

Both chips are on I2C1, sharing a bus that came up during bring-up with a slave stuck holding SDA low from an incomplete power-on transaction — `recover_i2c_bus()` (`src/boards/amoled164/board_amoled164.cpp`) runs the standard I2C bus-recovery clock-out sequence once, before either chip is touched, rather than relying on incidental recovery. Every transfer uses the SDK's `i2c_*_timeout_us()` calls (5 ms), never the plain blocking ones, which spin forever on a held bus. A timeout, or 3 failures in a row, makes `canary_board_poll()` re-run that recovery and re-initialize the peripheral, at most once a second. An isolated NACK doesn't: the FT3168 NACKs one read every ~13.5 s in normal operation, and always NACKs the first transfer after `init()` wakes it, so `init()` retries its ID read.
