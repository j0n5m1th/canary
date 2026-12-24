# Architecture decision records

Decisions a design review should not re-propose: hard to reverse, surprising without context, and the
result of a real trade-off. The words they use are defined in [CONTEXT.md](../../CONTEXT.md). Each
record says why, and some say what was rejected. Where the origin of a decision was not written down
the record says so. Everything below is accepted unless the note says otherwise.

| ADR | Decision | Note |
| --- | --- | --- |
| [0001](0001-generation-checks-stay-per-widget.md) | Generation checks stay per widget | A rejected refactor |
| [0002](0002-tcp-open-sequence-stays-per-client.md) | The TCP open sequence stays per client | A rejected refactor |
| [0003](0003-the-board-is-stateless.md) | The Board is stateless | One exception: the Log store |
| [0004](0004-custom-pages-are-strict-json-from-the-robot-program.md) | The Robot program owns customization, as strict JSON pages | Open to revisiting; a "revisit if" line |
| [0005](0005-one-board-per-build-behind-one-interface.md) | One Board per build, behind one interface, under `src/boards/` | LCD147 is a Reference board |
| [0006](0006-never-connect-to-the-driver-stations-port.md) | Never poll or probe TCP port 1740 on the Systemcore | |
| [0007](0007-the-robot-contact-lock-is-a-safety-rule.md) | The Robot-contact lock is a safety rule | |
| [0008](0008-only-one-page-is-alive-at-a-time.md) | Only one page is alive at a time | |
| [0009](0009-the-src-root-is-a-shared-kernel.md) | The `src/` root is a shared kernel, not a package | |
| [0010](0010-the-board-is-a-usb-ethernet-adapter.md) | The Board is a USB Ethernet adapter | |
| [0011](0011-one-cooperative-loop-no-rtos.md) | One cooperative main loop on core0, no RTOS | Accepted by default, never weighed against an RTOS |
| [0012](0012-camera-video-is-mjpeg-decoded-on-core1.md) | Camera video is MJPEG, decoded on core1 straight to the panel | Open to WebRTC if the chip allows |
| [0013](0013-the-page-builder-runs-the-firmware-as-webassembly.md) | The page builder runs the firmware's own code as WebAssembly | |
| [0014](0014-release-images-are-silent.md) | Release images are silent | Original reasoning not recorded |
| [0015](0015-pages-are-a-small-grid-of-widgets.md) | Pages are a small grid of widgets with a fixed cap | Origin of the numbers not recorded |
| [0016](0016-hub-data-is-demand-driven.md) | Hub data is demand-driven, one topic at a time | |
| [0017](0017-one-websocket-session-under-both-nt4-clients.md) | One WebSocket session under both NT4 clients | Accepted and built (`src/ws_session/`) |
| [0018](0018-systemcore-readings-belong-to-one-session.md) | Systemcore readings belong to one Systemcore session | Recorded after the bug it fixed |
| [0019](0019-providers-claim-wanted-not-the-getters.md) | Providers claim Wanted, not the Hub's getters | |
| [0020](0020-several-boards-on-one-robot.md) | Several Boards on one robot are told apart by a Device ID | Nothing is stored |
| [0021](0021-the-systemcore-package-opens-the-firewall.md) | The Systemcore package opens the firewall to the robot network | A stopgap until the OS does it (SystemcoreTesting issue 399) |

To add one, copy the style of the others (a title, a paragraph or three), use the next number, and add a
row here. `tests/scripts/test_adr_index.py` fails if a record is missing from this table.
