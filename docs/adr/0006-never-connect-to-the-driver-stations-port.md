# Never poll or probe TCP port 1740 on the Systemcore

The Systemcore's Driver Station daemon accepts one connection on TCP port 1740 and replaces it with every new one, so a Board that connects there makes the real Driver Station drop its link. The firmware therefore never polls or probes that port. Alerts come from the Hub (`/Netcomm/Alerts/` topics, `alerts_hub`), "is a Systemcore there?" is answered by the Hub connection, and the only connection to 1740 is the System menu's confirmed restart or reboot, which is refused while the control word says a Driver Station is attached.

The trade-off is that the Board has no cheap way to ask the Driver Station anything. `docs/internals/gotchas.md` has the verification (`journalctl -u mrccomm` must show no new connection from the Board) that any change near this must repeat with a real Driver Station attached.

The Robot-contact lock module ([ADR 0007](0007-the-robot-contact-lock-is-a-safety-rule.md), `src/robot_contact/`) answers "may use port 1740" once (`robot_contact::may_use_port_1740()`, built on `driver_station_attached()`), so the menu's dimmed rows and the control client's refusal cannot disagree.
