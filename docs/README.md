# Documentation map

Start from who you are. Every page under `docs/` is listed here; `scripts/check-docs.py` fails if one
is missing. The project's website, <https://canary.jon-smith.dev>, holds the web flasher, the page
builder and a copy of the guides.

## Start here

New to Canary? Do these in order.

1. **Flash the board:** [flashing.md](flashing.md), or the [web flasher](https://canary.jon-smith.dev/flash/).
2. **Connect it and learn the screen:** [user-guide.md](user-guide.md).
3. **Make a page for your robot:** [custom-pages.md](custom-pages.md), with the
   [page builder](https://canary.jon-smith.dev/builder/) to design it.

## I use a Canary board

| Page | Read it to |
| --- | --- |
| [flashing.md](flashing.md) | Put firmware on a board or update it, and know it worked |
| [user-guide.md](user-guide.md) | Learn the screen, gestures, pages and System menu, and fix common problems |
| [custom-pages.md](custom-pages.md) | Take a custom page from a design to showing on a robot, with Java, C++ and Python recipes |
| [nt4-api.md](nt4-api.md) | Look up topics, widget fields and limits (wire reference) |
| [nt4-pages.schema.json](nt4-pages.schema.json) | Validate a page document (generated; do not edit) |

## I change the firmware

New here? [../CONTRIBUTING.md](../CONTRIBUTING.md) walks you from a clone to your first pull request.

| Page | Read it to |
| --- | --- |
| [developing.md](developing.md) | Set up, build, test, flash, and add a page, widget or board |
| [architecture.md](architecture.md) | See how the firmware is put together, with a map of `src/` |
| [internals/gotchas.md](internals/gotchas.md) | Avoid the traps that have cost people time |
| [internals/testing.md](internals/testing.md) | Know which test covers what, and how to run it |
| [internals/behavior.md](internals/behavior.md) | Find the numbered behaviors that tests cite (detail in [behavior-detail.md](internals/behavior-detail.md)) |
| [internals/scripts-reference.md](internals/scripts-reference.md) | Look up a script's options |
| [internals/memory.md](internals/memory.md) | Measure and save SRAM |
| [internals/pages.md](internals/pages.md), [widgets.md](internals/widgets.md), [drivers.md](internals/drivers.md), [debug-log.md](internals/debug-log.md), [saved-logs.md](internals/saved-logs.md), [what-gets-polled.md](internals/what-gets-polled.md), [adding-a-board.md](internals/adding-a-board.md) | Go deep on one subsystem |
| [internals/style-guide.md](internals/style-guide.md), [gesture-tuning.md](internals/gesture-tuning.md) | Keep the look and the gesture feel consistent |
| [adr/](adr/README.md) | See decisions a design review should not re-propose |

## I ship a release

| Page | Read it to |
| --- | --- |
| [releasing.md](releasing.md) | Cut, verify, host, roll back and hot-fix a release |

Words are defined in [../CONTEXT.md](../CONTEXT.md).

## Writing a doc

Every doc follows the same pattern so readers can skim it and checks can enforce it.

1. **Title, then one sentence** saying what the page is for and who reads it. No front matter.
2. **One kind per page.** A guide teaches a task. A reference lists facts for lookup. An internals
   page explains a subsystem. An ADR records one decision. Do not mix them.
3. **One home per fact.** State a rule once and link to it from everywhere else. A copy goes stale.
4. **Say what is true now.** Put dated stories in `CHANGELOG.md` or git history, not in prose.
5. **Do not copy numbers the code can print.** Write the command that prints headroom, limits or test
   counts, or link the generated section. Hand-copied numbers rot.
6. **Plain words.** Use the terms in `CONTEXT.md` exactly. Short sentences. Commands go in code
   blocks, one per block.
7. **Wrap prose at 100 columns.** Tables, links and code blocks may run longer.
8. **Link by relative path** to files that exist. Add a new page to the right table above.

Run `python scripts/check-docs.py` before committing. It checks the rules a program can check.
