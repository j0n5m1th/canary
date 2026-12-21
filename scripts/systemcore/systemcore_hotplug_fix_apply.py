#!/usr/bin/env python3
"""Install the usb0/usb1 hot-plug fix on a Systemcore over SSH.

Root cause: limelight_gadget.service assigns usb0/usb1 their static IPs via
a plain `ifconfig usbN up <ip> ...` call, matched by interface name, exactly
once during boot. It has no awareness of which device holds that name, and
nothing re-runs it later. If usb0/usb1 disappear and reappear for any reason
after boot -- a USB-Ethernet device hot-plugged into an already-running
Systemcore, or any later USB disconnect/reconnect -- the kernel re-registers
the interface cleanly, but the static IP is never reapplied, leaving it
addressless until the next full reboot. This affects any USB-Ethernet-class
device that ends up on usb0/usb1, not a specific device or vendor.

This script adds a udev rule that re-runs that same `ifconfig` command every
time usb0/usb1 register, not just the first time. See
systemcore_hotplug_fix_rollback.py to undo this.

Only ever writes/overwrites one file on the Systemcore -- safe to re-run.

Connection settings (host, user, password, host key) are shared by all
scripts/systemcore/*.py tools; see scripts/systemcore/systemcore_conn.py and .env.example.
Requires paramiko:

    pip install paramiko
"""

import argparse
import sys

from systemcore_conn import add_connection_args, connect

RULE_PATH = "/etc/udev/rules.d/99-usb-gadget-hotplug-fix.rules"
RULE_CONTENT = (
    "# Reapplies the static IP that limelight_gadget.service only sets once at\n"
    "# boot, whenever usb0/usb1 (re)appear later (hot-plug, USB reconnect, etc).\n"
    "# Installed by systemcore_hotplug_fix_apply.py; see systemcore_hotplug_fix_rollback.py to remove.\n"
    'SUBSYSTEM=="net", ACTION=="add", KERNEL=="usb0", RUN+="/usr/sbin/ifconfig usb0 up 172.27.0.1 netmask 255.255.255.0"\n'
    'SUBSYSTEM=="net", ACTION=="add", KERNEL=="usb1", RUN+="/usr/sbin/ifconfig usb1 up 172.26.0.1 netmask 255.255.255.0"\n'
)


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_connection_args(parser)
    return parser.parse_args()


def run(client, command, stdin_text=None):
    """Run a command over SSH, returning stdout. Raises SystemExit on nonzero exit."""
    stdin, stdout, stderr = client.exec_command(command)
    if stdin_text is not None:
        stdin.write(stdin_text)
    stdin.close()
    exit_status = stdout.channel.recv_exit_status()
    out = stdout.read().decode("utf-8", errors="replace")
    err = stderr.read().decode("utf-8", errors="replace")
    if exit_status != 0:
        raise SystemExit(f"remote command failed (exit {exit_status}): {command}\n{out}{err}")
    return out


def main():
    args = parse_args()

    print(f"Connecting to {args.user}@{args.host} ...")
    client = connect(args)
    try:
        print(f"Installing {RULE_PATH} ...")
        run(client, f"sudo tee {RULE_PATH} > /dev/null", stdin_text=RULE_CONTENT)

        print("Reloading udev rules...")
        run(client, "sudo udevadm control --reload-rules")

        print("Verifying...")
        installed = run(client, f"cat {RULE_PATH}")
        if RULE_CONTENT.splitlines()[0] not in installed:
            raise SystemExit(f"Verification failed: unexpected content in {RULE_PATH}:\n{installed}")
        print(installed.strip())
    finally:
        client.close()

    print("Fix applied.")


if __name__ == "__main__":
    sys.exit(main())
