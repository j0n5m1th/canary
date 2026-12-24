#!/bin/sh
# Lets a device on a USB network adapter or the Systemcore's WiFi AP reach the robot network on eth0
# (the radio included). The stock FORWARD policy is DROP, and the image restores no rules at boot, so
# canary-radio-forward.service runs "start" on every boot and "stop" when the package is removed.
# Everything is in two chains of the package's own, so "stop" cannot take anyone else's rule with it.
#
# Why this exists, until the Systemcore OS opens this itself:
# https://github.com/wpilibsuite/SystemcoreTesting/issues/399
# Before removing it, read docs/adr/0021-the-systemcore-package-opens-the-firewall.md.

# The same backend the platform's own rules live in (see scripts/systemcore/).
IPT=iptables
command -v iptables-legacy >/dev/null 2>&1 && IPT=iptables-legacy
# -w: wait a while for the lock instead of failing while Docker is writing its rules.
IPT="$IPT -w 10"

FWD=CANARY-FWD
NAT=CANARY-NAT
# A USB adapter the image renamed (ethadaptN), one it did not (usbN), and the WiFi AP.
DEVICES="ethadapt+ usb+ wlan0"

start() {
  stop # from a clean slate, so a second start adds nothing
  set -e
  $IPT -N $FWD
  for dev in $DEVICES; do
    $IPT -A $FWD -i "$dev" -o eth0 -j ACCEPT
    $IPT -A $FWD -i eth0 -o "$dev" -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT
  done
  $IPT -I FORWARD -j $FWD

  # Replies from the robot network have no route to a device's subnet, so send its requests from the
  # Systemcore's own address. Docker's subnet is left to Docker's rules.
  $IPT -t nat -N $NAT
  $IPT -t nat -A $NAT -o eth0 ! -s 172.17.0.0/16 -j MASQUERADE
  $IPT -t nat -A POSTROUTING -j $NAT
}

stop() {
  # Each step is allowed to fail: there may be nothing to remove.
  $IPT -D FORWARD -j $FWD 2>/dev/null
  $IPT -F $FWD 2>/dev/null
  $IPT -X $FWD 2>/dev/null
  $IPT -t nat -D POSTROUTING -j $NAT 2>/dev/null
  $IPT -t nat -F $NAT 2>/dev/null
  $IPT -t nat -X $NAT 2>/dev/null
  return 0
}

case "$1" in
  start) start ;;
  stop) stop ;;
  *)
    echo "usage: $0 start|stop" >&2
    exit 2
    ;;
esac
