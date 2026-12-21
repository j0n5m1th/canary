#!/usr/bin/env python3
"""Host-side checks for a successfully enumerated USB Ethernet adapter.

On Windows this drives the Get-NetAdapter / Get-NetIPConfiguration cmdlets
(via powershell.exe, which ships with every Windows install); on Linux it reports the same information using `ip`.
"""

import platform
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from usb_adapter import LINUX_NAME_PATTERN, WINDOWS_DESCRIPTION_PATTERN

POWERSHELL_SCRIPT = rf"""
$ErrorActionPreference = 'Stop'

$adapters = Get-NetAdapter | Where-Object {{ $_.Status -eq 'Up' -or $_.Status -eq 'Disconnected' }}

if (-not $adapters) {{
    Write-Host 'No network adapters were detected.'
    exit 1
}}

Write-Host 'USB/Ethernet adapter candidates:'
$adapters | Select-Object Name, InterfaceDescription, Status, MacAddress | Format-Table -AutoSize

$usbAdapters = $adapters | Where-Object {{ $_.InterfaceDescription -match '{WINDOWS_DESCRIPTION_PATTERN}' -or $_.Name -match 'USB' }}

if (-not $usbAdapters) {{
    Write-Host 'No USB-based Ethernet adapter detected.'
    exit 2
}}

Write-Host ''
Write-Host 'Detected candidate USB network adapters:'
$usbAdapters | Select-Object Name, InterfaceDescription, Status, MacAddress | Format-Table -AutoSize

$ipCfg = Get-NetIPConfiguration | Where-Object {{ $_.InterfaceAlias -in $usbAdapters.Name }}
if ($ipCfg) {{
    $ipCfg | Format-Table -AutoSize
}}

exit 0
"""


def windows_main():
    result = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", POWERSHELL_SCRIPT])
    return result.returncode


def list_linux_adapters():
    result = subprocess.run(["ip", "-brief", "link", "show"], capture_output=True, text=True)
    adapters = []
    for line in result.stdout.splitlines():
        parts = line.split()
        if len(parts) < 3:
            continue
        name, state = parts[0], parts[1]
        mac = parts[2] if re.match(r"^[0-9a-f:]{17}$", parts[2], re.IGNORECASE) else ""
        if state in ("UP", "UNKNOWN") or "NO-CARRIER" in state:
            adapters.append({"name": name, "status": state, "mac": mac})
    return adapters


def print_adapter_table(adapters):
    print(f"{'Name':<20}{'Status':<12}{'MacAddress'}")
    for adapter in adapters:
        print(f"{adapter['name']:<20}{adapter['status']:<12}{adapter['mac']}")


def linux_main():
    adapters = list_linux_adapters()
    if not adapters:
        print("No network adapters were detected.")
        return 1

    print("USB/Ethernet adapter candidates:")
    print_adapter_table(adapters)

    usb_adapters = [a for a in adapters if re.search(LINUX_NAME_PATTERN, a["name"], re.IGNORECASE)]
    if not usb_adapters:
        print("No USB-based Ethernet adapter detected.")
        return 2

    print()
    print("Detected candidate USB network adapters:")
    print_adapter_table(usb_adapters)

    names = {a["name"] for a in usb_adapters}
    result = subprocess.run(["ip", "-brief", "addr", "show"], capture_output=True, text=True)
    ip_lines = [line for line in result.stdout.splitlines() if line.split()[:1] and line.split()[0] in names]
    if ip_lines:
        print()
        print("\n".join(ip_lines))

    return 0


def main():
    sys.stdout.reconfigure(line_buffering=True)
    if platform.system() == "Windows":
        return windows_main()
    return linux_main()


if __name__ == "__main__":
    sys.exit(main())
