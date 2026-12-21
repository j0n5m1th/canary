#!/usr/bin/env python3
"""Remove the usb0/usb1 hot-plug fix installed by systemcore_hotplug_fix_apply.py.

That script only ever writes one file on the Systemcore, so rollback is just
deleting it and reloading udev rules. Safe to re-run even if already rolled
back (rm -f is a no-op if the file is already gone).

Connection settings (host, user, password, host key) are shared by all
scripts/systemcore/*.py tools; see scripts/systemcore/systemcore_conn.py and .env.example.
Requires paramiko:

    pip install paramiko
"""

import argparse
import sys

from systemcore_conn import add_connection_args, connect

RULE_PATH = "/etc/udev/rules.d/99-usb-gadget-hotplug-fix.rules"


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_connection_args(parser)
    return parser.parse_args()


def run(client, command):
    """Run a command over SSH, returning stdout. Raises SystemExit on nonzero exit."""
    stdin, stdout, stderr = client.exec_command(command)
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
        print(f"Removing {RULE_PATH} ...")
        run(client, f"sudo rm -f {RULE_PATH}")

        print("Reloading udev rules...")
        run(client, "sudo udevadm control --reload-rules")

        print("Verifying...")
        result = run(client, f"test -f {RULE_PATH} && echo PRESENT || echo ABSENT")
        if "PRESENT" in result:
            raise SystemExit(f"Rollback failed: {RULE_PATH} still exists.")
    finally:
        client.close()

    print("Fix rolled back.")


if __name__ == "__main__":
    sys.exit(main())
