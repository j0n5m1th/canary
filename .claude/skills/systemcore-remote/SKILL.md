---
name: systemcore-remote
description: Working with a real Systemcore (the roboRIO's 2027 replacement) over SSH when a canary board is plugged into it - flashing the board remotely with no physical BOOTSEL press, reading its dmesg, capturing the board's UDP debug log, sniffing TCP traffic without tcpdump, and reading the Systemcore's NT4 servers (the robot program's and the Hub's). Use this whenever the board is attached to a Systemcore rather than a dev PC, or when asked to ssh into the Systemcore, flash or reflash remotely, check dmesg, capture packets, watch the board's log, or find out why the board isn't reachable from the robot.
---

# Working with a board attached to a Systemcore

When the board is plugged into a Systemcore instead of a dev PC, it is not on *your* machine's USB,
so `host-check.py`, `udp-log-listen.py` and `flash-bootsel.py` look at the wrong computer.
Everything happens from the Systemcore's side, over SSH. In exchange, a full build, flash and
verify loop needs no physical access to the board, BOOTSEL included.

## Connecting

Access (the SSH key, the pinned host key, a changed key after a reimage) is set up by the
`frc-toolkit` plugin, not here. Its `systemcore-provision` skill walks through it: the user trusts a
new host key at a terminal, then `systemcore_provision` (or `frc-mcp systemcore provision <host>`)
installs the key with the default login. **Agents must not type or supply a password.**

Check where it stands with `systemcore_ssh_status`: `host_key` is `matches` and `login` is `ok`
when it is ready. A changed host key after a reimage is normal; the user trusts it. A refused
connection does not mean the Systemcore is down.

The plugin's key is an ordinary OpenSSH key, so plain `ssh` and `scp` use it too. The plugin has no
tool to run commands or copy files, which is why the rest of this skill still uses them:

```bash
SC=172.30.0.1                                  # the Systemcore's Wi-Fi address
SSH_OPTS="-i $HOME/.mcp-systemcore/id_ed25519 -o IdentitiesOnly=yes -o BatchMode=yes"
ssh $SSH_OPTS systemcore@$SC                   # passwordless sudo once in
scp $SSH_OPTS file systemcore@$SC:/tmp/
```

The first plain `ssh` needs the host key in `~/.ssh/known_hosts`. Add it only after
`systemcore_ssh_status` says `matches`: `ssh-keyscan -t ed25519 $SC >> ~/.ssh/known_hosts`.

The `scripts/systemcore/*.py` tools do not use the plugin's key. They read their own settings
(`SYSTEMCORE_HOST`, `_USER`, `_PASSWORD`, `_HOSTKEY`) from flags, the environment or the gitignored
`.env` at the repo root (copy `.env.example`; see `scripts/systemcore/systemcore_conn.py`), and a
reimage means updating `SYSTEMCORE_HOSTKEY` there. **Do not copy these values into scripts or
docs.** Run them only when key authentication works; otherwise hand the command to the user.

## What the Systemcore image has

It is a minimal Buildroot image with **no remote package feed**, so nothing can be installed from
the network. `opkg` installs local `.ipk` files (that is how its web UI installs packages).

| Available | Not available |
|---|---|
| `python3` (3.13), `mount` + vfat, `lsblk`, `lsusb`, `usb-devices`, `ss`, `ip`, `dmesg`, passwordless `sudo` | `tcpdump`, `usbmon`, `timeout`, kernel headers, `/proc/config.gz`, a package feed |

A capture needs a plain Python `AF_PACKET` socket instead (see
[Sniffing](#sniffing-traffic-without-tcpdump)).

## Remote flashing (no BOOTSEL press)

The web flasher cannot reach a board attached to a Systemcore (WebUSB sees only the browser's own
computer), so use these steps.

**1. Put the board in BOOTSEL over NT4.**

```bash
python scripts/trigger-bootsel.py --host $SC
```

`--host` is the **NT4 server**, here the Systemcore itself (its NT4 server binds `0.0.0.0`), not
the board's own address. The script then reports `BOOTSEL drive never appeared`: **expected and
harmless here**. It watches for the drive on *your* machine, but the board rebooted into the
bootloader on the Systemcore. Ignore the non-zero exit.

This needs a development build that is NT4-connected. A crash-looping board needs a physical
BOOTSEL press, which works with the board still plugged into the Systemcore.

**2. Copy the firmware over.** For a release image, build it with
`python scripts/build.py --release` and copy `dist/release/canary.uf2` instead of
`build/canary.uf2` (and checksum that one in step 4). A release board logs nothing; verify it over
NT4 and on the screen.

```bash
scp $SSH_OPTS build/canary.uf2 systemcore@$SC:/tmp/
```

**3. Find the BOOTSEL drive and flash it** (on the Systemcore). The device letter changes between
flashes, so find it by size:

```bash
DEV=$(lsblk -ndo NAME,SIZE,TYPE | awk '$2=="128M" && $3=="disk" {print $1}' | head -1)
sudo mkdir -p /mnt/rp2350
sudo mount -t vfat /dev/${DEV}1 /mnt/rp2350
sudo cp /tmp/canary.uf2 /mnt/rp2350/ && sync
```

The board reboots the moment the copy completes, so the mount goes stale and `umount` complains
`FAT read failed`. That is normal: the flash already succeeded.

**4. Check that you flashed what you built.**

```bash
md5sum build/canary.uf2        # locally
md5sum /tmp/canary.uf2         # on the Systemcore
```

**Every time.** `scripts/build.py` leaves the previous `.uf2` in place when a build fails, so a
compile error followed by a flash reflashes the *old* firmware, which looks like "my change had no
effect" or, worse, like a passing check of code that never ran.

## Reading the board's debug log

The board sends its UDP debug log (port 6810) unicast to the Systemcore address of its current
network candidate, and that subnet exists only on the Systemcore, so `udp-log-listen.py` on your
machine hears nothing. Listen on the Systemcore instead:

```python
# /tmp/udp_listen.py
import socket, sys, time
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("0.0.0.0", 6810)); s.settimeout(1.0)
end = time.time() + float(sys.argv[1] if len(sys.argv) > 1 else 30)
while time.time() < end:
    try:
        data, addr = s.recvfrom(4096)
    except socket.timeout:
        continue
    print(f"{addr[0]} {data.decode('utf-8','replace').rstrip()}", flush=True)
```

```bash
scp $SSH_OPTS /tmp/udp_listen.py systemcore@$SC:/tmp/
ssh $SSH_OPTS systemcore@$SC "python3 /tmp/udp_listen.py 30"
```

The image has no `timeout` binary, so the script takes its own duration.

## Sniffing traffic without tcpdump

`scripts/systemcore/sniff_1740.py` opens a raw `AF_PACKET` socket and prints both directions of a
TCP port with flags and payload bytes. It is passive (it makes no connection, so it cannot displace
the Driver Station) and needs no capture tooling, but it needs root, so never run it on a robot
that is in use. It watches port 1740; the port is one constant to change for any other.

```bash
scp $SSH_OPTS scripts/systemcore/sniff_1740.py systemcore@$SC:/tmp/
ssh $SSH_OPTS systemcore@$SC "sudo python3 /tmp/sniff_1740.py 20" | grep 'CLIENT->ROBOT'
```

Watching what a known-working client sends is often the fastest way to find what yours is missing.

## Network layout (why the board is not at 172.27.0.2)

Check with `ip -br addr` on the Systemcore. On a current image:

- **`usb0` (172.27.0.1) and `usb1` (172.26.0.1)** are the Systemcore's *own* USB-gadget
  interfaces, created at boot. They sit `DOWN`, and those names are taken.
- **The board lands on the next free name, `usb2`**, which the image then renames `ethadapt0`
  (`dmesg` shows `usb2: ... renamed from`). Its own DHCP server gives the Systemcore an address:
  the board is `192.168.7.1`, the Systemcore `192.168.7.2`.

So the board uses its `dev-host-dhcp` network candidate, not `systemcore-usb0`. That works: the
Systemcore's NT4 servers bind `0.0.0.0` and answer on that interface too. Two consequences:

- **The hot-plug fix does not apply.** `scripts/systemcore/systemcore_hotplug_fix_apply.py`
  reapplies a static IP when `usb0`/`usb1` reappear; the board never gets those names. Check
  `ip -br addr` before assuming hot-plug is the problem.
- **The comment in `src/network/network_candidates.h`** that the Systemcore "statically claims
  172.27.0.1" for the board's `usb0` name does not hold on such an image.

## Reading the NT4 servers from your machine

Both bind `0.0.0.0`, so they answer at the Systemcore's address without SSH:

```bash
# The robot program's server (see the nt4-client skill; the plugin's nt4 tools also read both servers,
# `nt4_connection` with host and port 5810 or 6810). MSYS_NO_PATHCONV stops Git Bash rewriting /Topic.
MSYS_NO_PATHCONV=1 python scripts/nt4-client.py --host $SC list --prefix /DriverStation
MSYS_NO_PATHCONV=1 python scripts/nt4-client.py --host $SC get --type string /Canary/ActivePage

# Alerts, from the Hub (port 6810): read-only, never touches port 1740
MSYS_NO_PATHCONV=1 python scripts/nt4-client.py --host $SC --port 6810 list --prefix /Netcomm/Alerts
```

**Never connect to TCP 1740**: it is the Driver Station's one slot (CLAUDE.md), and any connection
there replaces a connected Driver Station's. `sniff_1740.py` (above) only listens.

## Checking whether a dead board is alive

If the board stops responding, `dmesg` on the Systemcore shows what the kernel saw:

```bash
ssh $SSH_OPTS systemcore@$SC "dmesg | tail -40"
ssh $SSH_OPTS systemcore@$SC "dmesg | grep -E 'Manufacturer|Product:|rndis|usb'"
```

A board that hung still enumerates on the *next* boot and reports where it died in its USB
manufacturer string: see the companion `canary-hang-forensics` skill.
