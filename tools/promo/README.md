# Promo video pipeline

Makes the Canary promo video from **the real firmware code**, deterministically, from two text files. No
screen recorder, no editor timeline: change a line, re-run, get a new video.

Needs `pip install -r tools/promo/requirements.txt` first (numpy and PyYAML are promo-only, so
`scripts/requirements.txt` leaves them out).

```
python tools/promo/promo.py build                 # 1080p60 -> dist/promo/canary-promo.mp4
python tools/promo/promo.py build --preset draft  # 720p30 -> dist/promo/canary-promo-draft.mp4 (~2 min)
```

| File | What it controls |
| --- | --- |
| `scenarios/promo.txt` | **What the board does**, second by second: robot data, swipes, taps, alerts, CAN faults, camera. |
| `storyboard.yaml` | **How it is filmed**: camera zooms/pans, spotlight callouts, captions, title cards. |
| `pages/*.json` | The example **custom pages** the "robot" publishes, in the promo's own compact form (`grid_cols`, `col`/`row`, optional spans; the promo renderer fills the defaults), not the strict `/Canary/Pages` format in `examples/pages/`. |

The two files share time through `mark` lines: the scenario says `12400 mark to_fms`, the storyboard says
`at: to_fms+0.2`. Move a beat in the scenario and its zoom and caption move with it.

## How it works

```
scenario.txt ─► promo.py (expands macros) ─► promo_render ──► frames-<preset>.rgb + events-<preset>.json
                                              (real firmware       │  (456x280 panel pictures; marks, taps,
                                               page code)          │   swipes, page changes with times)
storyboard.yaml ─────────────────────────────────────────────────► compose.py ─► ffmpeg ─► .mp4
```

`promo_render` (`tools/promo/promo_render.cpp`, built by `tools/lv_preview/CMakeLists.txt`) links the **real**
`page_manager`, `page_registry`, every NT4-bound widget, the real NT4 announce/binary-frame decoders and topic
table (fed by `tests/drive/nt4_server_sim.h`, the simulated robot server `test_scripted_drive` uses), the real
swipe-navigation rules and slide animation, and drives LVGL's pointer input so a tap really presses the real
widget. A change to a page layout, a widget or the theme shows up in the next render. What is a stand-in:

* the lwIP transport (`promo_nt4_table.cpp`, a copy of the test fake that also accepts selectable writes);
* the Systemcore / radio / diagnostics rows (`promo_providers.cpp`), scripted or played back from a capture;
* the **camera picture**, which the firmware draws on core1 straight to the panel, outside LVGL. The renderer
  blits supplied footage where `camera_layout` puts it, following the page's slide animation.

Time is a hand-driven clock, so a run takes seconds and is identical every time.

## Everyday tasks

| I want to… | Do |
| --- | --- |
| Rebuild after editing the storyboard | `promo.py build` (the firmware render is cached; only compositing re-runs) |
| Check one moment | `promo.py still 12.5 --preset draft` → `build/promo/still.png` |
| Find panel coordinates for a zoom/callout | `promo.py peek 5600 7300 --preset draft` → `build/promo/peek.png` (2x contact sheet of the raw panel; tiles are 456x280 at 2x, so halve the pixel you read) |
| See the expanded scenario | `promo.py scenario` |
| Add a page to the tour | add `swipe left` + `mark to_x` in the scenario, then camera keys / a caption in the storyboard |
| Add a feature that is new in the firmware | it is already rendered: add scenario lines that exercise it (new topics, a tap), then film it |
| Re-time everything | edit times in the scenario; storyboard anchors follow the marks |
| Change the look (accent, bezel) | `storyboard.yaml` `accent`, `device` |
| Music | `promo.py build --audio track.mp3` (faded out over the last 2 s; none is shipped) |
| 4K | `promo.py build --preset 4k` |
| Short GIFs of each feature (for the site and posts) | `python tools/promo/make_gifs.py` cuts them from the finished video into `site/public/media/gifs/` (scene list inside; needs a finished `promo.py build`, plus ffmpeg and gifsicle). Sized for the docs pages, about 1 MB a clip. |

After changing firmware sources (a widget, a page), the next `promo.py` call rebuilds `promo_render` itself.
First-ever run compiles LVGL (a few minutes). Needs: CMake + a C++ compiler (MSVC on Windows), Python with
`numpy`, `Pillow`, `PyYAML`, and `ffmpeg` on PATH. Outputs go to `build/promo/` and `dist/promo/` (both ignored).

## Scenario language

One event per line: `<ms> <verb> <args…>`. `#` starts a comment. Lines may be in any order (sorted before
use). Arguments are split on spaces; write a space inside an argument as `%20`.

**The simulated robot** (verbs of `tests/drive/nt4_server_sim.h`; see its header for the full list):

| Verb | Meaning |
| --- | --- |
| `announce <id> <topic> <type>` | the server announces a topic (`struct:Pose2d`, `string[]`, …) |
| `connect` | the board's NT4 session opens: the page switches from the Connecting splash to Pre-Match |
| `clock_sync <rtt_ms>` | clock handshake (so published values get valid timestamps) |
| `control ds enabled teleop` | publish the DriverStation ControlWord (flags `ds enabled estop fms auto teleop`) |
| `bool <topic> true` | publish a boolean (topic must be announced) |
| `streams <topic> <a> <b>…` | publish a `string[]` (selectable options, camera streams) |
| `stream <ms> <hz> drive <x> <y> <deg> <m/s> [rad/s]` | the robot drives at a constant twist, publishing `/DriveState/{Pose,Speeds,ModuleStates}`; `-` continues from where the last stream ended |
| `page <key>` | the robot writes `/Canary/ActivePage` |

**Gestures and board state** (`promo_render.cpp`):

| Verb | Meaning |
| --- | --- |
| `swipe left\|right\|up\|down` | a swipe, handled exactly like `handle_swipe_navigation()` in `src/input/gesture_router.cpp` (left/right = pages in a row, up/down = rows: standard → custom → cameras). The finger is drawn for the 240 ms before this time. |
| `tap <x> <y>` | a touch at panel coordinates; presses the real widget under it (Selectable widget, picker row, button group) |
| `drag <x0> <y0> <x1> <y1> <ms>` | a finger drag that scrolls a list (the auto picker: the chosen auto is the last option, so it takes a scroll) |
| `menuopen <x> <y>` | a long press at (x, y): the real hold ring fills from 300 ms and at 700 ms the real System menu (`src/system_menu/lv_system_menu.cpp`) opens; the finger lifts 350 ms later. Press somewhere that does not act on a touch (a Code Running widget, not a button). |
| `menuhold restart\|reboot\|update\|diag <ms>` | a finger held on that row of the open menu for `ms` (1700 commits a hold row): the real view highlights it, fills it and commits at 1.5 s. The menu then shows Requested and closes, with the same pure logic `system_menu.cpp` uses (`PendingAction`, `availability_reason()` on the real ControlWord decode, so a robot that is enabled shows the robot rows dimmed). The robot's reaction is your own lines after it (`prov sys.code_running 0`, `disconnect`...). |
| `mark <name>` | names this instant for the storyboard |
| `set double\|bool\|string <topic> <value>` | publish a value directly (`bool` takes 0/1) |
| `gen <topic> sine <mid> <amp> <period_s> [phase]` | a value that keeps moving (sine); `gen prov:<key> ...` moves a board-side provider value instead of a topic (`prov:sys.battery`, `prov:radio.bandwidth`) |
| `gen <topic> ramp <start> <per_second> <floor>` | a countdown (match clock) |
| `alert <index> <Group/level/text> on\|off` | a Systemcore alert (level 0 HIGH, 1 MEDIUM, 2 LOW) |
| `can <bus 0-4> ok\|fault\|unknown <util%> [fd]` | a CAN bus's state on the Overview page |
| `prov <key> <text>` | a text row, e.g. `prov radio.signal -52%20dBm`. Keys: the table in `promo_providers.cpp` (`sys.*`, `radio.*`, `diag.*`) |
| `accent <RRGGBB>` | change the UI accent color (the `/Canary/AccentColor` feature) |
| `camerapage <name> [footage#]` / `camera live\|off` | register a camera page / start its picture |
| `disconnect` | NT4 drops (the board returns to the Connecting splash) |
| `end` | end of the video (ms) |

**Macros** (expanded by `promo.py`, not the renderer):

| Verb | Meaning |
| --- | --- |
| `custompages <file.json…>` | publish the pages in `pages/` (paths relative to `tools/promo`). Put it **after** the lines that create the topics the pages show, so widget kinds are inferred from them. |
| `drift <t0> <t1> <step_ms> <mid> <amp> <period_s> <line with {v}>` | emits `<line>` every `step_ms`, `{v}` = a slow sine value. `drift 28400 34000 1000 -49 4 5 prov radio.signal {v:.0f}%20dBm` |
| `autopath <t_ms> <m/s> <limit_s>\|- <BLine path json...>` | drive the robot along BLine path files (paths relative to `tools/promo`; the shipped `autos/outpost_bump_*.json` are a real 2026 robot's OutpostBump auto). The path is smoothed (Catmull-Rom) and the heading follows the direction of travel; the robot stops at the end. |
| `<t> gap <ms>` | reading time: everything written with a time **later than t** is pushed back by `ms`. Used after each swipe so a caption can be read before the camera zooms. Marks move with their lines, so the storyboard follows. Several gaps add up. |
| `include <file>` | splice another scenario (e.g. a hardware capture), times shifted by this line's time |

The Connecting splash's look is a provider too: `prov conn.mode reconnecting` (a drop: only the server it used is listed, "Reconnecting") or `first` (the default, looking for the first server).

Lessons baked into `promo.txt`: selectable data arrives ~0.5 s after the page appears (as with a real robot);
a tap on a selectable option is "sent" and the robot confirms it 350 ms later (the orange "unconfirmed" ring
turns into a check); a swipe's page change lands when the swipe ends.

## Storyboard reference

All times: seconds, or `"<mark>"`, `"<mark>+0.4"`, `"<mark>-1.2"`. Rectangles: `[x, y, w, h]` in panel px,
or a name from `regions:`.

```yaml
camera:
  start: {zoom: 1.0, focus: [228, 140]}        # zoom 1 = the Board fills ~62% of the frame width
  keys:                                         # in time order; each key moves FROM the previous target
    - {at: 4.9, dur: 1.1, fit: selectable, fill: 0.74}     # fit a region so it fills 74% of the frame
    - {at: 10.8, dur: 1.2, zoom: 1.0, focus: [228,140]} # or an explicit zoom + focus point
    # optional: ease: smooth (default) | out | linear
callouts:   # spotlight: dims everything but `rect`, outlines it in the accent color
  - {at: to_fms+0.3, dur: 1.5, rect: indicator, dim: 0.55, pad: 6, radius: 10}
captions:   # lower-third; bottom-left default, or pos: bottom-center | top-left | top-center
  - {at: 3.3, dur: 2.6, text: "…", sub: "…"}
cards:      # full-frame title cards; the Board is hidden while one is up
  - {at: 0.3, dur: 2.5, title: "Canary", sub: "…", fade: 0.7}
orientation:   # the board is physically turned; the scenario is also rendered in portrait for this window
  - {at: rot_to_portrait,  dur: 1.4, to: portrait}
  - {at: rot_to_landscape, dur: 1.4, to: landscape}
scenes:     # full-frame scenes; the Board is hidden while one is up (see below)
  - {at: flasher, dur: 18.0, fade: 0.7, clip: flasher, crop: [440, 0, 720, 900], box: [0.0, 0.17, 1.0, 0.80]}
footage:    # camera pictures, in `camerapage` order
  - {source: synthetic, seconds: 12, phase: 0}        # or a video path relative to tools/promo
```

Rules that keep it looking deliberate:

* **Keys must not overlap**: a key starts from the previous key's *target*, so overlapping moves jump.
  `compose.py` prints a warning naming the two keys. Leave ≥ ~1 s of settled camera before a swipe so the
  finger and the slide read clearly.
* A caption over a zoomed screen gets a dark band behind it automatically; still, keep long captions to
  zoom-1 moments.
* Zoom beyond ~3x gets soft: the panel is only 456x280 and the font is bitmap. Prefer 1.5–2.5x (`fill` 0.6–0.9).
* Easing is smootherstep (no velocity at either end) and zoom interpolates geometrically, so pushes feel even.

## The web flasher and page builder scenes

`scenes:` entries with a `clip:` play a recording of the REAL pages in Chromium (`web/record.mjs`, Playwright from
`site/node_modules`), made by `promo.py` into `build/promo/clips/<name>.webm` and re-recorded when `web/*`, the
flasher's `public/` or its TypeScript changes. `web/stage_site.py` builds the site into `build/promo/site` and signs
a release of `dist/release/canary.uf2` with a **throwaway key** (the real signing key is never involved).

What is real: the shipped pages, the signature check, the erase/write/verify flow, the page builder's own parser and
WebAssembly page code (the existing `site/public/pagebuilder/` build; the script does not rebuild it). What is
not: a headless browser has no board, so `web/usb_mock.js` gives the page a `navigator.usb` whose device is the
flasher's own test simulator (`MockDevice`), paced to roughly USB speed, and the pointer is a drawn arrow. `crop` is in clip pixels, `box` in fractions of the frame. `node tools/promo/web/record.mjs shots` writes
screenshots of both pages. The scenario's `flasher` and `builder` marks must leave each clip's duration before the
next mark; captions are normal `captions:` entries timed against the clip.

## Camera footage

The shipped storyboard uses **synthetic** footage (`make_footage.py`): a grayscale drive-up to AprilTag-style
markers with a detector overlay. It is generated, not recorded. For a release video, record real footage and
point `footage:` at it (it is scaled/cropped to 320x200 @ 25 fps, the size the board's decoder shrinks a
Limelight stream to). `scripts/dev/mjpeg-test-server.py` serves the attached USB camera; `ffmpeg` can record it.

## Hardware captures (Systemcore, radio, robot)

Everything on the Overview / System / Radio pages is scripted by default (representative values, not
measurements). To use real values:

```
python tools/promo/capture.py --host <systemcore-ip> --port 6810 --hub --seconds 30 --out tools/promo/captures/systemcore.txt
python tools/promo/capture.py --host <robot-or-sim-ip> --topic /Robot/Battery/Voltage --seconds 30 --out tools/promo/captures/robot.txt
```

then add `32800 include captures/systemcore.txt` to the scenario (and delete the scripted `prov`/`drift`
lines it replaces). The hub capture covers CPU, temperature, storage, RAM, OS, eMMC, team and battery.
**Not automated:** CAN bus health/utilization and the radio's signal/SNR/trip: script them with `can` and
`prov radio.*` lines, or add a capture for them once their sources are scriptable. `capture.py` has not been
run against a live Systemcore yet: check the first file it writes. For WPILib simulation data, run the robot sim, point `capture.py --host 127.0.0.1` at it, or feed
the sim into the board path directly with `scripts/nt4-client.py`.

## Files

| Path | Role |
| --- | --- |
| `promo.py` | the driver: macro expansion, caching, calls everything else |
| `promo_render.cpp`, `promo_nt4_table.cpp`, `promo_providers.cpp` | the headless firmware player (target `promo_render` in `tools/lv_preview/CMakeLists.txt`) |
| `compose.py` | device, camera, callouts, finger, captions, cards, encoding |
| `make_footage.py` | camera footage |
| `capture.py` | hardware / robot data capture |
| `peek.py` | raw frame contact sheets |
| `assets/fonts/` | Montserrat (SIL OFL), the UI's own typeface, for captions |

`promo_nt4_table.cpp` is a copy of `tests/fakes/fake_nt4_real_table.cpp`; if that fake changes, merge the change.
`kCameraCaptionHeight` in `promo_render.cpp` mirrors `NT4CameraStream::kCaptionHeight`.

## Known quirks

* The first run of `promo.py` compiles LVGL; later runs only rebuild what changed.
* **Smooth lines are promo-only.** The firmware draws the swerve chassis, arrows and the Field robot with square "stamps" (`src/widgets/lv_stamped_draw.h`), chosen for on-device cost; at the panel's pixel density that is fine, but a video zooms it 4-6x and the stamps show. `promo_render` is built with `CANARY_PROMO_SMOOTH_LINES`, which draws the same shapes with LVGL's antialiased line/triangle. The real Board looks like the stamped version. LVGL here runs with `LV_USE_FLOAT 0`, so endpoints are whole panel pixels (the same as on the Board).

## The orientation scene (portrait)

`orientation:` in the storyboard turns the Board a quarter turn and back. `promo.py` renders the same scenario a
second time with `promo_render --portrait`, but only for the seconds the scene needs
(`--frames-from/--frames-until`, saved as `frames-<preset>-portrait.rgb`), and `compose.py` rotates the Board
sprite between the two, swapping the picture to the upright portrait layout late in the turn (the way the IMU
settles and the screen re-flows). Notes:

* The portrait render replays the same scenario, but a touch lands on different widgets in portrait, so the
  scenario puts the board on the right page with a `page` line just before the scene (`page System`).
* Camera zoom keys do not apply in portrait (the Board stays at zoom 1, centered); keep a zoom-1 stretch
  around the scene.
* Pinning an orientation is `/Canary/RenderOrientation` (docs/nt4-api.md, "Render orientation"); the scene's
  second caption names it. The video shows the auto-rotating case; pinned looks identical on screen.

