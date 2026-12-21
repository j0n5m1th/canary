---
title: Features
description: The main things Canary does, at a glance.
section: Start
order: 4
---

Canary is a pocket dashboard. It is not a Driver Station, and it does not replace a full dashboard
on a laptop.

## Pages

[Built-in pages](/docs/built-in-pages/) need no setup.
[Custom pages](/docs/custom-pages/) are JSON your robot program publishes.
The gestures are in [Getting started](/docs/getting-started/#use-it).

![Swiping through the built-in pages, with the dot row showing where you are](/media/gifs/swipe-radio.gif)

## Safe during a match

The board ignores the touchscreen while the robot is enabled, and a pulsing border shows it. You
can leave the board on the robot during a match.

## Cameras

The board shows the MJPEG stream of each camera the robot program shares with WPILib's
`CameraServer`, from the robot or a coprocessor.

![Swiping to a camera page and watching its stream](/media/gifs/camera.gif)

## Controls on a page

A custom page can include a button, a switch, a slider or a list of options. A tap or a drag writes
the choice back to the robot. The controls do nothing while the robot is enabled.

![Tapping a selectable and a button on a custom page; the robot confirms each choice](/media/gifs/controls.gif)

## The screen follows the board

Turn the board and the picture stays upright, or have the robot program lock the orientation. The
screen dims, and can turn off, so a still picture does not burn into it. A touch wakes it without
pressing anything.

![The board turned a quarter turn: the picture stays upright](/media/gifs/rotation.gif)

## Mount it anywhere

Canary is small and needs only a USB cable to the Systemcore, so you can mount it wherever it is
easy to see and reach. The [printable sled](/docs/print-and-assemble/) mounts with two #8-32 screws
on 2.5 in centers.

## System menu

A long press on any page opens the System menu. It lets you act on the Systemcore without a
Driver Station:

- **Restart Robot Code** and **Reboot Systemcore**.
- **Save logs** stores a support bundle on the board, and **Export logs** shows the saved bundles
  as a USB drive.
- **Diagnostics** shows the board's own state, and **Update firmware** puts it in BOOTSEL
  mode (flash mode) to load new firmware.

Each action needs a hold of a second and a half, so a stray touch does nothing. Every action is
refused while the robot is enabled. Restart and reboot are also refused while a Driver Station or
the FMS is attached. A row that is not available says why.

![Long-pressing to open the System menu, then holding Restart robot code to confirm](/media/gifs/system-menu.gif)

## Support bundles

Save a Systemcore support bundle (an archive of its logs) from the System menu, then copy the saved
bundles to a computer or phone through Export logs. The board also saves one by itself after each
FMS match. With a MicroSD card in the board, each bundle also holds the robot program's newest log
file, when the Systemcore offers it. Where the card goes is in
[Print and assemble](/docs/print-and-assemble/#assemble).
