# Contributing

How to report a problem, suggest a feature, or send your first pull request to Canary.

Canary is firmware for a small touch-screen Board that shows robot values for FIRST Robotics
teams (capitalized terms such as Board are defined in [CONTEXT.md](CONTEXT.md); see the end of
this page). Bug reports, fixes, new pages, new widgets and better docs are all welcome, and so are
first-time contributors. Be kind, assume good intent, and help new people learn.

By contributing, you agree that your contribution is licensed under the project's license, the
[GNU General Public License, version 3](LICENSE).

## Open an issue

Every issue starts from a form on the
[new issue page](https://github.com/j0n5m1th/canary/issues/new/choose). Pick the one that fits:

| Form | Use it to |
| --- | --- |
| **Question** | Ask how to do something. Say what you are trying to do and what you have tried. |
| **Bug report** | Report something that does not work as the docs describe. It asks for the firmware version (the last line of the System menu), what the Board is plugged into, what happened, and the steps to repeat it. |
| **Feature request** | Suggest something new. Planned work is in [ROADMAP.md](ROADMAP.md). |

A photo of the screen helps a bug report. A release build keeps no log; a development build can
stream one over the network ([docs/internals/debug-log.md](docs/internals/debug-log.md)).

Found a security problem? Report it privately as [SECURITY.md](SECURITY.md) describes, never in a
public issue.

Looking for something to work on? Issues labelled
[`good first issue`](https://github.com/j0n5m1th/canary/labels/good%20first%20issue) are meant for
a first contribution.

## Send a pull request

You do not need a Board for most changes: the host tests and the golden images run on your
computer and check how every page looks.

If you use Claude Code, opening this repository offers to install the
[`frc-toolkit` plugin](https://github.com/j0n5m1th/frc-agent-toolkit) (NetworkTables and Systemcore
tools). Accepting is optional: nothing in the build or the tests needs it.

1. Fork the repository and create a branch for your change.
2. Set up only what your change needs. A docs-only or Python-script-only change needs Git and
   Python, not the firmware toolchain, and Docker can stand in for the whole toolchain: see
   [Smallest setup for your change](docs/developing.md#smallest-setup-for-your-change). For the
   full setup, follow [docs/developing.md](docs/developing.md#set-up) (Windows, macOS or Linux);
   `python scripts/setup-dev.py --doctor` tells you what is still missing.
3. Make your change. [docs/architecture.md](docs/architecture.md) explains how the firmware fits
   together, and [docs/internals/gotchas.md](docs/internals/gotchas.md) lists the easy mistakes.
   The two most common changes have recipes:
   [add a page](docs/developing.md#add-a-page) and
   [add a widget kind](docs/developing.md#add-a-widget-kind).
4. Work through the
   [pull-request checklist](docs/developing.md#before-you-open-a-pull-request). The pull request
   form repeats it as boxes to tick.
5. Open the pull request. CI runs the same checks on Linux
   ([what CI runs](docs/internals/testing.md#ci)), for a pull request from a fork too.

Keep each pull request small and easy to review:

- One change per pull request. Do not mix a fix with unrelated cleanup.
- Write a short commit subject in the imperative mood ("Fix the radio band choice"), and use the
  body to say why.
- Say what you tested. If the change touches USB, the display, touch, flash writes or timing, say
  what you checked on a real Board, or that you did not; a maintainer will do the bench check.
- Do not add a setting the Board stores. The Board keeps no settings: a new option is a new NT4
  topic that the Robot program writes ([ADR 0003](docs/adr/0003-the-board-is-stateless.md)).
- Update the docs in the same pull request. Follow
  [Writing a doc](docs/README.md#writing-a-doc) and run `python scripts/check-docs.py`.

Words such as Board, Page, Widget kind and Robot program have exact meanings here; they are
defined in [CONTEXT.md](CONTEXT.md).
