# Custom pages

How to make a screen of your own and have your robot code show it on the board, for anyone who
writes robot code. Your robot program describes the page in a short JSON file and publishes it over
NT4. There is no firmware change and no reflash, and you can change a page while the robot runs.

The guide goes from an empty file to a working page, then helps you choose widgets and sizes.
Every field, limit and rule is in the reference, [nt4-api.md](nt4-api.md).

Terms used here:

- **NT4** (NetworkTables 4) is the protocol WPILib robot programs use to share named values. Canary
  connects to the robot's NT4 server and reads the values you ask it to show.
- A **topic** is one named value in NT4, for example `/Telemetry/Shooter RPM`.
- A page's **key** is its name, for example `Shot`. The page lives on the topic
  `/Canary/Pages/Shot`.
- A **widget** is one box on the page: a number, a bar, a light, a button.
- **Tunables** are WPILib values the driver can change from a dashboard, such as a `Selectable` (a
  list of choices) or a command. Robot code shares one with `Tunables.publish("Auto", chooser)`,
  which puts it under `/Tunables/Auto`.

## The path, in order

1. [Design the page](#1-design-the-page): drag widgets in the page builder, or write the JSON.
2. [Check it](#2-check-it-on-your-computer) on your computer.
3. [Try it](#3-try-it-without-robot-code) on the board with a script (optional).
4. [Put it in your robot project](#4-publish-it-from-robot-code) and publish it from robot code.
5. [Run the robot code](#5-run-it-in-the-simulator-or-on-the-robot) in the simulator or on the
   robot, with the board connected.
6. [Show the page and read its status](#6-show-the-page-and-check-its-status).

## Your first page

### 1. Design the page

**In the browser.** The [page builder](https://canary.jon-smith.dev/builder/) on the project's
website draws the page with the firmware's own code, so what you see is what the board draws. It
checks the page with the firmware's own parser. When you are done it can copy or download the page
JSON, copy robot code for Java, C++ or Python, and save the pages into your robot project's
`src/main/deploy/pages` folder. Nothing leaves your browser until you share it. If you use it, you
can skip to [step 4](#4-publish-it-from-robot-code).

**By hand.** Save this as `Shot.json`. The file name (without `.json`) is the page's key.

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

What each part means:

- `version` is always `1`. `order` puts the page in the swipe order among custom pages (lower comes
  first, and every visible page needs its own number).
- `landscape.grid` cuts the screen into 8 columns and 4 rows when the board is held sideways.
  `"portrait": "same"` reuses that grid when the board is held upright.
- Each widget has a `type`, the `topic` it shows, a `label` (its caption) and a `landscape` cell.
  `at` is the top-left cell as `[column, row]`, counting from 0. `size` is `[columns, rows]`.
- A `numeric` widget also needs `decimals`, the number of digits after the decimal point.

The format is strict. Nothing is filled in for you, and a misspelled or unknown field is an error.

Some editors can check the file as you type. See [Editor help](#editor-help).

### 2. Check it on your computer

The page builder already checks a page as you edit, so skip steps 2 and 3 if you used it. Otherwise
you need a copy of this repository and its Python packages. Python is all you need; the firmware
tools in [developing.md](developing.md) are not. Get them once:

```
git clone https://github.com/j0n5m1th/canary.git
cd canary
pip install -r scripts/requirements.txt
```

Then run:

```
python scripts/publish-page.py --check Shot.json
```

The command talks to no board and no robot. It prints nothing and exits with 0 when the page is
valid. When it is not, it prints one line per problem, in the same form the board uses:

```
Shot.json: widgets[0].decimals: required for numeric
```

### 3. Try it without robot code

This step is optional. It shows the page on the board before you write any robot code. The board
must be flashed ([flashing.md](flashing.md)), plugged into the Systemcore or into a computer that
runs the WPILib robot simulator, and past the `Connecting` page. Then publish the page from your
computer:

```
python scripts/publish-page.py --host <ip of the NT4 server> --activate Shot.json
```

`--activate` switches the board to the page. For a simulator on the same computer the address is
`127.0.0.1`. For a robot, connect your computer to the robot's network and use the Systemcore's
address, `10.TE.AM.2` (team 254 is `10.2.54.2`); the board's Overview page shows the Systemcore's
WiFi and Ethernet addresses. The page stays only while the script is running, so leave it open (or add
`--retained` so the server keeps the page after the script exits; remove it later with
`--remove Shot`). Add `--watch` to publish again each time you save the file.

The value `/Telemetry/Shooter RPM` must exist on the server for the widget to show a number.
Until it does, the widget shows `--`. The robot code in step 4 publishes it.

### 4. Publish it from robot code

For the real robot, the page lives in your robot project and the robot program publishes it. A page
published by a script (step 3) disappears when the script stops.

**Where each file goes**

| What | Where |
| --- | --- |
| The page file | `src/main/deploy/pages/Shot.json` in a Java or C++ WPILib project. Deploying the robot code copies the whole `deploy` folder to the robot. A RobotPy project keeps its deployed files in its own `deploy` folder; `get_deploy_directory()` finds it. |
| The publisher code | Your robot class: `Robot.java`, `Robot.cpp` and `Robot.hpp`, or `robot.py`. Put the fields at class level and the file read in the robot class's constructor (`__init__` in Python). |

The robot program reads the file once at start-up and publishes it. These three versions do that,
and also publish the `Shooter RPM` value the page shows (put your shooter's real speed in place of
`3000.0`). WPILib's `Telemetry` puts that value on the topic `/Telemetry/Shooter RPM`. The page
builder's "copy robot code" button writes the same publisher for every page of a project, so use
whichever you prefer. To also have the robot code report a rejected page, see [When a page does not
show up](#when-a-page-does-not-show-up).

Keep the publisher in a field, not in a local variable. A publisher that is garbage-collected stops
publishing. The C++ version is one class with the bodies written inline; split it between
`Robot.hpp` and `Robot.cpp` the way your project already is. The code is for WPILib 2027, the
release that runs on the Systemcore.

**Java**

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

**C++**

```cpp
#include <fstream>
#include <sstream>

#include "wpi/framework/TimedRobot.hpp"
#include "wpi/nt/NetworkTableInstance.hpp"
#include "wpi/nt/StringTopic.hpp"
#include "wpi/system/Errors.hpp"
#include "wpi/system/Filesystem.hpp"
#include "wpi/telemetry/Telemetry.hpp"

class Robot : public wpi::TimedRobot {
 public:
  Robot() {
    std::ifstream file(wpi::filesystem::GetDeployDirectory() + "/pages/Shot.json");
    if (!file) {
      WPILIB_ReportWarning("Canary page file missing");
      return;
    }
    std::stringstream text;
    text << file.rdbuf();
    m_shotPage.Set(text.str());
  }

  void RobotPeriodic() override {
    wpi::telemetry::Log("Shooter RPM", 3000.0);  // your shooter's speed
  }

 private:
  wpi::nt::NetworkTableInstance m_nt = wpi::nt::NetworkTableInstance::GetDefault();
  wpi::nt::StringPublisher m_shotPage = m_nt.GetStringTopic("/Canary/Pages/Shot").Publish();
};
```

**Python (RobotPy)**

```python
from pathlib import Path

import ntcore
import telemetry
import wpilib


class MyRobot(wpilib.TimedRobot):
    def __init__(self):
        super().__init__()
        nt = ntcore.NetworkTableInstance.get_default()
        self.shot_page = nt.get_string_topic("/Canary/Pages/Shot").publish()
        page = Path(wpilib.get_deploy_directory()) / "pages" / "Shot.json"
        self.shot_page.set(page.read_text(encoding="utf-8"))

    def robot_periodic(self):
        telemetry.log("Shooter RPM", 3000.0)  # your shooter's speed
```

Publish once at start-up. When the robot code restarts, it publishes the same text again. The board
sees an identical page and changes nothing on screen.

### 5. Run it in the simulator or on the robot

**Simulator.** Start your robot code in WPILib's simulation: the "Simulate Robot Code" command in
VS Code, or `./gradlew simulateJava` (`simulateNative` for C++, `robotpy sim` for Python). Plug the
board into the same computer. The board connects to the simulator's NT4 server, and the robot code
publishes the page to it at start-up. The simulator reads the deploy folder from your project, so
there is nothing to deploy. A computer running a simulator has no Systemcore, so the Systemcore
pages stay empty.

**Robot.** Deploy the robot code as usual and plug the board into the Systemcore.

Either way, the page appears once the board is past the `Connecting` page. Without a board you can
still check that the robot code published the page by listing the simulator's topics, which should
include `/Canary/Pages/Shot`:

```
python scripts/nt4-client.py --host 127.0.0.1 list
```

### 6. Show the page and check its status

Swipe up or down on the board to reach the custom pages, then left or right to step between them. Or
have the robot code write the key to `/Canary/ActivePage`, which switches the board to that page at
once:

```java
private final StringPublisher activePage =
    NetworkTableInstance.getDefault().getStringTopic("/Canary/ActivePage").publish();

// in the Robot constructor:
activePage.set("Shot");
```

## When a page does not show up

The board answers every page you publish on the topic `/Canary/Status/Pages`. It holds one JSON
text. With [several boards](#more-than-one-board), read each board's own
`/Canary/Devices/<id>/Status/Pages`. A release firmware image has no other feedback, so this is the first place to look.

<!-- fragment -->
```json
{"pages":{"Shot":"ok","Bad":"widgets[1].landscape.size[0]: 9 is out of range 1..8 (previous kept)"},
 "notes":[]}
```

- `"ok"` means the page loaded.
- Anything else reads `<path>: <reason>`. The path says where in the file the first problem is, for
  example `widgets[2].landscape.size[0]`. Fix that one and publish again. The board reports only the
  first problem, so you may find a second one next.
- `(previous kept)` at the end means an earlier good version of the page is still on screen.
- A problem with the key reads `key: ...`. The key must not be a built-in page name such as
  `Overview`, must not start with `Cam:`, and is at most 31 bytes.

To read it without writing code, run `python scripts/publish-page.py --host <ip> --status`, with
the address of the NT4 server (`127.0.0.1` for a simulator on the same computer). It prints the
`Info`, `PageKeys`, `CurrentPage` and `Pages` of each connected board, which are written once a board
is connected.

To have the robot code warn you on the Driver Station when the board rejects the page, read the
status topic in `robotPeriodic`. These versions are the ones from [step
4](#4-publish-it-from-robot-code) with that check added. Any JSON library works; the Java and C++
versions look for the page's own entry in the text. Each warns only when the page's entry is there
and is not `"ok"`, and checks again only when the status changes.

**Java**

```java
import java.io.IOException;
import java.nio.file.Files;
import org.wpilib.driverstation.DriverStationErrors;
import org.wpilib.framework.TimedRobot;
import org.wpilib.networktables.NetworkTableInstance;
import org.wpilib.networktables.StringPublisher;
import org.wpilib.networktables.StringSubscriber;
import org.wpilib.system.Filesystem;
import org.wpilib.telemetry.Telemetry;

public class Robot extends TimedRobot {
  private final NetworkTableInstance nt = NetworkTableInstance.getDefault();
  private final StringPublisher shotPage = nt.getStringTopic("/Canary/Pages/Shot").publish();
  private final StringSubscriber pageStatus =
      nt.getStringTopic("/Canary/Status/Pages").subscribe("");
  private String lastStatus = "";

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
    String status = pageStatus.get();
    if (!status.equals(lastStatus)) {
      lastStatus = status;
      int at = status.indexOf("\"Shot\":\"");
      if (at >= 0 && !status.startsWith("ok\"", at + 8)) {
        DriverStationErrors.reportWarning("Canary page status: " + status, false);
      }
    }
  }
}
```

**C++**

```cpp
#include <fstream>
#include <sstream>
#include <string>

#include "wpi/framework/TimedRobot.hpp"
#include "wpi/nt/NetworkTableInstance.hpp"
#include "wpi/nt/StringTopic.hpp"
#include "wpi/system/Errors.hpp"
#include "wpi/system/Filesystem.hpp"
#include "wpi/telemetry/Telemetry.hpp"

class Robot : public wpi::TimedRobot {
 public:
  Robot() {
    std::ifstream file(wpi::filesystem::GetDeployDirectory() + "/pages/Shot.json");
    if (!file) {
      WPILIB_ReportWarning("Canary page file missing");
      return;
    }
    std::stringstream text;
    text << file.rdbuf();
    m_shotPage.Set(text.str());
  }

  void RobotPeriodic() override {
    wpi::telemetry::Log("Shooter RPM", 3000.0);  // your shooter's speed
    std::string status = m_status.Get();
    if (status != m_lastStatus) {
      m_lastStatus = status;
      auto at = status.find("\"Shot\":\"");
      if (at != std::string::npos && status.compare(at + 8, 3, "ok\"") != 0) {
        WPILIB_ReportWarning("Canary page status: {}", status);
      }
    }
  }

 private:
  wpi::nt::NetworkTableInstance m_nt = wpi::nt::NetworkTableInstance::GetDefault();
  wpi::nt::StringPublisher m_shotPage = m_nt.GetStringTopic("/Canary/Pages/Shot").Publish();
  wpi::nt::StringSubscriber m_status = m_nt.GetStringTopic("/Canary/Status/Pages").Subscribe("");
  std::string m_lastStatus;
};
```

**Python (RobotPy)**

```python
import json
from pathlib import Path

import ntcore
import telemetry
import wpilib


class MyRobot(wpilib.TimedRobot):
    def __init__(self):
        super().__init__()
        nt = ntcore.NetworkTableInstance.get_default()
        self.shot_page = nt.get_string_topic("/Canary/Pages/Shot").publish()
        self.page_status = nt.get_string_topic("/Canary/Status/Pages").subscribe("")
        self.last_status = ""
        page = Path(wpilib.get_deploy_directory()) / "pages" / "Shot.json"
        self.shot_page.set(page.read_text(encoding="utf-8"))

    def robot_periodic(self):
        telemetry.log("Shooter RPM", 3000.0)  # your shooter's speed
        status = self.page_status.get()
        if status != self.last_status:
            self.last_status = status
            try:
                result = json.loads(status)["pages"].get("Shot", "")
            except (ValueError, KeyError):
                return
            if result and result != "ok":
                wpilib.report_warning(f"Canary rejected page Shot: {result}")
```

If the status says `ok` but you see nothing, check these:

- The board shows the `Connecting` screen until it has an NT4 connection. Pages do not show before
  that.
- Two visible pages cannot share an `order`. The second reads `not shown: order N is already used`.
- Only 8 custom pages are held at once.
- A widget whose cell is smaller than its kind's minimum shows a `Too small` widget instead. Make the
  cell bigger. The sizes are in [Minimum sizes](nt4-api.md#minimum-sizes).

## Pick a widget

Most pages need only a few kinds. The full list with every field is in [Widget
kinds](nt4-api.md#widget-kinds).

| To show | Use `type` | Notes |
|---|---|---|
| A number | `numeric` | `decimals` is required. `unit` is optional. |
| A number as a bar or a dial | `number_bar`, `radial_gauge` | `min`, `max` and `decimals` are required. |
| Text | `string` | |
| A true/false value as a light | `boolean` | `invert` makes `true` the bad state, for a fault flag. |
| A color | `color_view` | A `#RRGGBB` string, or a state number 0 to 3. |
| The robot's position | `pose2d` | A WPILib `Pose2d`. |
| Battery voltage | `voltage_view` | A bar with a fixed 6 to 13 V range. |
| The match clock | `match_time` | A `M:SS` countdown. |
| A list the driver picks from | `selectable`, `button_group` | A WPILib Tunables `Selectable`. |
| A command the driver can run | `command_button` | A WPILib Tunables `Command`. |
| A switch or a slider the driver moves | `toggle_switch`, `number_slider` | Writes the value back. |
| CAN bus health | `can_status`, `canivore` | Needs no topic. |
| Robot and Systemcore health | `battery`, `code_running`, `io_status`, ... | Needs no topic. The board knows the source. |

Only `command_button`, `selectable`, `button_group`, `toggle_switch` and `number_slider` write to
the robot. Every other kind only reads.

### What some of them look like

These are the board's own test images.

| Kind | Landscape |
|---|---|
| `toggle_switch` and `number_slider` | ![A toggle switch and a number slider](../tests/golden/writewidgets_landscape.png) |
| `selectable` | ![A Selectable widget](../tests/golden/selectable_confirmed_landscape.png) |
| `selectable`, picker open | ![A selectable's picker](../tests/golden/selectable_picker_landscape.png) |
| `button_group` | ![A button group](../tests/golden/buttongroup_selected_landscape.png) |
| `can_status` | ![The CAN status widget in four sizes](../tests/golden/can_demo_landscape.png) |
| `canivore` | ![A CANivore widget](../tests/golden/hub_canivore_healthy_landscape.png) |

There is no suitable test image for the other kinds, so none is shown.
`python scripts/widget-sizes.py <kind>` draws any kind at many sizes from the real widget code.

## Choose sizes

A page names the size of every widget. The recommended canvas is a landscape grid of 8 columns by 4
rows. One cell there is roughly 55 by 65 pixels. The suggestions below are not rules. Any size from
1 by 1 up is accepted, and a size too small for its kind shows a `Too small` widget.

| Kind | Size (columns x rows) | Why |
|---|---|---|
| `boolean`, `numeric`, `string`, `color_view`, `voltage_view`, `number_bar`, `command_button`, `selectable`, `toggle_switch`, `number_slider`, `pose2d` | 4 x 1 (any 2 to 8 wide) | One row of text, light, bar or button. Reads at 2 columns and works as a banner at 8. |
| `button_group` | 8 x 2 (1 to 4 rows) | A key strip over one button per option. Held upright, a 1-row group is too short for more than 2 options. |
| `match_time` | 2 x 2 | A large countdown. |
| `radial_gauge` | 2 x 2 (or 3 x 3, 4 x 4) | An arc with the value inside. A roughly square cell suits it. |
| `can_status` | 8 x 2 for the full readout, 4 x 1 or 1 x 4 for a health strip | See [CAN status](nt4-api.md#can-status). |
| `canivore` | 2 x 1 | See [CANivore](nt4-api.md#canivore). |

The portrait grid is separate. The usual pair is a landscape 8 by 4 and a portrait 4 by 8, with each
widget given its own `portrait` cell. A landscape cell is wide, so an upright board squeezes it: a
column that is about 55 pixels wide in landscape is about 33 pixels wide on the same grid held
upright. Use `"portrait": "same"` only when the layout still reads well on its side.

## A fuller page

This page has a landscape grid of 8 by 4, a separate portrait grid of 4 by 5 and five widgets. Save
it as `ShotFull.json` and run it through the check to see it work.

```json
{
  "version": 1,
  "order": 11,
  "landscape": { "grid": [8, 4] },
  "portrait":  { "grid": [4, 5] },
  "widgets": [
    { "type": "boolean", "topic": "/Robot/Shot/IsValid", "label": "Valid",
      "landscape": { "at": [0, 0], "size": [4, 1] },
      "portrait":  { "at": [0, 0], "size": [4, 1] } },
    { "type": "numeric", "topic": "/Robot/Shot/Distance", "label": "Dist",
      "decimals": 2, "unit": " m",
      "landscape": { "at": [4, 0], "size": [4, 1] },
      "portrait":  { "at": [0, 1], "size": [4, 1] } },
    { "type": "radial_gauge", "topic": "/Robot/Arm/Degrees", "label": "Arm",
      "min": 0, "max": 180, "decimals": 0,
      "landscape": { "at": [0, 1], "size": [2, 2] },
      "portrait":  { "at": [0, 2], "size": [2, 2] } },
    { "type": "pose2d", "topic": "/DriveState/Pose", "label": "Pose",
      "landscape": { "at": [2, 1], "size": [4, 1] },
      "portrait":  { "at": [2, 2], "size": [2, 2] } },
    { "type": "selectable", "topic": "/Tunables/Auto Selectable", "label": "Auto",
      "landscape": { "at": [0, 3], "size": [8, 1] },
      "portrait":  { "at": [0, 4], "size": [4, 1] } }
  ]
}
```

A widget that picks from a Tunables `Selectable` or runs a Tunables `Command` takes the **base
path** of that object as its `topic`, not a leaf. For example:

<!-- fragment -->
```json
{ "type": "button_group", "topic": "/Tunables/Pass Selectable", "label": "Pass",
  "landscape": { "at": [0, 0], "size": [8, 2] },
  "portrait":  { "at": [0, 0], "size": [4, 2] } }
```

Format a reading with `decimals` (digits after the point) and `unit` (text after the value, with its
own leading space if you want one, such as `" rpm"`). A unit over 7 bytes is an error, not cut
short.

## Other topics your robot can write

These are plain NT4 topics (strings, except the last). Keep each publisher in a field and publish
again whenever the robot program starts, because the board does not remember them.

- `/Canary/AccentColor` sets the theme's accent color, for example `#ff6600`. See [Accent
  color](nt4-api.md#accent-color).
- `/Canary/RenderOrientation` pins the screen to `landscape`, `portrait`, `landscape-flipped` or
  `portrait-flipped`. The default, `dynamic`, follows the board's motion sensor. See [Render
  orientation](nt4-api.md#render-orientation).
- `/Canary/ActivePage` picks the page on screen. See [Setting the active
  page](nt4-api.md#setting-the-active-page).
- `/Canary/ExcludedPages` (string array) removes the built-in pages your team does not use. See
  [Excluding built-in pages](nt4-api.md#excluding-built-in-pages).

```java
private final StringPublisher accent = NetworkTableInstance.getDefault()
    .getStringTopic("/Canary/AccentColor").publish();

public Robot() {
  accent.set("#ff6600");
}
```

To remove a page while the robot program runs, set its publisher to the empty string `""`.

## More than one board

A board beside each mechanism can show that mechanism's own page. Publish every page as usual (each
board loads all of them), then tell each board which one to show. A board's own topic overrides the
common one. Keep the [Device IDs](nt4-api.md#device-id) as constants, so replacing a board is a
one-line change. With several boards, read each one's status under `/Canary/Devices/<id>/Status/`.

**Java**

<!-- fragment -->
```java
private static final String INTAKE_CANARY = "3FA9C2";

private final StringPublisher intakeScreen = NetworkTableInstance.getDefault()
    .getStringTopic("/Canary/Devices/" + INTAKE_CANARY + "/ActivePage").publish();

// in the Robot constructor, after publishing the "Intake" page:
intakeScreen.set("Intake");
```

**Python (RobotPy)**

<!-- fragment -->
```python
INTAKE_CANARY = "3FA9C2"

# in __init__, after publishing the "Intake" page:
topic = f"/Canary/Devices/{INTAKE_CANARY}/ActivePage"
self.intake_screen = ntcore.NetworkTableInstance.get_default().get_string_topic(topic).publish()
self.intake_screen.set("Intake")
```

To give one board a page the others do not load, publish it to
`/Canary/Devices/<id>/Pages/<key>`. The rules are in [More than one
Canary](nt4-api.md#more-than-one-canary).

## Editor help

`docs/nt4-pages.schema.json` is a JSON Schema for the page format. An editor that reads it gives you
completion and underlines mistakes as you type.

Do not add a `"$schema"` member to the page itself. The board's parser rejects every key it does not
know, `$schema` included, and reports `unknown key`. Tell the editor about the schema by file name
instead. In Visual Studio Code, copy the schema into your robot project, for example to
`.vscode/nt4-pages.schema.json`, and add this to the project's `.vscode/settings.json`:

<!-- fragment -->
```json
{
  "json.schemas": [
    {
      "fileMatch": ["**/deploy/pages/*.json"],
      "url": "./.vscode/nt4-pages.schema.json"
    }
  ]
}
```

Instead of copying the file, point the editor at the published schema:
`https://canary.jon-smith.dev/docs/nt4-pages.schema.json`. In Visual Studio Code, set that
address as the mapping's `"url"` in place of the local path (still in settings, never in the
page).

The schema cannot check everything. The board and `publish-page.py --check` also enforce that cells
fit inside their grid, that widgets do not overlap, and that `min` is below `max`.

## Examples

[`examples/pages/`](../examples/pages/README.md) holds complete pages to publish or copy as a
starting point. They cover most widget kinds, but not `string`, `match_time`, `color_view`,
`toggle_switch`, `number_slider` or `canivore`. The page builder can load each of them.

## Next

- [nt4-api.md](nt4-api.md): every field, limit and topic.
- [developing.md](developing.md): set up the repository so `publish-page.py` runs.
