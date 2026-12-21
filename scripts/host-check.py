#!/usr/bin/env python3
"""Quick host connectivity check for a connected USB Ethernet adapter.

On Windows this drives the Get-NetAdapter / Get-NetIPConfiguration cmdlets
(via powershell.exe, which ships with every Windows install); on
Linux it reports the same information using `ip` and `ping`; on macOS it uses
`networksetup`, `ifconfig` and `ping`. Any other system exits 1 with a message.
"""

import platform
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from usb_adapter import LINUX_NAME_PATTERN, MACOS_PORT_PATTERN, WINDOWS_DESCRIPTION_PATTERN

POWERSHELL_SCRIPT = rf"""
$ErrorActionPreference = 'Stop'

Write-Host 'Checking network adapter state...'
Get-NetAdapter | Format-Table Name, InterfaceDescription, Status, MacAddress -AutoSize

Write-Host ''
Write-Host 'Checking IP configuration...'
Get-NetIPConfiguration | Format-Table InterfaceAlias, InterfaceDescription, IPv4Address, IPv4DefaultGateway, DNSServer -AutoSize

Write-Host ''
Write-Host 'Testing reachability to the board over its USB network adapter...'

# Not IPv4DefaultGateway: the firmware's own DHCP config (src/main.cpp)
# deliberately advertises router 0.0.0.0 (it isn't a real router), so
# this adapter never has a "default gateway" for a naive gateway-ping
# check to find -- such a check would silently test some OTHER adapter's
# gateway instead (the wired NIC, a VPN's 0.0.0.0) and never the board.
$usbCfg = Get-NetIPConfiguration | Where-Object {{
    $_.InterfaceDescription -match '{WINDOWS_DESCRIPTION_PATTERN}' -or $_.InterfaceAlias -match 'USB'
}}

if (-not $usbCfg) {{
    Write-Host 'No USB network adapter detected; the board is not connected (or not enumerating).'
    exit 1
}}

$reached = $false
foreach ($entry in $usbCfg) {{
    foreach ($addr in $entry.IPv4Address) {{
        $ip = $addr.IPAddress
        if (-not $ip) {{ continue }}
        $octets = $ip -split '\.'
        if ($octets.Count -ne 4) {{ continue }}
        # The board's own address is conventionally the ".1" host in
        # this adapter's /24 -- true for all three of this project's
        # documented network candidates (network_candidates.cpp's
        # kNetworkCandidates): this host lands on .2 in the
        # dev-host-dhcp case (the scenario this script actually runs
        # against) while the board itself holds .1, the same
        # convention Systemcore uses for its own coprocessor slots.
        $peer = "$($octets[0]).$($octets[1]).$($octets[2]).1"
        if ($peer -eq $ip) {{ continue }}  # we already are .1 -- nothing else to guess
        Write-Host "Pinging $peer (board, via $($entry.InterfaceAlias) at $ip)"
        $result = ping -n 2 $peer | Out-String
        Write-Host $result
        if ($result -match 'Reply from') {{
            $reached = $true
        }}
    }}
}}

if (-not $reached) {{
    Write-Host 'Board did not respond -- check it is powered, plugged in over USB, and has finished booting.'
    exit 2
}}

exit 0
"""


def windows_main():
    result = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", POWERSHELL_SCRIPT])
    return result.returncode


def get_usb_adapter_ips_linux():
    result = subprocess.run(["ip", "-brief", "addr", "show"], capture_output=True, text=True)
    ips = []
    for line in result.stdout.splitlines():
        parts = line.split()
        if len(parts) < 3:
            continue
        name = parts[0]
        if not re.search(LINUX_NAME_PATTERN, name, re.IGNORECASE):
            continue
        for token in parts[2:]:
            m = re.match(r"^(\d+\.\d+\.\d+\.\d+)/\d+$", token)
            if m:
                ips.append(m.group(1))
    return ips


def linux_main():
    print("Checking network adapter state...")
    subprocess.run(["ip", "-brief", "link", "show"])

    print()
    print("Checking IP configuration...")
    subprocess.run(["ip", "-brief", "addr", "show"])

    print()
    print("Testing reachability to the board over its USB network adapter...")
    return ping_board(get_usb_adapter_ips_linux(), ["ping", "-c", "2"])


def parse_networksetup_devices(text, pattern=MACOS_PORT_PATTERN):
    """Device names (en5, ...) of the hardware ports whose name looks like a USB network adapter."""
    devices = []
    port = None
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("Hardware Port:"):
            port = line.split(":", 1)[1].strip()
        elif line.startswith("Device:") and port is not None:
            device = line.split(":", 1)[1].strip()
            if device and re.search(pattern, port, re.IGNORECASE):
                devices.append(device)
            port = None
    return devices


def parse_ifconfig_ipv4(text):
    return re.findall(r"^\s+inet (\d+\.\d+\.\d+\.\d+) ", text, re.MULTILINE)


def get_usb_adapter_ips_macos():
    ports = subprocess.run(["networksetup", "-listallhardwareports"], capture_output=True, text=True)
    ips = []
    for device in parse_networksetup_devices(ports.stdout):
        result = subprocess.run(["ifconfig", device], capture_output=True, text=True)
        ips.extend(parse_ifconfig_ipv4(result.stdout))
    return ips


def ping_board(ips, ping_args):
    """Ping the ".1" host of each adapter address (see the Windows branch's comment). Exit code 0/1/2."""
    if not ips:
        print("No USB network adapter detected; the board is not connected (or not enumerating).")
        return 1

    reached = False
    for ip in ips:
        octets = ip.split(".")
        if len(octets) != 4:
            continue
        peer = f"{octets[0]}.{octets[1]}.{octets[2]}.1"
        if peer == ip:
            continue
        print(f"Pinging {peer} (board, via {ip})")
        result = subprocess.run(ping_args + [peer], capture_output=True, text=True)
        print(result.stdout)
        if "bytes from" in result.stdout:
            reached = True

    if not reached:
        print("Board did not respond -- check it is powered, plugged in over USB, and has finished booting.")
        return 2
    return 0


def macos_main():
    print("Checking network adapter state...")
    subprocess.run(["networksetup", "-listallhardwareports"])

    print()
    print("Checking IP configuration...")
    subprocess.run(["ifconfig"])

    print()
    print("Testing reachability to the board over its USB network adapter...")
    return ping_board(get_usb_adapter_ips_macos(), ["ping", "-c", "2"])


def main():
    if any(arg in ("-h", "--help") for arg in sys.argv[1:]):
        print(__doc__)
        return 0
    sys.stdout.reconfigure(line_buffering=True)
    system = platform.system()
    if system == "Windows":
        return windows_main()
    if system == "Linux":
        return linux_main()
    if system == "Darwin":
        return macos_main()
    print(f"host-check.py supports Windows, Linux and macOS, not {system}.", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
