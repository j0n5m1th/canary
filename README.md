<p align="center">
  <img src="img/logo.svg" width="160" alt="Canary logo">
</p>

<h1 align="center">Canary</h1>

<p align="center">A live dashboard for your FRC robot, on a small touch screen.</p>

<p align="center"><a href="https://canary.jon-smith.dev">Website</a> ·
<a href="https://canary.jon-smith.dev/flash/">Flash the firmware</a> ·
<a href="https://canary.jon-smith.dev/builder/">Page builder</a> ·
<a href="https://canary.jon-smith.dev/docs/">Docs</a> ·
<a href="https://github.com/j0n5m1th/canary/releases">Releases</a> ·
<a href="https://github.com/j0n5m1th/canary/issues/new/choose">Report a problem</a></p>

| Pre-Match | Field | A custom page |
| --- | --- | --- |
| ![Pre-Match page](docs/img/screen-pre-match.png) | ![Field page](docs/img/screen-field.png) | ![A custom page with option buttons](docs/img/screen-custom-page.png) |

Canary turns a small touch-screen board into a pocket dashboard for your robot. Plug it into the
Systemcore with one USB cable and, with no setup, it shows whether the robot is ready for a match:
robot code, Driver Station and field links, alerts, battery, CAN buses, the radio, swerve telemetry
and camera streams. Your robot code can add pages of its own.

## What it does

- **Needs no setup.** The board appears to the robot as a USB network adapter and finds the
  robot's NetworkTables server by itself. There is no vendor library to install.
- **Shows live pages you swipe between.** Built-in pages cover match readiness, the field, swerve,
  alerts, the radio and Systemcore health. Each camera the robot shares gets its own page.
- **Shows your own values.** Your robot program publishes a page as a short JSON text, and the
  board shows it at once, with no firmware change. Buttons, switches, sliders and option lists on
  a page can write back to the robot.
- **Is safe during a match.** While the robot is enabled the touchscreen is off, so nothing can be
  changed by accident.
- **Helps in the pit.** A long press opens a menu to restart robot code, reboot the Systemcore, and
  save the Systemcore's logs onto the board to copy off later.

**NetworkTables** (NT4) is how WPILib robot programs share named values, such as a sensor reading
or the match state. The **Systemcore** is the FRC robot controller that replaces the roboRIO.

## What you need

- A [Waveshare RP2350-Touch-AMOLED-1.64](https://www.waveshare.com/wiki/RP2350-Touch-AMOLED-1.64)
  board. It is the only supported board.
- A USB cable that carries data, with USB-C on the board's end. A charge-only cable does not work.
- A Systemcore, or a computer running the WPILib robot simulator.
- Optional: a MicroSD card for larger saved logs, and a printed case and mount
  ([print and assemble](https://canary.jon-smith.dev/docs/print-and-assemble/); the files are in
  [hardware/](hardware/README.md)).

## Quick start

1. **Flash the firmware** with the [web flasher](https://canary.jon-smith.dev/flash/) in Chrome or
   Edge. [docs/flashing.md](docs/flashing.md) has the steps, the manual route and what to do if it
   fails.
2. **Plug it in** to the Systemcore, or to the computer that runs the simulator. The board shows a
   `Connecting` page until it finds the robot program, then the Pre-Match page.
3. **Use it.** Swipe left or right to change pages. Long-press for the System menu.
   [docs/user-guide.md](docs/user-guide.md) explains every page and gesture, and what to do when
   something looks wrong.

## Show your own values

A custom page is a small JSON file in your robot project. Design it in the
[page builder](https://canary.jon-smith.dev/builder/), or write it by hand:

```json
{
  "version": 1,
  "order": 10,
  "landscape": { "grid": [8, 4] },
  "portrait": "same",
  "widgets": [
    { "type": "numeric", "topic": "/Telemetry/Shooter RPM", "label": "RPM", "decimals": 0,
      "landscape": { "at": [0, 0], "size": [4, 1] } }
  ]
}
```

Save it as `src/main/deploy/pages/Shot.json` in your robot project. This `Robot` class (WPILib
2027 Java) publishes it when the robot program starts, and publishes the `Shooter RPM` value it
shows:

```java
import java.io.IOException;
import java.nio.file.Files;
import org.wpilib.driverstation.DriverStationErrors;
import org.wpilib.framework.TimedRobot;
import org.wpilib.networktables.NetworkTableInstance;
import org.wpilib.networktables.StringPublisher;
import org.wpilib.system.Filesystem;
import org.wpilib.telemetry.Telemetry;

public class Robot extends TimedRobot {
  private final NetworkTableInstance nt = NetworkTableInstance.getDefault();
  private final StringPublisher shotPage = nt.getStringTopic("/Canary/Pages/Shot").publish();

  public Robot() {
    try {
      var file = Filesystem.getDeployDirectory().toPath().resolve("pages/Shot.json");
      shotPage.set(Files.readString(file)); // UTF-8
    } catch (IOException e) {
      DriverStationErrors.reportWarning("Canary page not published: " + e, false);
    }
  }

  @Override
  public void robotPeriodic() {
    Telemetry.log("Shooter RPM", 3000.0); // your shooter's speed
  }
}
```

[docs/custom-pages.md](docs/custom-pages.md) walks through it step by step, with Java, C++ and
Python code, a way to try it in the simulator, and how to find out why a page does not show. More
pages to copy are in [examples/pages/](examples/pages/README.md).

## Documentation

| If you are... | Read |
| --- | --- |
| Setting up a board | [Flashing](docs/flashing.md), then the [User guide](docs/user-guide.md) |
| Writing robot code | [Custom pages](docs/custom-pages.md), then the [NT4 reference](docs/nt4-api.md) |
| Reporting a problem or contributing | [CONTRIBUTING](CONTRIBUTING.md), [SECURITY](SECURITY.md) |
| Changing the firmware | [Developing](docs/developing.md), then [Architecture](docs/architecture.md) |
| Adding a board | [Adding a board](docs/internals/adding-a-board.md) |
| Making a release | [Releasing](docs/releasing.md) |
| Looking for anything else | The [documentation map](docs/README.md), [CHANGELOG](CHANGELOG.md), [ROADMAP](ROADMAP.md) |

The website, <https://canary.jon-smith.dev>, has the flasher, the page builder (a drag-and-drop
editor for custom pages), short guides (getting started, the built-in pages, a custom-page overview
and troubleshooting) and the widget and NT4 references. The full custom-page walkthrough with robot
code is [docs/custom-pages.md](docs/custom-pages.md). The site's source is in [site/](site/README.md).

## Build from source

Building needs a toolchain, from the compiler to the Pico SDK; what to install first is in
[docs/developing.md](docs/developing.md#set-up). Then:

```
python scripts/setup-dev.py
```

```
python scripts/build.py
```

```
python scripts/flash-bootsel.py
```

The first command installs the formatter and the commit hook. The last one needs the board in
BOOTSEL (flash) mode.

## Status and compatibility

- The firmware version is in the `VERSION` file. Changes are in [CHANGELOG.md](CHANGELOG.md).
- Built and tested with the Systemcore and with the WPILib simulator on a computer. Other robot
  controllers are untested.
- Only the Waveshare RP2350-Touch-AMOLED-1.64 is supported. The source also builds for the
  Waveshare RP2350-LCD-1.47-A as an unsupported reference board. To add a board, follow
  [Adding a board](docs/internals/adding-a-board.md).

## License and credits

Canary is free software, licensed under the [GNU General Public License, version 3](LICENSE).
Third-party code keeps its own license: the libraries Canary builds on (among them the Pico SDK,
TinyUSB, LVGL, JPEGDEC and FatFs) and their notices are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Canary is an independent project. It is not affiliated with any organization or company.
