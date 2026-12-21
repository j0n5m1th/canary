#!/usr/bin/env python3
"""Sniff both directions of TCP port 1740, from the Systemcore itself.

*** WARNING: PORT 1740 IS THE DRIVER STATION'S CHANNEL (ONE SLOT); DO NOT DISTURB IT. ***
This script only listens (a raw packet capture, no connection of its own), but it exists to inspect
the Driver Station's own traffic and needs root on the robot. CLAUDE.md forbids polling or probing
port 1740; do not run this on a robot that is in use. To read alerts without touching 1740, use the
diagnostics hub: python scripts/nt4-client.py --host <ip> --port 6810 list --prefix /Netcomm/Alerts

It shows the mandatory client greeting: the *real* Driver Station sends three
frames on connect, and the server hangs up on a client that does not.

Runs on the Systemcore. Needs root (AF_PACKET), which `sudo` provides
there. Deliberately dependency-free and tcpdump-free -- that image is a
minimal Buildroot build with no packet-capture tooling and no package feed
to install any, so anything requiring tcpdump, Wireshark
or scapy is a non-starter.

    scp sniff_1740.py systemcore@172.30.0.1:/tmp/
    ssh systemcore@172.30.0.1 'sudo python3 /tmp/sniff_1740.py 20'

Each line shows direction, endpoints, TCP flags and payload bytes. To see
what a working client sends, filter for the Driver Station's address:

    sudo python3 /tmp/sniff_1740.py 20 | grep 'CLIENT->ROBOT'
"""

import socket
import struct
import sys
import time

PORT = 1740
ETH_P_ALL = 0x0003
ETHERTYPE_IPV4 = 0x0800
IPPROTO_TCP = 6

FLAG_NAMES = ((0x02, "S"), (0x01, "F"), (0x04, "R"), (0x08, "P"), (0x10, "A"))


def ipv4(raw):
    return ".".join(str(b) for b in raw)


def main():
    if any(arg in ("-h", "--help") for arg in sys.argv[1:]):
        print(__doc__)
        return
    print("WARNING: port 1740 is the Driver Station's channel; see this file's header.", file=sys.stderr)
    duration = float(sys.argv[1]) if len(sys.argv) > 1 else 20.0
    sock = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.ntohs(ETH_P_ALL))
    sock.settimeout(1.0)
    started = time.monotonic()
    end = started + duration
    print(f"sniffing tcp/{PORT} for {duration:.0f}s")

    while time.monotonic() < end:
        try:
            frame = sock.recv(65535)
        except socket.timeout:
            continue

        if len(frame) < 14 or struct.unpack(">H", frame[12:14])[0] != ETHERTYPE_IPV4:
            continue
        ip = 14
        if len(frame) < ip + 20:
            continue
        ihl = (frame[ip] & 0x0F) * 4
        if frame[ip + 9] != IPPROTO_TCP:
            continue
        ip_total = struct.unpack(">H", frame[ip + 2 : ip + 4])[0]
        src, dst = ipv4(frame[ip + 12 : ip + 16]), ipv4(frame[ip + 16 : ip + 20])

        tcp = ip + ihl
        if len(frame) < tcp + 20:
            continue
        sport, dport = struct.unpack(">HH", frame[tcp : tcp + 4])
        if PORT not in (sport, dport):
            continue

        data_offset = ((frame[tcp + 12] >> 4) & 0x0F) * 4
        flags = frame[tcp + 13]
        payload = frame[tcp + data_offset : ip + ip_total]

        direction = "CLIENT->ROBOT" if dport == PORT else "ROBOT->CLIENT"
        flag_str = "".join(name for bit, name in FLAG_NAMES if flags & bit)
        stamp = time.monotonic() - started
        if payload:
            print(
                f"[{stamp:6.2f}] {direction} {src}:{sport}->{dst}:{dport} "
                f"[{flag_str}] {len(payload)}B {payload[:64].hex(' ')}",
                flush=True,
            )
        elif flags & (0x02 | 0x01 | 0x04):  # SYN / FIN / RST are worth seeing on their own.
            print(f"[{stamp:6.2f}] {direction} {src}:{sport}->{dst}:{dport} [{flag_str}]", flush=True)


if __name__ == "__main__":
    main()
