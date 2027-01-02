# Changelog

All notable changes to the Canary firmware are recorded here, newest first. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and versions follow
[Semantic Versioning](https://semver.org/). `python scripts/release.py bump` turns the
`[Unreleased]` section into a dated release section; the release notes published with a release
are that section. See [docs/releasing.md](docs/releasing.md) for the whole procedure.

Write entries for the people who flash the firmware (what changed on the screen, on the wire, in
how it is flashed), under `### Added`, `### Changed`, `### Fixed`, `### Removed` or `### Notes`.
Keep `## [Unreleased]` as the first section, even when it is empty.

## [Unreleased]

### Added

- Several boards can be on one robot. With one, nothing changes. With more, the `/Canary/` topics
  still reach every board, and each has a six-character Device ID, shown on its `Connecting` screen
  and Diagnostics page, whose `/Canary/Devices/<id>/` topics override them for that board: page,
  accent color, screen orientation and custom pages. Each board has its own MAC
  address and USB subnet. `/Canary/Status/*` is published only while there is one board; with more,
  read `/Canary/Devices/<id>/Status/*`. See
  [docs/nt4-api.md](docs/nt4-api.md#more-than-one-canary).

- `publish-page.py --device <id>`, and `trigger-bootsel.py --device <id>` or `--all`.
- A robot program can remove built-in pages your team does not use: publish their keys as a string
  array on `/Canary/ExcludedPages`. See [docs/nt4-api.md](docs/nt4-api.md#excluding-built-in-pages).

- The Swerve and Field pages now detect YAGSL and AdvantageKit (the TalonFX and Spark swerve templates) as well as CTRE,
  and read their pose, speeds and module states. Nothing to configure; the topics are in
  [docs/nt4-api.md](docs/nt4-api.md#swerve-libraries).

- The Systemcore page builder package now carries the documentation too, with its search, at `http://<systemcore>:5804/docs/`,
  so the references are there with no internet. Its header links the builder and the docs.

- The website now anonymously counts firmware flashes (and whether they worked) and page JSON downloads from the
  builder. Details are on the site's Privacy page.

- The Systemcore package now lets boards and other devices on the Systemcore's USB ports or WiFi
  reach the radio, and the rest of the robot network, with nothing else to set up. Removing the
  package removes the firewall rules.

- The Radio page shows only when the Systemcore package is installed, since the board cannot reach
  the radio without it. This includes a robot set up with the radio forwarding script alone.

### Changed

- The page-builder version alert is named `page-builder-version.<Device ID>`.
- With several boards, a swipe changes only that screen and no longer writes `/Canary/ActivePage`.
- `Status/Info` gains `id`, and the NetworkTables API version it reports is 2. The board's NT4 client
  name is now `canary-<id>` (it was `canary`).

- **Breaking:** on a computer, or a Systemcore that takes its address from the board, the board is no
  longer at 192.168.7.1. It is in its own subnet in 172.28.0.0/15; the Diagnostics page shows it.

- The built-in page `CTRESwerve` is now `Swerve`, since it follows whichever library the robot runs. A robot that
  selects it through `/Canary/ActivePage` must write `Swerve`. `Swerve` is also a reserved page key now, so a
  custom page published as `/Canary/Pages/Swerve` is rejected: publish it under another key.

- The Systemcore package is now called `canary` (it was `canary-page-builder`) and shows as "Canary", with the Canary
  logo, in the Systemcore's package list. The file is `canary_<version>.ipk`. It replaces an installed
  `canary-page-builder`; if the Systemcore refuses the install, remove the old package first.

### Fixed

- The Radio page shows `Reachable: No` when the radio does not answer, and `--` for every other reading.
  Before, the page stayed empty, or kept showing the last readings.
- A radio status reply cut off inside `false` was read one byte past its end.
- Two boards saving a log bundle at once no longer lose one of them: they take turns.
- The Systemcore radio forwarding script covers adapters the image renamed `ethadaptN`, not only
  `usbN`, so a board on one can reach the radio. Run it again over an older install.
- A board that loses the connection for 30 seconds tries every address again. Before, one whose
  adapter a Systemcore renamed across a reboot kept trying the old address until power-cycled.

- A value could be ignored (a page request, a setting, a remote BOOTSEL) after the NT4 server gave a removed
  topic's id to a new one.

- After the NT4 connection dropped and came back, a topic from the earlier session could keep receiving values meant
  for another topic that the server gave the same id.

- In the Systemcore package, the NT4 API reference's link to the page builder now opens the builder on the robot
  instead of the hosted site, so it works with no internet.

### Removed

- The note in `/Canary/Status/Pages` about the retired `/Canary/CustomPages/...` topic tree, which 0.2.0 replaced
  with `/Canary/Pages/<key>`. Publish pages only as `/Canary/Pages/<key>`.

### Notes

- Development builds: a fresh `true` on `LogSave` or `LogExport` now acts once.

- Canary is now open source, at <https://github.com/j0n5m1th/canary>. Report problems there; report security
  problems privately, as [SECURITY.md](SECURITY.md) describes. The web site and the flasher are unchanged, and
  releases are signed with the same key, so updating works as before.

## [0.7.3] - 2026-12-10

### Notes

- Web site only; no firmware change since 0.7.2. On a phone the menu lists Home, Flash, Builder and Docs as
  full-width rows, and the Docs sections stay closed until you open them, so every link stays on screen and can
  be scrolled to. A phone held sideways uses that menu instead of the desktop sidebar. Release notes is the last
  item in the Docs menu, on a phone and on the desktop popup.

## [0.7.2] - 2026-12-09

### Notes

- Documentation and web site only; no firmware change since 0.7.1. The docs now say that a command button runs a
  command you publish, where restart lives (the System menu), and that pose heading is the way the robot is
  facing. The site gained a Mount it anywhere section, MicroSD guidance and easier navigation to the docs and
  release notes.

## [0.7.1] - 2026-12-07

### Fixed

- **The page indicator shows one dot per built-in page.** The built-in row has nine swipe pages but the pill
  drew eight dots, so a swipe could change the page name without moving the lit dot. The pill now draws up to
  ten dots, one per page.

### Notes

- The web site gained feature GIFs and a link to the promo video; the promo video itself was corrected (default
  Canary Yellow accent, restart straight to the splash). No firmware change beyond the page indicator.

## [0.7.0] - 2026-12-05

### Added

- **The Factory page shows the Systemcore's WiFi access point name and password.** A new AP card lists the WiFi
  IP (`IP`), the `SYSTEMCORE-` SSID suffix (`SSID`) and the AP password (`PW`), read from the Systemcore's
  diagnostics service (the same data its web dashboard shows). The Team, Eth and Battery cards were resized so a
  5-digit team, a long IP and a 12.34 V reading fit, and CAN is one row tall in landscape. Anyone holding the
  board can already read this password on the Systemcore's own display, so the board shows it in plain text.

### Fixed

- **After the board moves to another Systemcore, the Factory page and the Radio page no longer show the old
  one's data.** The board forgot nothing when the link dropped: the Factory page kept the old WiFi and Eth
  addresses, the Radio page kept the old radio's reading, and the board kept polling the old team's radio
  until the new Systemcore answered. Everything the board learned from a Systemcore (its addresses, the radio,
  the USB hub, I2C and WiFi access point readings) is now forgotten when the link drops, and the new
  Systemcore is asked for its addresses straight away. The alerts list still stays on screen until the next snapshot
  replaces it.

### Changed

- **While the robot is enabled the touchscreen is off, and a pulsing accent border frames the screen while the connected robot is enabled.** Swipes, long presses, taps and drags do nothing (an open System menu or the diagnostics page closes), so nobody can act on the robot through the board. The board also keeps publishing its own topics while the robot is enabled: `/Canary/Status/CurrentPage` and the other status topics no longer go stale when the page changes. The touchscreen is also off for a few seconds after connecting, until the board learns the robot is not enabled. The border follows the panel's rounded corners and stays up on camera pages.
- **The topics the board publishes about itself moved from `/Canary/Board/` to `/Canary/Status/`.**
  `Info`, `CurrentPage`, `PageKeys` and `DebugLog` keep their names, and `PageStatus` is now `Pages`, so robot
  code that read `/Canary/Board/PageStatus` reads `/Canary/Status/Pages`. The `/Canary/Board/` topics are no
  longer published. `scripts/publish-page.py --status` and the documentation use the new names.
- **The web site was rebuilt, and it now has documentation.** The flasher is at `/flash/` (the old
  `/update-firmware/` address redirects), the page builder is at `/builder/`, and a new `/docs/` section covers
  getting started, the built-in pages, custom pages, the widget reference, the NT4 API and the release notes, with
  search. There is a light theme as well as the dark one. The flasher itself does not change: it still checks the
  signature, size and SHA-256 before it writes anything. The page builder's Systemcore package is now built from the
  site's own builder-only build.

## [0.6.1] - 2026-11-08

### Changed

- **The site has a new look, and the firmware update page moved to its own address.** The home page and the
  page builder share the Canary logo and styling. The web flasher now lives at `/update-firmware/` (the home page
  links to it). It loads its files relative to the site root, so it works from that address. The flasher itself
  does not change: it still checks the signature, size and SHA-256 before it writes anything.
- **The page builder's Systemcore package includes the Canary logo** (it is shown in the page builder's header).

## [0.6.0] - 2026-11-08

### Added

- **A `canivore` widget for custom pages.** It shows one CANivore's bus utilization, frame rate and health in the look
  of the CAN card: `"type": "canivore"` with `label` set to the CANbus name (for example `canfd`), no `topic`. The
  Systemcore's hub names a CANivore only by its Linux interface (`can5`) and publishes no utilization for it, so the
  utilization is an estimate from the frame and byte counters (2.1 % where the CANivore itself said 2 %), the card
  shows the lowest `can<N>` interface the hub has a reading for (give `can5` as the label to pick one explicitly),
  and `ERR` means the interface's error or drop counters rose in the last 5 seconds. Not yet checked on the board
  itself. See [docs/nt4-api.md](docs/nt4-api.md#canivore).

### Changed

- **Export logs is a one-shot mode.** The board used to stay in the saved-logs drive mode across a power cycle until
  you tapped the screen, ejected it or waited 10 minutes, so it was easy to leave it that way and miss the support
  bundle after the next match. Now a power cycle always returns to the normal functional board. To export, plug the
  board into the computer or phone, long-press the screen for the System menu and choose **Export logs** there.
- **The default accent color is Canary Yellow (`#ffef00`; it was green).** Selected rows, button-group buttons and the
  running command button now pick dark text when their accent shade is light (and white text when it is dark), so any
  accent sent on `/Canary/AccentColor` stays readable. Custom accents work as before.
- **The product was renamed Canary.** This is a breaking change for anything that talks to the board: the NT4
  topics now live under `/Canary/` (for example `/Canary/Pages/<key>`, `/Canary/ActivePage`, `/Canary/Board/...`,
  `/Canary/BootselMode`), so robot programs and page publishers must publish to them. The board's NT4 client name is
  `canary`, the page-builder package's alert group is `/Netcomm/Alerts/Canary/`, and the USB strings read "Canary".
  Release files are `canary-<version>.uf2` and `.bin`, and the Systemcore package is `canary-page-builder` (remove any
  older page-builder package from a Systemcore that has it). Nothing about the board's behaviour or USB IDs changed.

## [0.5.1] - 2026-10-29

### Added

- **Web flasher: optionally delete the saved logs while flashing.** The flasher page has an "Also delete the saved
  logs" checkbox, unchecked by default, that you can set before you connect the board. If you check it, the flasher
  looks for the saved Systemcore support bundles first (about a minute), then erases them only after the new
  firmware has been written and verified, and only the space they use. Left unchecked, they are kept and not even
  read, as before. The choice applies to one flash and is cleared afterwards. Deleting cannot be undone: use Export
  logs on the board first if you want a copy. The option works only with releases that declare the saved-logs
  range, and if the flasher cannot confirm the flash is as large as the release expects, it refuses before changing
  anything and says why; flash again without the option to flash the firmware only.

### Fixed

- **Web flasher: a board could be accepted or refused because of its serial number.** The flasher's check that the
  board has enough flash read the wrong word of the board's reply: the chip's unique ID instead of its flash size.
  Whether a board flashed depended on its serial number, so a board that was fine could fail with "this board
  reports N MiB of flash". It now reads the flash size, and a missing or truncated reply refuses to flash instead
  of reading a neighboring value.
- **Web flasher: hardened the flash.** Erasing is done in smaller steps, so a slow flash chip no longer risks a
  false "lost contact" error. The read-back now covers the whole erased range, so leftover data after the image is
  caught too. The technical log notes when the board's flash size is only the bootrom's default and not a
  measurement of the chip, and it no longer freezes the page during long reads.

### Notes

- The firmware itself is unchanged from 0.5.0. Only the web flasher and the release manifest (which now declares the
  saved-logs range the flasher may erase on request) changed.

## [0.5.0] - 2026-10-28

### Added

- **The page builder as a Systemcore package.** Each release now includes `canary-page-builder_<version>.ipk`, with its `.sha256` checksum and an Ed25519 `.sha256.sig` signature by the release key. Drag it onto the Systemcore's web page to install the page builder on the robot itself (it opens at `http://<robot>:5804/`, as the only page). The hosted page builder shows a download link for it, with the checksum, when the site holds a release. The package has no flasher: flashing needs a computer's browser.
- **A version-mismatch alert for the page builder package.** If the page builder package (the IPK for the Systemcore) is installed and is not the board's firmware version, the board raises a standard alert on the Alerts page (and for the Driver Station): low for a minor or patch difference, medium for a major one, none when the versions match or no package is installed. It follows the package within about 15 seconds as it is installed, updated or removed, and the page builder served by the package shows it. See NT4-API.md, "Page builder package version alert".
- **Saved logs for Ghost CSA.** The System menu has two new rows. **Save logs** (hold) asks the Systemcore
  to build its support bundle and saves the `support-bundle-*.zip` in the board's flash; it also happens on
  its own once, after an FMS match has ended and the robot has stayed disabled. **Export logs** (hold)
  restarts the board as a read-only USB drive holding the saved bundles (tap the screen to go back), so a
  computer or phone can copy the `.zip` files into Ghost CSA. Old bundles are removed automatically,
  oldest first, so the space never fills (32 bundles at most). A board with 4 MiB of flash or less has no
  room for logs and the rows say so.
- The saved bundles are the only thing the firmware ever writes to flash at run time; no setting is stored.
- The `Save logs` fetch never starts, and stops at once, while the robot is enabled.

### Notes

- **The automatic save after an FMS match has not been tested with a real FMS.** It ran only against simulated
  matches (a `ControlWord` published to a Systemcore's NT4 server, and a development-only trigger). Do not rely on
  it at an event yet; Save logs in the System menu is the tested way.
- The raw `.wpilog` and Driver Station logs are not fetched yet (the Systemcore has no way to serve them).

## [0.4.1] - 2026-10-26

### Changed

- The web flasher's instructions are shorter. The firmware itself is unchanged from 0.4.0.

## [0.4.0] - 2026-10-20

### Added

- A `Factory` page (after `System`): the Systemcore's WiFi and eth0 IP addresses, team number, battery voltage, the CAN
  indicator, and a lit/unlit box each for USB, RSL, IO and I2C hardware health.
- The `Factory` page's USB, IO and I2C cards (and the custom-page presets `io_status`, `usb_status`, `i2c_status`) show
  the group's OK / FAULT word and a square per channel: the six SmartIO pins (green while a pin has a value or rate),
  the USB hub's four ports (green with a device attached) and the two I2C ports (green with a device answering; no fault word, since the Systemcore reports no I2C port fault). Idle or
  not-yet-read squares are gray. A fault shows only in the red FAULT word: the Systemcore reports faults per group,
  so which channel failed is not known. Port and bus
  presence come from the Systemcore's hwmon service; the board asks it only while one of these is on screen.
- Seventeen new custom-page presets (also in the page builder) that show the Systemcore's own readings, none of which
  takes a `topic`: the boxes `brownout_ok`, `io_link_ok`, `code_ready` and `watchdog_active`; the one-line cards
  `rail_3v3`, `io_rate`, `console_line`, `console_error` and `crash_info`; and a new readout card (a title over
  label / value rows, as many rows as fit) behind `fault_counts`, `imu_attitude`, `imu_motion`, `net_wlan0`,
  `net_eth0`, `can_fps`, `robot_info` and `mc_banks`. They read the Systemcore's internal diagnostics hub and are
  subscribed only while a page showing one is on screen (let go 5 s after it leaves), one topic every 110 ms so the hub's
  batched replies stay small, so a reading appears a moment after the page opens and shows `--` until then. `mc_banks` and the meaning of a real brownout are not yet verified
  against hardware.
- New custom-page presets `usb_ok`, `rsl_ok`, `io_ok`, `i2c_ok`, `display_ok` and `imu_ok` (also in the page builder):
  a box that is lit while the Systemcore reports no fault of that kind. `i2c_ok` covers the display and IMU together.
- A System menu: press and hold the screen for about 0.7 s (a ring fills under your finger first) and a list opens with
  Diagnostics, Restart Robot Code, Reboot Systemcore and Update firmware. Restart and Reboot send the same request as the
  Driver Station's Settings page and are available only while a Systemcore is answering, the robot is disabled and the
  FMS is not attached. Each action is confirmed by pressing and holding its row until the bar fills; lifting early or
  moving your finger does nothing. The X, a swipe right, or 20 seconds without touching closes the menu.
- The System menu does not open over a live camera view (the video would paint over it); swipe to another page first.
- The diagnostics page has an X in its corner (and closes on a swipe right). It now stays on screen when the NT4
  connection comes up or drops.

### Changed

- The CAN card uses one color language in both its readout and its LED form: red for a faulted bus, green for a
  healthy bus carrying traffic, gray for one with none (or not known yet). The LED form used to show every healthy bus green.
- A page may now hold 9 widgets (was 8), for built-in and custom pages alike.
- Updating the firmware from the screen is now a row in the System menu (press and hold it) instead of a 5 second hold
  followed by a confirmation dialog. The web flasher's instructions say so.
- The `Connecting` splash's hint reads "Long-press for System menu".

### Removed

- The double tap (it opened diagnostics) and the 5 second hold. Every tap is now a plain tap.

## [0.3.2] - 2026-10-13

### Notes

- No change to the firmware or the web flasher since 0.3.1. This release only fixes three timing-dependent
  end-to-end tests of the page builder (share link, grid lines, paste with nothing copied) that failed on CI, so the
  release pipeline passes.

## [0.3.1] - 2026-10-13

### Added

- The page builder opens a whole robot project's pages (*Open folder…*, on `src/main/deploy/pages`) and saves all
  of them back (*Save all pages*: into the opened folder in Chrome and Edge, replacing the files, or one download
  per page elsewhere).
- **Preset widgets** in the page builder and the page format: `battery`, `eth0_ip`, `wifi_ip`, `team_number`,
  `radio_ssid`, `code_running`, `ds_connected`, `fms_connected` and `alert_count` show values the board reads
  itself (the same as on the built-in pages), so a page names no topic for them and their label is optional.
- The page builder has a right-click menu on empty cells too (Paste here, Select all), and a press and hold on a
  touch screen opens it; Cut was added next to Copy, Duplicate and Delete, with the shortcuts shown in the menu.
  A paste lands under the pointer (Ctrl/Cmd+V) or in the clicked cell, and works across pages and browser tabs.

### Changed

- The board holds **8** custom pages (was 4). Each costs about 1.9 KB of RAM; main-SRAM headroom went from
  32,340 B to 24,788 B. `scripts/page-soak.py` finds how many pages a real board takes before it degrades.
- Cells are the same size in both holds: the gap between grid cells is now 4 px between rows and between columns
  (it was 2 px and 4 px), so a cell is 51 x 62 px in landscape and 62 x 51 px in portrait. Every built-in page
  moved by a few pixels.
- A Selectable card gives its label what its value leaves over (it was cut at 40% of the row even with room to
  spare); the label still keeps at least two fifths when both are long.
- Widgets in the page builder start with an empty topic (the page is not valid until one is entered; the picture
  still draws). The Voltage widget no longer defaults to the battery: use the new Battery preset.
- The proper noun is written `Systemcore` everywhere (was `SystemCore`).
- Values the board gets from its own sources (the Systemcore's battery and "robot code running" flag from its internal
  hub, the radio's bandwidth) are no longer mirrored into synthetic NT4 topics (`/Canary/SystemCore/BatteryVoltage`,
  `/Canary/SystemCore/CodeRunning`, `/Canary/Radio/BandwidthMbps` are gone): the Overview, Pre-Match and Radio pages
  and the presets read the source directly, and a discovered camera's stream URL (`/Canary/Cameras/<name>/StreamURL`) goes straight to its page's widget, so there is no name for any of them and nothing to subscribe.
- Selectable naming is used throughout (was Chooser), including the page builder, the example pages and the docs.
- The page builder always uses the standard grids, 8 columns x 4 rows in landscape and 4 x 8 in portrait, each
  hold with its own layout, so a cell is about the same shape either way. The grid sizes, presets and the shared
  portrait layout are gone from the editor; a page on another grid is moved onto these when it is opened.
- Two visible custom pages can no longer share an `order`: the first by key keeps it and the other is held, not
  shown, with `not shown: order N is already used by "<key>"` in `/Canary/Board/PageStatus` until the clash goes. A
  hidden page's `order` is ignored. The page builder flags clashes and gives new pages a free order.
- A radial gauge whose label is too wide for its card now shows it in a smaller font, then ends it in `...`,
  instead of leaving the label out (a 2-column "Flywheel 1" gauge had none).
- The page builder's widget list and forms are as tall as the board and scroll inside themselves, and the board
  fits the window. Both holds are drawn at one zoom, so the portrait board is the landscape board turned a quarter
  (it used to be drawn bigger); on a 1080p monitor the widget list, board and forms sit side by side.

### Fixed

- The page builder kept drawing a widget after the page's last widget was deleted.
- Delete, copy, cut, paste and duplicate shortcuts in the page builder work from wherever the focus is (they
  only worked while the board itself had it, so often did nothing after a click, a duplicate or a paste).

## [0.3.0] - 2026-10-12

### Added

- A **page builder** on the web flasher site (`/pages/`): lay out a custom page by dragging widgets onto a
  simulated board, in landscape and portrait, edit sizes and sources by dragging or in a form, and copy or
  download the JSON. It runs the firmware's own page parser and page code in your browser (WebAssembly), so
  the picture is what the board draws and the validation message is what the board would report.
  It holds several pages per project, opens existing page JSON (or a saved project, or a shared link),
  has undo/redo, multi-select, copy and paste, preview values, and shows robot code (Java, C++, Python)
  that publishes the pages.

### Fixed

- A release image no longer declares the empty `/Canary/Board/DebugLog` topic (it has no debug log to put in it).

## [0.2.0] - 2026-10-12

NT4 API version 1. Custom pages are one JSON document per `/Canary/Pages/<key>` (see
[docs/nt4-api.md](docs/nt4-api.md#custom-pages)).

### Added

- A custom page is now one string topic, `/Canary/Pages/<key>`, holding the whole page as a strict
  JSON document (at most 8,000 bytes; format in [docs/nt4-api.md](docs/nt4-api.md#custom-pages) and
  `nt4-pages.schema.json`). A page can be edited and republished at any time, a typo no longer needs
  a new key, and publish order does not matter. An invalid update keeps the previous version.
- The board reports back under `/Canary/Board/`: `Info` (firmware, API and page-schema versions,
  board, limits), `CurrentPage` (the page actually on screen), `PageKeys` (every page a swipe
  reaches, in order) and `PageStatus` (the result of every page, as `path: reason`). These work in
  release builds, which have no debug log, so a robot can finally see why a page was refused.
- A page may set `"hidden": true` to stay out of the swipe order, and `order` places it among the
  custom pages. Pages are checked for overlapping widgets.
- `scripts/publish-page.py` validates page files offline (`--check`) and publishes them
  (`--watch` republishes on save, `--status`, `--remove`); `examples/pages/` holds working pages;
  `nt4-pages.schema.json` is the page format as a JSON Schema. `nt4-client.py` can read and write
  `string[]` and `json` topics.

### Changed

- The format is strict: the board fills nothing in. Every widget names its `type`, `label` and
  cells (portrait as well, or the page says `"portrait": "same"`), and number kinds name
  `decimals`. Nothing is inferred from a topic's NT4 type, so a page no longer waits for its
  topics to exist.
- `/Canary/DebugLog` is now `/Canary/Board/DebugLog`.
- The board no longer writes `/Canary/ActivePage` when the page on screen disappears: it shows the
  next page locally and returns when the page comes back, so a robot's selection is never
  overwritten.
- A page switch no longer makes the server re-send every `/Canary/` value: the board's permanent
  subscriptions are sent once per connection.
- The NT4 diagnostics line (on the diagnostics page and `/Canary/Board/DebugLog`) has new counters:
  `O` (values too long to keep), `N` (values of an unsupported type) and `R` (large binary frames
  decoded value by value).
- A custom page key may not start with `Cam:`, which is reserved for camera pages.
- About 28 KB more SRAM headroom (the NT4 topic table now holds 128 topics instead of 256, which
  is several times what a robot, a simulation or a set of cameras needs).

### Removed

- The `/Canary/CustomPages/<key>/...` topic tree. Robot code still publishing it is ignored (the
  board stores none of it and says so in `PageStatus`).
- `scripts/build-custom-page.py` (use `scripts/publish-page.py`).

### Fixed

- A string value of 128 bytes or more on any subscribed topic no longer stops the board from
  applying the other values in the same NT4 message; neither does a value of a type the board
  cannot show (float, numeric arrays) or one malformed record. Each is dropped on its own.
- A batch of values larger than the board's receive buffer (for example everything a server
  re-sends after a reconnect) is now decoded value by value instead of being skipped whole.
- `/Canary/Board/DebugLog` lines longer than 210 characters were silently never published; they
  are now.
- When the camera on screen disappeared and another camera took its place in the list, the board
  could stay stuck on the dead camera page; it now switches to the next camera at once. Rotating
  the board after the set of custom or camera pages changed could also lay out the wrong page.
- A second custom page published while the first was on screen could fail to appear until the
  board was restarted (rejected pages never gave their slot back).

## [0.1.0] - 2026-10-11

First release. Only the Waveshare RP2350-Touch-AMOLED-1.64 (the default board) is released.

### Added

- The board appears to the host as a USB Ethernet adapter, connects to a NetworkTables 4 server
  (a robot, a WPILib simulation, or an FRC Systemcore) and shows live telemetry as switchable pages.
- Built-in pages, switched by swiping: `Pre-Match` (the default once connected: the robot's
  autonomous chooser, found automatically and changeable by tap, plus Code Running, DS Link, FMS
  Link and an Alert Count card that opens the Alerts page), `FMS`, `CTRESwerve` (pose and speeds
  cards with a live swerve diagram), `Field` (a top-down field map with the robot at its pose),
  `Alerts` (the Systemcore's active alerts), `Radio` (FRC radio WiFi link statistics, read by the
  board itself), `Overview` (team number, battery voltage, Systemcore addresses, CAN bus summary)
  and `System`.
- A `Connecting` splash at boot and after every NT4 disconnect: `Connecting` the first time,
  `Reconnecting` afterwards, with the server being tried and the attempt count.
- A hidden `diagnostics` page (double tap) showing the firmware version, uptime, USB and NT4 link
  state and the Alerts client state.
- Custom pages: a robot program publishes a whole page live over NT4 under
  `/Canary/CustomPages/<key>/...`, with no firmware change. Widget kinds: boolean, numeric,
  string, pose2d, voltage_view, number_bar, radial_gauge, match_time, color_view, command_button,
  selectable (an auto-chooser style picker), button_group, toggle_switch, number_slider and
  can_status. See NT4-API.md for the wire format.
- Camera pages: cameras published by the robot program's CameraServer (`/CameraPublisher`) are
  discovered and shown as live MJPEG video, one page per camera.
- Portrait and landscape layouts: the display follows the board's orientation (or is pinned with
  `/Canary/RenderOrientation`), and the screen dims and turns off by a fixed policy.
- `/Canary/ActivePage` selects the page on screen; `/Canary/AccentColor` sets the accent color.
- Holding the screen for 5 seconds offers to reboot the board into BOOTSEL for updating; the
  confirmation shows the running firmware version.
- A web flasher (Chrome or Edge on Windows, macOS, Linux and Android) that checks the release's
  signature, erases, writes and verifies the flash, and reboots the board. Releases are signed
  (Ed25519) and come with SHA-256 checksums.

### Notes

- The device keeps no settings of its own: everything is configured from NT4 or the robot program
  each time it connects.
- Release images contain no debug log, and the remote BOOTSEL command over NT4
  (`/Canary/BootselMode`) is not available in them. To update, hold the screen for 5 seconds and
  confirm, or hold the BOOTSEL button while plugging the board in, then use the web flasher.
- The Waveshare RP2350-LCD-1.47 board is deprecated and is not part of this release.
- Not yet verified on hardware: the Connecting splash animation and attempt counter against a real
  unplugged cable and a Systemcore reboot, the screen-dimming and wake behavior on a robot, and
  the camera picture in every hold. The Pre-Match page has not been seen with a real Driver
  Station or a real chooser list.
