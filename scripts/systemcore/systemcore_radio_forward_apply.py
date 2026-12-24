#!/usr/bin/env python3
"""Open the Systemcore firewall just enough for a USB- or WiFi-attached device
to reach the FRC radio's own HTTP status endpoint.

Background: the radio (a VH-109,
`http://10.TE.AM.1/status`, plain JSON, no auth) lives on the wired field/robot
segment, reachable from the Systemcore's `eth0`. A device plugged into the
Systemcore over USB (or joined to its WiFi AP) lands on its own isolated
subnet (a Canary board's own /29, on an adapter the image names `ethadaptN`). The kernel has `ip_forward=1`, but the
`iptables` `FORWARD` chain policy is `DROP` with no accept rule between those
subnets and `eth0`, so a packet toward the radio is dropped before routing
matters. That is the *only* thing standing in the way here: a USB-attached
Canary board already speaks HTTP fine (the MJPEG camera client proves it),
and this isn't specific to Canary (any USB peripheral, or a laptop on the WiFi AP,
hits the same rule).

This script installs the narrowest rule that closes that gap, matching the
radio's own address and port 80 only:

  * New packets from a USB network adapter (`ethadaptN`, or `usbN` when the image did
    not rename it) or the Systemcore's own WiFi AP (`wlan0`) toward <radio-ip> tcp/80 are accepted
    on FORWARD.
  * Return traffic for those connections (ESTABLISHED,RELATED) is accepted.
  * Those connections are MASQUERADEd on `eth0`, so the radio's reply (whose
    next hop is the field gateway, not the board's isolated subnet) comes back
    to the Systemcore and is un-NATed by conntrack. Without this the request
    would go out and the reply would never return.

Everything lives in one dedicated chain (`ROBOT-SEGMENT-FWD`) reached by one
jump rule, so rollback is a single clean removal and nothing else in the
ruleset (Docker's chains, etc.) is touched.

The image has no iptables persistence (nothing restores rules at boot), so the
rules are also installed as a small `systemd` oneshot unit -- the same
`Restart`/oneshot pattern the platform already uses for its `limelight_*.service`
units -- to survive a reboot. Re-running this script is safe (idempotent).

See systemcore_radio_forward_rollback.py to undo all of this.

Connection settings (host, user, password, host key) are shared by all
scripts/systemcore/*.py tools; see scripts/systemcore/systemcore_conn.py and .env.example.
Requires paramiko:

    pip install paramiko
"""

import argparse
import ipaddress
import re
import sys

from systemcore_conn import DEVICE_INTERFACES, add_connection_args, connect

CHAIN = "ROBOT-SEGMENT-FWD"
# The image ships both `iptables` and `iptables-legacy`; on the current image
# `iptables` already *is* legacy (Docker's chains appear in the legacy table),
# but prefer the explicit name so apply and rollback always talk to the same
# backend the platform's own rules live in, on any image.
IPT_SELECT = "IPT=iptables; command -v iptables-legacy >/dev/null 2>&1 && IPT=iptables-legacy;"
HELPER_PATH = "/usr/local/bin/robot-segment-forward.sh"
SERVICE_PATH = "/etc/systemd/system/robot-segment-forward.service"


def ipv4_address(text):
    """argparse type: a strict dotted-quad IPv4 address, returned in canonical form.
    The value is interpolated into a root shell script and a remote `python3 -c`,
    so anything else (shell metacharacters, hostnames, IPv6) is refused up front."""
    try:
        return str(ipaddress.IPv4Address(text))
    except ValueError:
        raise argparse.ArgumentTypeError(f"not a valid IPv4 address: {text!r}") from None


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_connection_args(parser)
    parser.add_argument(
        "--radio-ip",
        type=ipv4_address,
        default=None,
        help="Radio address to open (default: derived from the Systemcore's own eth0 address, "
        "i.e. 10.TE.AM.2 -> 10.TE.AM.1, the same TE.AM self-addressing the radio bridge uses).",
    )
    parser.add_argument(
        "--no-e2e-test",
        action="store_true",
        help="Skip the end-to-end forwarding test (a throwaway network namespace standing in "
        "for a USB-attached board). Runs by default; it is read-only and self-cleaning.",
    )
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


# The on-boot helper. Re-applies the rules idempotently; used both by the
# systemd unit and run directly here to apply the fix immediately.
HELPER_CONTENT = """#!/bin/sh
# Re-applies the USB/WiFi -> FRC radio forwarding rules on boot.
# Installed by systemcore_radio_forward_apply.py; see systemcore_radio_forward_rollback.py to remove.
RADIO_IP="{radio_ip}"
IPT=iptables
command -v iptables-legacy >/dev/null 2>&1 && IPT=iptables-legacy

# Dedicated chain, recreated fresh each run (idempotent).
$IPT -N {chain} 2>/dev/null
$IPT -F {chain}
$IPT -A {chain} -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT
$IPT -A {chain} -p tcp -d "$RADIO_IP" --dport 80 -m conntrack --ctstate NEW -j ACCEPT

# Jump into it from FORWARD in both directions, for every kind of interface a device
# can be on: a USB adapter (ethadapt+ once the image has renamed it, usb+ if not) or
# the WiFi AP (wlan0).
#  - outbound: toward eth0 (the NEW rule above decides what may start; anything
#    else falls through to DROP).
#  - inbound:  from eth0 back, so the reply packets of accepted connections reach the
#    ESTABLISHED,RELATED rule. Without this jump the replies never enter the chain
#    and the FORWARD policy DROP kills them -- the request goes out and nothing ever
#    comes back. Inbound NEW packets fall through the chain and are still dropped.
for DEV in {interfaces}; do
    $IPT -C FORWARD -i "$DEV" -o eth0 -j {chain} 2>/dev/null || \\
        $IPT -I FORWARD -i "$DEV" -o eth0 -j {chain}
    $IPT -C FORWARD -i eth0 -o "$DEV" -j {chain} 2>/dev/null || \\
        $IPT -I FORWARD -i eth0 -o "$DEV" -j {chain}
done

# Masquerade the board's requests on eth0 so the radio's reply returns to us.
$IPT -t nat -C POSTROUTING -o eth0 -d "$RADIO_IP" -p tcp --dport 80 -j MASQUERADE 2>/dev/null || \\
    $IPT -t nat -A POSTROUTING -o eth0 -d "$RADIO_IP" -p tcp --dport 80 -j MASQUERADE

# ip_forward is already 1 on this image; set it anyway so the fix is self-contained.
echo 1 > /proc/sys/net/ipv4/ip_forward
"""

SERVICE_CONTENT = """[Unit]
Description=Allow USB/WiFi-attached devices to reach the FRC radio (port 80)
After=network-online.target docker.service
Wants=network-online.target

[Service]
Type=oneshot
RemainAfterExit=yes
ExecStart=/bin/sh {helper}

[Install]
WantedBy=default.target
"""


def derive_radio_ip(client):
    """Read the Systemcore's own eth0 IPv4 (10.TE.AM.2) and return 10.TE.AM.1."""
    _, out, _ = run(client, "ip -4 -o addr show dev eth0")
    for line in out.splitlines():
        parts = line.split()
        for i, tok in enumerate(parts):
            if tok == "inet" and i + 1 < len(parts):
                addr = parts[i + 1].split("/")[0]
                octets = addr.split(".")
                if len(octets) == 4 and octets[0] == "10":
                    try:
                        return str(ipaddress.IPv4Address(f"10.{octets[1]}.{octets[2]}.1"))
                    except ValueError:
                        continue
    raise SystemExit("Could not derive the radio address from eth0; pass --radio-ip explicitly.")


def main():
    args = parse_args()

    print(f"Connecting to {args.user}@{args.host} ...")
    client = connect(args)
    try:
        radio_ip = args.radio_ip or derive_radio_ip(client)
        print(f"Radio address to open: {radio_ip}:80")

        # Sanity: the Systemcore itself must be able to reach the radio, or the
        # problem is not the firewall and this fix cannot help.
        rc, out, err = run(
            client,
            f'python3 -c "import urllib.request; '
            f"print(urllib.request.urlopen('http://{radio_ip}/status', timeout=5).status)\"",
            check=False,
        )
        if rc != 0:
            raise SystemExit(
                f"The Systemcore itself cannot reach http://{radio_ip}/status -- this is not a "
                f"forwarding problem (radio down / wrong address?). Aborting.\n{out}{err}"
            )
        print(f"Systemcore can reach the radio directly (HTTP {out.strip()}).")

        print(f"Installing {HELPER_PATH} ...")
        run(
            client,
            f"sudo tee {HELPER_PATH} > /dev/null",
            stdin_text=HELPER_CONTENT.format(radio_ip=radio_ip, chain=CHAIN, interfaces=" ".join(DEVICE_INTERFACES)),
        )
        run(client, f"sudo chmod 0755 {HELPER_PATH}")

        print(f"Installing {SERVICE_PATH} ...")
        run(client, f"sudo tee {SERVICE_PATH} > /dev/null", stdin_text=SERVICE_CONTENT.format(helper=HELPER_PATH))
        run(client, "sudo systemctl daemon-reload")
        run(client, f"sudo systemctl enable {SERVICE_PATH.rsplit('/', 1)[-1]}")

        print("Applying the rules now ...")
        run(client, f"sudo /bin/sh {HELPER_PATH}")

        print("\nActive FORWARD rules:")
        _, out, _ = run(client, f"{IPT_SELECT} sudo $IPT -L FORWARD -n -v")
        print(out.rstrip())
        _, out, _ = run(client, f"{IPT_SELECT} sudo $IPT -L {CHAIN} -n -v")
        print(out.rstrip())
        _, out, _ = run(client, f"{IPT_SELECT} sudo $IPT -t nat -L POSTROUTING -n -v")
        print(out.rstrip())

        if not args.no_e2e_test:
            run_e2e_test(client, radio_ip)
    finally:
        client.close()

    print(
        "\nFix applied. A USB-attached device or a laptop on the Systemcore's "
        f"WiFi AP can now GET http://{radio_ip}/status. Reboot-safe via "
        f"{SERVICE_PATH.rsplit('/', 1)[-1]}."
    )


def run_e2e_test(client, radio_ip):
    """Stand a throwaway network namespace in for a USB-attached board and confirm
    a forwarded HTTP request to the radio actually round-trips. Read-only w.r.t.
    the running system; removes everything it creates. Best-effort: a failure here
    is reported but does not undo the applied fix."""
    print("\nEnd-to-end forwarding test (network namespace standing in for a board) ...")
    rc, out, _ = run(client, "ip netns list >/dev/null 2>&1; echo $?", check=False)
    if out.strip() != "0":
        print("  ip netns unavailable on this image -- skipping (fix is still applied).")
        return
    rc, out, _ = run(client, "ip -o link show ethadapt99 >/dev/null 2>&1; echo $?", check=False)
    if out.strip() == "0":
        print("  ethadapt99 already exists -- skipping the stand-in test.")
        return

    # The "board" fetcher, written to its own file to avoid nested shell quoting.
    board_py = (
        "import urllib.request\n"
        f"b = urllib.request.urlopen('http://{radio_ip}/status', timeout=5).read()\n"
        "print('BOARD GOT', len(b), 'bytes')\n"
    )
    # Private, unpredictable scratch directory (mktemp -d is mode 0700 and created
    # fresh), so a pre-planted symlink at a fixed /tmp path cannot redirect the
    # root-owned writes below.
    rc, out, _ = run(client, "mktemp -d /tmp/rsf.XXXXXXXX", check=False)
    tmpdir = out.strip()
    if rc != 0 or not re.fullmatch(r"/tmp/rsf\.[A-Za-z0-9]+", tmpdir):
        print("  could not create a remote temp directory -- skipping (fix is still applied).")
        return
    board_path = f"{tmpdir}/board.py"
    e2e_path = f"{tmpdir}/e2e.sh"
    run(client, f"sudo tee {board_path} > /dev/null", stdin_text=board_py, check=False)

    # NOTE: the veth host end is deliberately named "ethadapt99" so it goes through the
    # "-i ethadapt+" rule a real board's adapter does; 99 is out of the udev rule's way.
    test_sh = """#!/bin/sh
set -e
ip netns add rsftest
ip link add rsf-h type veth peer name rsf-n
ip link set rsf-h name ethadapt99
ip addr add 192.168.250.2/30 dev ethadapt99
ip link set ethadapt99 up
ip link set rsf-n netns rsftest
ip netns exec rsftest sh -c '
  ip link set lo up
  ip link set rsf-n name eth0
  ip addr add 192.168.250.1/30 dev eth0
  ip link set eth0 up
  ip route add default via 192.168.250.2
  python3 {board_path}
'
""".replace("{board_path}", board_path)
    run(client, f"sudo tee {e2e_path} > /dev/null", stdin_text=test_sh, check=False)
    rc, out, err = run(client, f"sudo sh {e2e_path} 2>&1; echo RC=$?", check=False)
    print(out.rstrip())
    if "BOARD GOT" not in out:
        print("  !! The forwarded request did not round-trip. Inspect the output above.")
    else:
        print("  Forwarding confirmed: the 'board' reached the radio through the FORWARD chain.")
    # Clean up whatever the test created (the host veth end is now named ethadapt99).
    run(
        client,
        f"sudo ip netns del rsftest 2>/dev/null; sudo ip link del ethadapt99 2>/dev/null; sudo rm -rf {tmpdir}; true",
        check=False,
    )


if __name__ == "__main__":
    sys.exit(main())
