# Flashing the firmware

How to put Canary firmware on a board or update it, and how to tell that it worked. Read it before
you plug a new board into a robot.

Use the web flasher at <https://canary.jon-smith.dev/flash/>. If your browser cannot use it, copy
a `.uf2` file onto the board by hand instead.

## What you need

- The board and a USB cable that carries data. A charge-only cable powers the board and nothing
  else.
- A computer with Chrome or Edge, or an Android phone with Chrome. Firefox, Safari and every iOS
  browser cannot flash the board.

Flash from the computer, not from the robot. Plug the board into the robot afterwards.

## Put the board in BOOTSEL mode

**BOOTSEL mode** (the web flasher calls it flash mode) is the chip's built-in firmware-loading
mode: the board stops running Canary and waits for new firmware. There are two ways in, both with
the board plugged into the computer:

- **The board already runs Canary:** long-press the screen until the System menu opens, then hold
  **Update firmware** until its bar fills. The screen goes dark. The row is unavailable while the
  robot is enabled.
- **The board is new or stuck:** unplug it, hold the **BOOT** button, plug it in, then let go.
  If it is already plugged in, hold **BOOT**, press and release **RST** (reset), then let go of
  **BOOT**.

The two buttons are on the back of the board, on either side of the USB-C connector: **BOOT** on
the right and **RST** on the left, with the connector facing down. The
[Waveshare wiki](https://www.waveshare.com/wiki/RP2350-Touch-AMOLED-1.64) has more photos.

![The back of the board, with arrows to the RST button left of the USB-C connector and the BOOT button right of it](../site/public/media/images/board-buttons.png)

## Flash with the web flasher

1. Open <https://canary.jon-smith.dev/flash/> in Chrome or Edge.
2. [Put the board in BOOTSEL mode](#put-the-board-in-bootsel-mode).
3. Press **Connect and flash** and pick the RP2350 boot device in the browser's list.
4. Wait. Keep the cable in and the tab open. The flasher downloads the latest release and checks
   that it is genuine and complete before it writes anything. Then it writes the firmware and
   reads it back to compare.
5. When it says the firmware was flashed and verified, the board restarts by itself. Do not unplug
   it until its screen comes up.

The board keeps its saved logs. To erase them too, tick **Also delete the saved logs** before you
press the button.

## How you know it worked

- The flasher says it flashed a version and verified it by reading it back.
- The board's screen comes up on the `Connecting` page (see the
  [user guide](user-guide.md#what-the-screen-shows-at-power-up)).
- Long-press the screen. The last line of the System menu names the running firmware. It matches
  the version the flasher reported.

Next: [plug the board into the robot](user-guide.md#what-the-screen-shows-at-power-up), and to show
your own values, [make a custom page](custom-pages.md).

## Load a UF2 file by hand

A **UF2** file is firmware packed so that a board in BOOTSEL mode takes it as a plain file copy.
Use this route when no Chrome or Edge is available, or the flasher cannot see the board. Nothing
checks that the file is genuine, so get it only from the project's releases.

1. Download `canary-<version>.uf2` from the latest
   [release](https://github.com/j0n5m1th/canary/releases/latest).
2. [Put the board in BOOTSEL mode](#put-the-board-in-bootsel-mode). A drive named `RP2350`
   appears on the computer.
3. Drag the `.uf2` file onto that drive. The drive disappears and the board restarts by itself.
4. Check it as in [How you know it worked](#how-you-know-it-worked). There is no flasher message.

To build your own `.uf2` from source, see [developing.md](developing.md#flash-a-board).

## If it fails

| You see | Do this |
| --- | --- |
| The page says the browser cannot flash | Use Chrome or Edge, on a page whose address starts with `https://`. |
| The board is not in the browser's list | Put it in BOOTSEL mode first. On Windows or Linux it may need a driver or a udev rule: see [troubleshooting](https://canary.jon-smith.dev/docs/troubleshooting/#flashing). |
| The flash stopped, or the cable came out | Try again. A board with no valid firmware starts in BOOTSEL mode by itself. If it does not, unplug it, hold the BOOT button and plug it in. |
| The flasher reports a verification failure | Flash again. If it fails again, load the UF2 file by hand. |
| The screen stays dark after the restart | Unplug the board and plug it in. See [the screen is dark](user-guide.md#the-screen-is-dark). |
| A drive named `RP2350` appears when you plug the board in | The board is in BOOTSEL mode with no working firmware. Flash it again. |
