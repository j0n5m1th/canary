---
title: Getting started
description: Plug Canary in, see your robot's data, and learn the gestures.
section: Start
order: 1
---

Canary is a small touch-screen board that shows live data from your robot. It plugs into the
Systemcore, or a computer running the WPILib simulator, over USB. It reads everything over
NetworkTables, the way WPILib robot programs share their values.

<div class="canary-iso" role="img" aria-label="Drawing of the Canary board in its case, mounted on its sled"></div>

## What you need

- **The board:** a [Waveshare RP2350-Touch-AMOLED-1.64](https://www.waveshare.com/wiki/RP2350-Touch-AMOLED-1.64),
  from Waveshare or a distributor. A new board needs the Canary firmware first: use the
  [firmware flasher](/flash/) in Chrome or Edge on a computer, or in Chrome on Android.
- **A USB cable that carries data:** USB-A on the Systemcore's (or computer's) end, USB-C on the
  board's end. A charge-only cable does not work.
- **Robot code:** any WPILib robot program. It runs the NetworkTables server the board reads.
- **Optional:** a MicroSD card (for example 8 GB, formatted FAT32) for larger saved logs, and a
  [printed case and sled](/docs/print-and-assemble/) to mount the board.

## Connect it

1. Plug the board into a USB port on the Systemcore, or on a computer running the WPILib
   simulator. The robot sees it as a network adapter.
2. The board shows the **Connecting** screen while it looks for the robot program.
3. Once connected, it shows the **Pre-Match** page, or the page your robot program asks for.

A simulator publishes less than a real robot, so pages that read the Systemcore (Alerts, Radio,
Overview, System and Factory) stay empty in simulation.

If the board stays on Connecting, see [Troubleshooting](/docs/troubleshooting/).

## Use it

| Gesture | What it does |
| --- | --- |
| Swipe left or right | Moves to the next or previous page in the current group: built-in pages, your custom pages, or camera pages. |
| Swipe up or down | Moves to the next or previous group. |
| Tap a button or option list | Runs the command or picks the option on your robot. |
| Long press | Opens the **System menu**: diagnostics, restart robot code, reboot the Systemcore, save and export logs, and update firmware. |

![A long press opening the System menu, then holding Restart robot code](/media/gifs/system-menu.gif)

The [built-in pages](/docs/built-in-pages/) show the robot's state with no setup. To show your own
values, publish a [custom page](/docs/custom-pages/).

## Keep it up to date

Open the [firmware flasher](/flash/) in Chrome or Edge, put the board in BOOTSEL mode (flash mode,
where it waits for new firmware) as the flasher's steps show, and press **Connect and flash**. The
flasher checks that the firmware is genuine before it writes anything. The
[release notes](/docs/release-notes/) say what changed. If flashing fails, see
[Troubleshooting](/docs/troubleshooting/#flashing).

![The flasher page: connect, flash and verify](/media/gifs/flasher.gif)

## Canary stores no settings

Nothing you configure is saved on the board. Your robot program decides what the board shows, so
every reboot or dropped connection starts from the same place, and a borrowed board has no
leftover setup.
