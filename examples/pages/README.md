# Example pages

Complete custom pages to publish as they are or copy as a starting point. Each `.json` file here
is one page, and its file name without `.json` is the page's key. How to get a page onto a robot
is in [docs/custom-pages.md](../../docs/custom-pages.md); every field is specified in
[docs/nt4-api.md](../../docs/nt4-api.md). The
[page builder](https://canary.jon-smith.dev/builder/) opens any of them from its "Load an example"
list.

| File | What it shows |
| --- | --- |
| `BoardData.json` | Systemcore presets, which need no topic of yours. |
| `ButtonGroups.json`, `Selectables.json` | Tunables Selectables, as `button_group` and `selectable`. |
| `DriveTelemetry.json` | A drivetrain page: pose, battery, numbers and a command button. |
| `FormatDemo.json` | Number formatting with `decimals` and `unit`, and a boolean with `invert`. |
| `MechanismGauges.json` | A page of radial gauges. |
| `CanDemo.json`, `CanSquare.json`, `CanTall.json`, `CanWide.json` | `can_status` at several sizes: the full readout and the strip of health lights. |

Every example has `"order": 0`. Two visible pages cannot share an `order`, so give each page its
own number before you publish more than one at a time.

## Try one

Check a page without a board or a network:

```
python scripts/publish-page.py --check examples/pages/FormatDemo.json
```

Publish it to a board that is connected to an NT4 server (the robot, or a simulator on this
computer at `127.0.0.1`), and switch the board to it:

```
python scripts/publish-page.py --host <ip of the NT4 server> --activate examples/pages/FormatDemo.json
```

The page stays only while the script runs. The topics in the examples are placeholders, so most
widgets show `--` until something publishes a value on that topic. Change the topics to match your
robot.

## Keep the files here

Other parts of the repository read these files by path, so do not move or rename them:

- The page builder's "Load an example" list is built from every `.json` file here.
- The page builder's browser tests and `tests/scripts/test_publish_page.py` open `CanDemo.json`.
