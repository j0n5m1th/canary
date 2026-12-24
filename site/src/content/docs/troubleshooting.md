---
title: Troubleshooting
description: Fixes for a dark screen, cameras, selectables, flashing and connections.
section: Help
order: 1
---

## The board stays on "Connecting"

- Check that the USB cable carries data (some are charge-only) and is firmly in the port.
- Make sure your robot program, or the simulator, is running: the board connects to its
  NetworkTables server.
- Long-press, then tap **Diagnostics**, to see the USB link and the connection to the robot.

## The screen is dark, or a tap does nothing

The screen dims, and can turn off, so a still picture does not burn in. A touch wakes it up.

While the robot is enabled, the touchscreen does nothing: swipes, taps and the System menu wait
until the robot is disabled. A pulsing border around the screen shows that the robot is enabled.
Touch is also ignored for a few seconds after the board connects, while it checks whether the
robot is enabled.

## A System menu row is grey

The row says why. Restart and reboot are unavailable while the robot is enabled, a Driver Station
is attached, or the field (FMS) is attached; use the Driver Station's own buttons then. Save logs
is unavailable while the robot is enabled or a camera page is open. Diagnostics is always
available.

## A camera does not show up

- The robot program has to share the camera with WPILib's `CameraServer`. The board then adds a
  page for it: swipe up or down to the camera pages.
- The camera's stream must be MJPEG at a numeric address on the robot's network (like
  `10.0.0.2`). A host name does not work.
- Only the camera on screen plays.
- If the name at the top says `>16 KB skipped`, the pictures are too big. Lower the stream's
  resolution or raise its compression in the camera's settings.

## A selectable does not confirm or change

- A tap only sends your choice. It shows in the warning color until the robot code confirms it.
  If the robot code never confirms, it stays that way.
- Taps are ignored while the robot is enabled, and for a few seconds after the board connects.
- A button group shows at most four options. For more, use a selectable.

## Flashing

### The browser cannot flash

Flashing uses WebUSB, which only Chrome and Edge support (on a computer, or Chrome on Android),
over HTTPS. Firefox, Safari and every iOS browser cannot flash.

### The board is not in the list

Put the board in BOOTSEL mode (flash mode) first; the [firmware flasher](/flash/) lists the steps.
Long-press the screen until the System menu opens, then hold **Update firmware** until the bar
fills. For a new or stuck board, unplug it, hold the **BOOT** button, plug it back in, then let go.
BOOT is on the back of the board, right of the USB-C connector; **RST** (reset) is on the left.
With the board plugged in, holding BOOT while you press and release RST works too.

![The back of the board, with arrows to the RST button left of the USB-C connector and the BOOT button right of it](/media/images/board-buttons.png)

### Windows

If the board does not appear, its boot-ROM interface may need a WinUSB driver. Install it with
Zadig on the interface named **RP2 Boot (Interface 1)** only, never interface 0.

### Linux

Install the [udev rule](/70-rp2350-bootsel.rules) into `/etc/udev/rules.d/`, run
`sudo udevadm control --reload-rules`, then plug the board in again. Browsers installed as Snap or
Flatpak packages may block USB access.

### Android

A typical USB-C cable is enough, but a low-power phone may not be able to power the board.

### A flash failed or was interrupted

A board with no valid firmware starts in BOOTSEL mode by itself, so try again. If it does not,
unplug it, hold the BOOT button and plug it back in.

## A custom page does not appear

Read `/Canary/Status/Pages` (with several boards, `/Canary/Devices/<id>/Status/Pages`): the board
reports there why it refused a page. The
[page builder](/builder/) runs the same checks and shows the same errors before you publish.
