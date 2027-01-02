# User guide

For anyone handed a Canary board: what the screen shows, how to use it, and what to do when it
does not work. Words in **bold** on first use are defined in the [glossary](#glossary).

Canary is a small touch-screen board that plugs into the robot with one USB cable and shows live
robot values as pages you swipe between. A new board needs its firmware first: see
[flashing.md](flashing.md). To put your own values on a page, see
[custom-pages.md](custom-pages.md).

## What the screen shows at power-up

Plug the board into a USB port on the **Systemcore**, or on a computer running the WPILib robot
simulator. The board starts on the `Connecting` page.

![The Connecting page](../tests/golden/connecting_landscape.png)

The title reads `Connecting`, or `Reconnecting` after a connection has dropped. The line under it
says what is happening:

| Line | Meaning |
| --- | --- |
| `Waiting for the USB link` | The robot or computer has not finished setting up the USB connection. |
| `Looking for the robot` | The USB link is up, and the board is looking for the robot program's **NT4** server. |
| `Server is answering` | The server answered. The connection is about to open. |
| `No answer, retrying` | The server did not answer. The board tries again. |
| `Lost the robot connection` | A connection that worked has dropped. |

Below that, the board names the address it is trying and counts its attempts. It tries three
addresses in turn, 8 seconds each: the Systemcore's two fixed USB addresses, then the one where the
board gives the computer or Systemcore its address. Once one connects, it stays with it. If the
connection is gone for 30 seconds, it tries all three again, still reading `Reconnecting`. The line
at the bottom gives the board's **Device ID**.

Once connected, the board shows the page the robot program asks for, or **Pre-Match** if it asks
for none. Whenever the connection drops, the board goes back to the `Connecting` page.

## Gestures

| Gesture | How | What it does |
| --- | --- | --- |
| Swipe left or right | Drag or flick a finger sideways | Next or previous page in the current group. |
| Swipe up or down | Drag or flick a finger up or down | Next or previous group of pages. |
| Tap | Touch and lift without moving | Presses a button or opens a list, on pages that have one. |
| Long press | Hold a finger still for 0.7 s | Opens the [System menu](#the-system-menu). |

A short or slow drag does nothing, so brushing the screen does not change the page. A swipe never
presses a button. Swipes do nothing on the `Connecting` page.

When the page changes, the new page slides in the direction you swiped. Its name shows for a
moment, with dots that mark your place in the group.

### Groups of pages

Pages come in three **groups**:

1. **Built-in pages**, described below. They are part of the firmware.
2. **Custom pages**, which the robot program publishes, in the order it gives them. See
   [custom-pages.md](custom-pages.md).
3. **Camera pages**, one for each camera the robot program shares with WPILib's `CameraServer`.

Left and right move inside a group and wrap around at the ends. Up and down move to the next or
previous group and return to the page you last had open there. A group with no pages is skipped,
so with no custom pages and no cameras, up and down do nothing.

### Long press

A ring starts to fill under your finger after 0.3 s. When it is full, at 0.7 s, the System menu
opens. Lift or move your finger before then to cancel.

A long press does not open the menu:

- on a widget you can tap, such as a button, a slider, an option list or the alert count;
- while a list of options is open, or on the Diagnostics page;
- on a live camera page, because the video would cover the menu. Swipe to another page first.

## The built-in pages

Swipe left or right to move through them, in this order. Alerts, Radio, Overview, System and
Factory, and Code Running on Pre-Match, read the Systemcore. On a computer running the simulator
they have nothing to show.

Your team can remove built-in pages it does not use, from robot code. A removed page is skipped when
you swipe and does not show. See [Excluding built-in pages](nt4-api.md#excluding-built-in-pages).

### Pre-Match

What a drive team checks before a match. It is the first page after connecting.

![The Pre-Match page](../tests/golden/pre-match_ready_landscape.png)

- **Auto**: the robot's autonomous-mode **Selectable** (the first Tunables Selectable with "auto"
  in its name). Tap it to open the list of options, then tap one. It reads `None found` until the
  robot program publishes one.
- **Code Running**: whether robot code is running on the Systemcore.
- **DS Link** and **FMS Link**: whether a **Driver Station** and the **FMS** are attached.
- **Alert Count**: how many alerts are active. Tap it to open the [Alerts](#alerts) page.

Green means yes and red means no. Grey means the board has no reading yet.

### FMS

The alliance color and the robot's state: enabled, emergency-stopped, FMS attached, Driver Station
attached. These come from the Driver Station data the robot program publishes, so they read as
unknown when no robot code is running.

![The FMS page](../tests/golden/fms_landscape.png)

### Swerve

The robot's pose (position and heading) and speeds as text, and a live drawing of the four swerve
modules.

![The Swerve page](../tests/golden/swerve_landscape.png)

The board works out which swerve library the robot runs (CTRE Phoenix 6, YAGSL or AdvantageKit)
and reads that library's telemetry. There is nothing to set. It looks when the page opens and
redraws the page within a second if it finds a library other than CTRE. If the robot code switches
library, the board finds the new one the next time it reconnects.

If the page shows no values:

- **YAGSL:** set the telemetry verbosity to `MID` or `HIGH` (at `LOW`, YAGSL publishes only the
  pose), and keep the default telemetry name, `swerve`.
- **AdvantageKit:** the board reads the swerve template's own `Logger.recordOutput` keys. Renamed
  keys are not found.
- **Anything else:** a [custom page](custom-pages.md) can show any topics.

The exact topics are in [Swerve libraries](nt4-api.md#swerve-libraries).

### Field

A top-down map of the field, with the robot drawn where the swerve telemetry says it is, outlined
in the alliance color. The map stays fixed to the board as you turn it, so it reads upside-down to
anyone holding the board upside-down.

![The Field page](../tests/golden/field_landscape.png)

### Alerts

The Systemcore's active alerts. It reads `No active alerts` when there are none.

![The Alerts page](../tests/golden/alerts_landscape.png)

The board adds one alert of its own when the page builder package installed on the Systemcore is a
different version from the board's firmware. That package is optional: each release includes it,
and it serves the page builder and these docs from the robot at `http://<systemcore>:5804/`, so they
work with no internet. To clear the alert, [flash the board](flashing.md) with the release that
matches the package, or install the package from the board's release: in the
[page builder](https://canary.jon-smith.dev/builder/), use "Install the page builder on a
Systemcore", then drag the package onto the Systemcore's web page.

The package also lets devices on the Systemcore's USB ports or WiFi reach the robot network,
including the radio, which the [Radio page](#radio) needs. It opens all of the robot
network, not only the radio, until you remove the package.

### Radio

The page shows only when the Systemcore has the [Canary package](#alerts) installed, which is what
lets the board reach the radio. It appears a moment after the board connects.

The FRC radio's WiFi link: whether it is reachable, its status, SSID, band, signal, signal-to-noise
ratio, round-trip time and bandwidth. Within a few seconds of the radio no longer answering,
`Reachable` says `No` and every other reading shows `--`. The board does not ask while the robot is
enabled, so the last readings stay up then.

![The Radio page](../tests/golden/radio_landscape.png)

### Overview

Team number, battery voltage, the Systemcore's WiFi and Ethernet addresses, and the CAN buses. A
CAN bus shows its utilization when its health is known, a red square when it is unhealthy, and
`--` when there is no data.

![The Overview page](../tests/golden/overview_landscape.png)

### System

The Systemcore's CPU load, temperature, free disk and RAM, operating-system image and any I/O
faults.

![The System page](../tests/golden/system_landscape.png)

### Factory

A bench check on one screen: team, addresses, battery, CAN, the USB, I/O and I2C status, and the
robot signal light. Use it to confirm a Systemcore is healthy before it goes on a robot.

![The Factory page](../tests/golden/factory_landscape.png)

### Pages you do not swipe to

- **Diagnostics** shows the board's own state: firmware version, uptime, Device ID and USB address, NT4 status,
  network and alert status. Open it from the System menu. Tap the X in its corner, or swipe right,
  to leave.
- **SafeAreaCalib** draws corner brackets for checking the screen's margins. It shows only when the
  robot program asks for it, and a driver has no use for it.

![The Diagnostics page](../tests/golden/diagnostics_landscape.png)

## The System menu

A long press opens the System menu, a list you scroll with your finger. Tap the X at the top left,
or swipe right, to close it. It also closes after 20 s without a touch.

![The System menu](../tests/golden/systemmenu_idle_landscape.png)

The menu ignores the finger that opened it. Lift it before you use a row.

| Row | What it does | When it is available |
| --- | --- | --- |
| Diagnostics | Opens the Diagnostics page. Tap it. | Always. |
| Restart Robot Code | Asks the Systemcore to restart the robot program. | A Systemcore answers, the robot is not enabled, and neither the FMS nor a Driver Station is attached. |
| Reboot Systemcore | Asks the Systemcore to reboot. | Same as Restart Robot Code. |
| Save logs | Copies the Systemcore's logs onto the board. See [Saved logs](#saved-logs). | A Systemcore answers, the robot is not enabled, and no camera page is open. The FMS may be attached. |
| Export logs | Turns the board into a USB drive holding the saved logs. | There are saved logs and the robot is not enabled. |
| Update firmware | Puts the board in BOOTSEL mode to load new firmware. See [flashing.md](flashing.md). | The robot is not enabled. |

The last line of the menu names the running firmware, for example
`Running firmware v0.7.3 (a1b2c3d)`.

### Holding a row

Every row except Diagnostics acts only after a hold, so a stray touch never restarts anything.

1. Press the row. It highlights at once.
2. Keep your finger still. After 0.25 s the row starts to fill and says `Keep holding to ...`.
3. At 1.5 s the action starts. Lift your finger before then to cancel.

Moving your finger cancels the hold; that is also how you scroll the list. Only one action runs at
a time.

After a restart or reboot, the row shows `Sending...`, then `Requested`, and the menu closes. If
the request fails, the row says why for 3 s, for example `Couldn't reach the Systemcore`.

### Why a row is unavailable

An unavailable row is dimmed and says why:

| Message | Meaning |
| --- | --- |
| `Not connected to a Systemcore` | No Systemcore answers. A computer running the simulator does not count. |
| `Robot is enabled` | The board never acts while the robot is enabled. |
| `FMS is attached` | The field is controlling the robot. |
| `Use the Driver Station` | A Driver Station is attached. See below. |
| `Checking the robot's state` | The board cannot tell yet whether the robot is enabled. Wait a few seconds. |
| `No room for logs on this board` | The board has no space set aside for logs. |
| `No saved logs yet` | There is nothing to export. |
| `Close the camera view first` | Saving logs needs the processor and screen that a camera page is using. Swipe to another page. |

**Restart and reboot are refused while a Driver Station is attached.** The Systemcore takes only
one connection at a time for those commands, and it belongs to the Driver Station. A request from
the board would knock the Driver Station off. Use the Driver Station's own restart and reboot
buttons instead.

When no robot code is running, the board cannot read the robot's state. Restart Robot Code stays
available then, because that is when you need it.

## Using controls on a page

Most pages only show values. A custom page can also have controls: a button that runs a command, a
switch, a slider or an option list.

- **Button:** a tap runs the command, and a second tap cancels it while it runs.
- **Slider:** follows your finger and sends its value as you drag.
- **Option list:** a tap opens the options full-screen. Tap one. The widget shows your choice in
  the warning color until the robot program confirms it.

## While the robot is enabled

The touchscreen is off while the robot is enabled: swipes, taps, long presses and drags do
nothing, so nobody can change anything in the middle of a match. A pulsing border in the accent
color runs around the screen to show it, and every value stays readable. The robot program can
still change the page.

When the robot enables, an open System menu or Diagnostics page closes. The touchscreen is also
off, with no border:

- for a few seconds after the board connects, until it learns the robot is not enabled;
- for about 10 seconds after the connection drops under an enabled robot.

## Rotation and dimming

**Rotation.** The picture turns to stay upright as you turn the board. A new position has to hold
steady for half a second before the picture turns. Swipe directions turn with it. The robot
program can instead fix the orientation (landscape, portrait, or either one upside-down), which
suits a board mounted at an angle.

**Dimming.** An AMOLED screen can burn in if it shows the same picture for hours. To prevent that,
the board dims and turns off its screen in these situations:

| Situation | Dims after | Turns off after |
| --- | --- | --- |
| Robot enabled, board moving | 15 s | Never |
| Robot enabled with the FMS attached, board moving | 15 s | 60 s |
| Robot disabled, board still | 60 s | 600 s |
| Anything else | Never | Never |

A touch, a swipe or a page change turns the screen back on at once. A touch on a dark screen only
wakes it: it does not also press what is under your finger. A camera page keeps the screen on, and
so does a board that is not connected. Against burn-in, the picture also shifts by up to 2 pixels
every two minutes.

## Cameras

When the robot program shares a camera with WPILib's `CameraServer`, the board adds a page for it
in the camera group (swipe up or down to reach it). The page shows live video under the camera's
name. Only the camera on screen plays.

- **`No signal - retrying`:** the video stopped for about 3 seconds. It comes back by itself when
  the stream recovers.
- **`>16 KB skipped`** in place of the name, or **`Frames over 16 KB skipped`** in the middle of
  the screen: the camera sends pictures larger than the board can hold (the number is that size),
  and those are not shown. Lower the stream's resolution, or raise its JPEG compression, in the
  camera's settings. The message clears about 5 seconds after the last skipped picture.
- **`Retrying`, `HTTP nnn` or `Bad URL`** after the name: the stream never started. `HTTP nnn` is
  the camera's error code.
- The System menu cannot open over a camera page. Swipe to another page first.

## Saved logs

The board can copy the Systemcore's support bundle (an archive of its logs) and keep it, so you
can read it later away from the robot.

- **Save logs** copies one bundle when you hold the row. The row shows `Saving N%`, then `Saved`
  or the reason it failed. It never runs while the robot is enabled.
- With several boards, only one saves at a time. The others show `Waiting turn` and start when it
  finishes, the lowest Device ID first.
- The board also saves one bundle by itself after an FMS match, once the robot has been disabled
  for 15 s. This has been tested only with simulated matches, not at a real event.
- The board keeps up to 32 bundles and deletes the oldest when it needs room.
- **Export logs** restarts the board as a read-only USB drive. Copy the files off, then eject the
  drive. The board goes back to normal after an eject, a tap on its screen, or 10 minutes unused.
  Unplugging it always does.

**MicroSD card.** With a MicroSD card in the slot, the board keeps all logs on the card instead, in
its top-level folder, and deletes its own oldest files when the card fills. Each bundle saved to a
card also includes the robot program's newest log file, when the Systemcore offers it. The board
never formats a card and never touches other files on it. Use a card formatted FAT32: cards larger
than 32 GB usually come formatted exFAT, which the board cannot read, and it then keeps the logs in
its own memory. With a card in, Export logs shows the card itself as the USB drive. A card put in
after power-up is found when a save starts or the System menu opens.

## Troubleshooting

### The board is stuck on Connecting

1. Read the line under the title (see [the table](#what-the-screen-shows-at-power-up)).
2. `Waiting for the USB link`: the board has no network link yet. See
   [The computer does not see the board](#the-computer-does-not-see-the-board).
3. `Looking for the robot` or `No answer, retrying`: the board has a link but no NT4 server
   answers. Check that the robot code or the simulator is running.
4. Long-press, then tap Diagnostics, for the NT4 status and the address the board is using.

### The computer does not see the board

- Use a USB cable that carries data. A charge-only cable powers the board and nothing else.
- Unplug the board and plug it in again.
- The board appears as a USB network adapter. On Windows it can take a few seconds to show up.
- A drive named `RP2350` means the board is in BOOTSEL mode, not running Canary. Load firmware
  ([flashing.md](flashing.md)), or unplug it and plug it in again without holding the BOOT
  button.
- If Windows Device Manager shows an error for the board, report it with the firmware version:
  use the Bug report form ([CONTRIBUTING.md](../CONTRIBUTING.md#open-an-issue)).

### A page shows something unexpected

| You see | Meaning |
| --- | --- |
| A grey square | The board has no reading for that widget yet. |
| `--` | The value is missing or unreadable. |
| `None found` on Auto | The robot program has not published an autonomous Selectable. |
| `No active alerts` | The Systemcore reports no active alerts. |
| No Radio page | The Systemcore does not have the [Canary package](#alerts) installed, or your robot code [excludes](nt4-api.md#excluding-built-in-pages) the page. |
| `Reachable: No` on the Radio page | The radio does not answer. |
| `Too small` on a custom page | The page gave a widget less room than it needs. See [Minimum sizes](nt4-api.md#minimum-sizes). |
| A custom page is missing | Read the page's result on `/Canary/Status/Pages`. See [When a page does not show up](custom-pages.md#when-a-page-does-not-show-up). |
| A camera message | See [Cameras](#cameras). |

### The screen is dark

The screen dims and turns off on purpose (see [Rotation and dimming](#rotation-and-dimming)).
Touch it. If it stays dark, unplug the board and plug it in again.

### A tap or swipe does nothing

The robot is enabled, or the board has just connected and is still checking whether it is. See
[While the robot is enabled](#while-the-robot-is-enabled).

## More than one board

One board needs no setup. You can also plug in several, each in its own USB port, for example one
beside each mechanism. Each follows the robot program the same way unless it is addressed by its
**Device ID**, so it can show a different page on each. A
swipe changes only the board you touch. To find which board is which, read the ID on its
`Connecting` screen or its Diagnostics page, and label the boards. Swapping two between USB ports
changes nothing, but replacing a board means a new ID in the robot code. See
[custom-pages.md](custom-pages.md#more-than-one-board).

## Glossary

- **BOOTSEL**: the chip's built-in firmware-loading mode (the web flasher calls it flash mode). The
  board shows up as a USB drive named `RP2350` that takes a firmware file.
- **Device ID**: the six-character name of one board, fixed by its chip.
- **Driver Station**: the laptop program a drive team uses to enable and disable the robot.
- **FMS**: the Field Management System, the software that runs matches at an event and controls
  the robots.
- **Group**: one of the three sets of pages you swipe up and down between: built-in, custom and
  camera.
- **NT4**: NetworkTables 4, how FRC robot programs share named values over the network. The robot
  program (or the simulator) runs the server, and the board is a client.
- **Selectable**: a WPILib Tunables list of options the robot program publishes, such as the
  autonomous routines, for a dashboard to pick from.
- **Systemcore**: the FRC robot controller that replaces the roboRIO.
- **Topic**: one named value in NT4, such as `/DriveState/Pose`.
- **UF2**: the firmware file format a board in BOOTSEL mode takes as a file copy.
