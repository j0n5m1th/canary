# The Systemcore package opens the firewall to the robot network

A stopgap, to be removed once the Systemcore OS does this itself
([SystemcoreTesting issue 399](https://github.com/wpilibsuite/SystemcoreTesting/issues/399)).

The stock `FORWARD` policy is `DROP`, so nothing on a Systemcore's USB ports or WiFi can reach the
robot network, including a Board that wants the radio's status. The Systemcore package installs a
unit, `canary-radio-forward`, that forwards and masquerades from those interfaces to `eth0` on every
boot, so a team that installs the package has nothing else to set up. The rules are the ones the
issue requests plus `ethadapt+`, the name the image gives a renamed USB adapter; they are in
`ipk/overlay/usr/local/bin/canary/radio-forward.sh`, in chains of the package's own.

The cost is breadth: any device on USB or WiFi reaches all of the robot network, not only the radio
([SECURITY.md](../../SECURITY.md)), and a package about web pages now changes the firewall.

## Considered options

- **Only the radio's port 80**, as `scripts/systemcore/systemcore_radio_forward_apply.py` does:
  narrower, but the issue's aim is also a laptop or coprocessor reaching the rest of the robot
  network, and the radio's address would have to be derived on the Systemcore.
- **Only that script**: needs a development computer and an SSH login for every Systemcore.
- **Rules tied to `canary.service`**: every restart of the web server would drop them.

## Removing it

When the OS covers `ethadapt+` too, not only the `usb+` and `wlan0` the issue names:

1. Delete `radio-forward.sh` and `canary-radio-forward.service` from `ipk/overlay/`, their lines in
   `ipk/control/` and `scripts/build-ipk.py`, their tests in `tests/scripts/test_build_ipk.py`, and
   what the docs say about them.
2. Nothing extra is needed for robots that upgrade: opkg on the image runs the old package's `prerm`,
   which stops the unit and so removes the rules.
3. Mark this record superseded.

The Radio page showing `No` and `--` without a reading is not part of this and stays.
