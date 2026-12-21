#!/usr/bin/env python3
"""Undo the USB/WiFi -> FRC radio firewall fix installed by
systemcore_radio_forward_apply.py.

Removes the dedicated chain (and its jump rule from FORWARD), the MASQUERADE
rule, the on-boot helper script, and the systemd unit -- returning the
Systemcore's firewall to its stock state (FORWARD policy DROP, no rule between
the USB subnets and eth0). The ruleset is left exactly as it was before the fix
applied, because the fix never modified any pre-existing rule.

Safe to re-run even if already rolled back: every removal is guarded so a
missing chain/rule/file is a no-op rather than an error.

Connection settings (host, user, password, host key) are shared by all
scripts/systemcore/*.py tools; see scripts/systemcore/systemcore_conn.py and .env.example.
Requires paramiko:

    pip install paramiko
"""

import argparse
import sys

from systemcore_conn import add_connection_args, connect

CHAIN = "ROBOT-SEGMENT-FWD"
# Must match systemcore_radio_forward_apply.py: the image ships both `iptables`
# and `iptables-legacy`, and rollback has to delete from the same backend the
# fix was installed into.
IPT_SELECT = "IPT=iptables; command -v iptables-legacy >/dev/null 2>&1 && IPT=iptables-legacy;"
HELPER_PATH = "/usr/local/bin/robot-segment-forward.sh"
SERVICE_PATH = "/etc/systemd/system/robot-segment-forward.service"
SERVICE_UNIT = SERVICE_PATH.rsplit("/", 1)[-1]


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_connection_args(parser)
    return parser.parse_args()


def run(client, command, stdin_text=None, check=True):
    """Run a command over SSH, returning (rc, stdout, stderr). Raises SystemExit on
    nonzero exit unless check=False."""
    stdin, stdout, stderr = client.exec_command(command)
    if stdin_text is not None:
        stdin.write(stdin_text)
    stdin.close()
    exit_status = stdout.channel.recv_exit_status()
    out = stdout.read().decode("utf-8", errors="replace")
    err = stderr.read().decode("utf-8", errors="replace")
    if check and exit_status != 0:
        raise SystemExit(f"remote command failed (exit {exit_status}): {command}\n{out}{err}")
    return exit_status, out, err


def main():
    args = parse_args()

    print(f"Connecting to {args.user}@{args.host} ...")
    client = connect(args)
    try:
        print(f"Disabling and removing {SERVICE_UNIT} ...")
        # Best-effort: each guarded so a missing unit is a no-op.
        run(client, f"sudo systemctl disable {SERVICE_UNIT} 2>/dev/null; true", check=False)
        run(client, f"sudo systemctl stop {SERVICE_UNIT} 2>/dev/null; true", check=False)
        run(client, f"sudo rm -f {SERVICE_PATH}")
        run(client, "sudo systemctl daemon-reload")

        print(f"Removing {HELPER_PATH} ...")
        run(client, f"sudo rm -f {HELPER_PATH}")

        print(f"Removing firewall rules (chain {CHAIN}, its FORWARD jump, and the MASQUERADE) ...")
        # Written to a temp script and run as root so the backend selection and the
        # delete loop share one shell (a piped `while` would lose the $IPT variable).
        rules_sh = f"""#!/bin/sh
{IPT_SELECT}
$IPT -D FORWARD -i usb+ -o eth0 -j {CHAIN} 2>/dev/null
$IPT -D FORWARD -i eth0 -o usb+ -j {CHAIN} 2>/dev/null
$IPT -D FORWARD -i wlan0 -o eth0 -j {CHAIN} 2>/dev/null
$IPT -D FORWARD -i eth0 -o wlan0 -j {CHAIN} 2>/dev/null
# The MASQUERADE rule carries a "-d <radio-ip>" we don't recompute here, so delete
# it by exact spec: `iptables -S` prints each rule as an `-A ...` line replayable
# verbatim as a delete. Ours is the only POSTROUTING MASQUERADE with `--dport 80`
# (Docker's docker0 one has no port match), so this cannot touch Docker's rule.
$IPT -t nat -S POSTROUTING | grep -- '--dport 80' | sed 's/^-A/-D/' > /tmp/rsf_masq_del.txt
while read -r r; do $IPT -t nat $r; done < /tmp/rsf_masq_del.txt
rm -f /tmp/rsf_masq_del.txt
$IPT -F {CHAIN} 2>/dev/null
$IPT -X {CHAIN} 2>/dev/null
exit 0
"""
        run(client, "sudo tee /tmp/rsf_rollback.sh > /dev/null", stdin_text=rules_sh, check=False)
        run(client, "sudo sh /tmp/rsf_rollback.sh; sudo rm -f /tmp/rsf_rollback.sh", check=False)

        print("Verifying FORWARD is back to stock (no forwarding chain, no usb->eth0 jump) ...")
        _, out, _ = run(client, f"{IPT_SELECT} sudo $IPT -L FORWARD -n -v")
        print(out.rstrip())
        if CHAIN in out or "usb" in out or "wlan0" in out:
            raise SystemExit(f"Rollback incomplete: {CHAIN} or a usb/wlan0 jump still present in FORWARD.")

        _, out, _ = run(client, f"{IPT_SELECT} sudo $IPT -t nat -L POSTROUTING -n -v")
        print(out.rstrip())
    finally:
        client.close()

    print("\nFix rolled back. The Systemcore firewall is back to its stock DROP state.")


if __name__ == "__main__":
    sys.exit(main())
