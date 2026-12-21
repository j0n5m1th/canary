"""Shared "is this a USB network adapter" heuristic, used by
host-check.py and validate-usb-ethernet.py so both scripts agree on what
counts as a candidate USB network adapter.

Kept in one place because this already drifted into a real bug once: an
earlier, duplicated copy of the Windows pattern looked for "RNDIS"
literally, which never matches Windows' actual driver description for
this project's board ("Remote NDIS based Internet Sharing Device" --
"NDIS", not "RNDIS") while falsely matching unrelated adapters via the
overly-broad "Ethernet"/"Network" alternatives (a Hyper-V virtual
adapter, a Bluetooth PAN). Fixing it in two places independently is how
it drifted apart in the first place.
"""

# PowerShell -match pattern (case-insensitive by default), matched against
# Get-NetAdapter's InterfaceDescription.
WINDOWS_DESCRIPTION_PATTERN = "USB|NDIS|CDC"

# Python re pattern, matched against a Linux interface name (`ip link
# show`), e.g. "eth0", "enx001122334455", "usb0".
LINUX_NAME_PATTERN = r"usb|eth|rndis|cdc|enx"

# Python re pattern, matched against a macOS "Hardware Port" name from `networksetup
# -listallhardwareports`, e.g. "USB 10/100/1000 LAN", "RNDIS/Ethernet Gadget".
MACOS_PORT_PATTERN = r"usb|ndis|cdc|gadget"
