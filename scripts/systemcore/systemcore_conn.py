"""Shared SSH connection settings for the scripts/systemcore/*.py tools.

One place for the Systemcore's address, SSH user/password and pinned host key
fingerprint, so they are not copy-pasted across scripts and skills.

Each setting resolves in this order (first hit wins):

    1. the command-line flag        --host / --user / --password / --hostkey
    2. the process environment      SYSTEMCORE_HOST / _USER / _PASSWORD / _HOSTKEY
    3. the repo-root `.env` file    same names (gitignored; copy `.env.example`)
    4. built-in default             host 172.30.0.1, user systemcore; no password, no pin

Authentication: with no password configured, ssh-agent / ~/.ssh keys are tried
first, then a password prompt. With a password configured, only the password
is used. Host key: when no fingerprint is configured the key is accepted but
its fingerprint is printed, so a first run can be checked against the device.
The fingerprint changes when the Systemcore is reimaged: update `.env` once
and every script follows.

Requires paramiko:  pip install paramiko
"""

import base64
import getpass
import hashlib
import os
import sys
from pathlib import Path

import paramiko

ENV_FILE = Path(__file__).resolve().parents[2] / ".env"

BUILTIN_HOST = "172.30.0.1"
BUILTIN_USER = "systemcore"


# The interfaces a device that is not the robot controller itself can reach the Systemcore on, as
# iptables names them: a USB network adapter the image renamed, one it did not, and its WiFi AP.
DEVICE_INTERFACES = ("ethadapt+", "usb+", "wlan0")


def read_env_file(path=ENV_FILE):
    """Parse simple KEY=VALUE lines ('#' comments, optional quotes, optional `export `)."""
    values = {}
    try:
        text = Path(path).read_text(encoding="utf-8")
    except OSError:
        return values
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        if line.startswith("export "):
            line = line[len("export ") :]
        key, _, value = line.partition("=")
        value = value.strip()
        if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
            value = value[1:-1]
        values[key.strip()] = value
    return values


def settings():
    """Resolved defaults (steps 2-4 above) as a dict: host, user, password, hostkey."""
    file_values = read_env_file()

    def get(name, builtin=None):
        return os.environ.get(name, file_values.get(name, builtin))

    return {
        "host": get("SYSTEMCORE_HOST", BUILTIN_HOST),
        "user": get("SYSTEMCORE_USER", BUILTIN_USER),
        "password": get("SYSTEMCORE_PASSWORD") or None,
        "hostkey": get("SYSTEMCORE_HOSTKEY", ""),
    }


def add_connection_args(parser):
    """Add --host/--user/--password/--hostkey to an argparse parser, defaulted from settings()."""
    s = settings()
    parser.add_argument("--host", default=s["host"], help=f"Systemcore address (default: {s['host']})")
    parser.add_argument("--user", default=s["user"], help=f"SSH user (default: {s['user']})")
    parser.add_argument(
        "--password",
        default=s["password"],
        help="SSH password (default: $SYSTEMCORE_PASSWORD / .env; if unset, ssh keys then a prompt)",
    )
    parser.add_argument(
        "--hostkey",
        default=s["hostkey"],
        help="Expected SSH host key fingerprint (SHA256:...), default $SYSTEMCORE_HOSTKEY / .env. "
        "Pinned so a changed key fails loudly; '' disables pinning and prints the fingerprint.",
    )


def fingerprint(key):
    digest = hashlib.sha256(key.asbytes()).digest()
    return "SHA256:" + base64.b64encode(digest).decode("ascii").rstrip("=")


class PinnedHostKeyPolicy(paramiko.MissingHostKeyPolicy):
    """Accepts the host key only if it matches the expected fingerprint (or pinning is off)."""

    def __init__(self, expected_fingerprint):
        self.expected_fingerprint = expected_fingerprint

    def missing_host_key(self, client, hostname, key):
        actual = fingerprint(key)
        if not self.expected_fingerprint:
            print(f"Host key {actual} (not pinned; set SYSTEMCORE_HOSTKEY in .env to pin)", file=sys.stderr)
            return
        if actual != self.expected_fingerprint:
            raise paramiko.SSHException(
                f"Host key mismatch for {hostname}: expected {self.expected_fingerprint}, got {actual}. "
                "If the Systemcore was reimaged, verify the new fingerprint out-of-band and update "
                "SYSTEMCORE_HOSTKEY in .env (or pass --hostkey)."
            )


def connect(args):
    """Open an SSH connection from parsed add_connection_args() arguments."""

    def attempt(**auth):
        client = paramiko.SSHClient()
        client.set_missing_host_key_policy(PinnedHostKeyPolicy(args.hostkey))
        client.connect(args.host, username=args.user, timeout=10, **auth)
        return client

    if args.password:
        return attempt(password=args.password, look_for_keys=False, allow_agent=False)
    try:
        return attempt(look_for_keys=True, allow_agent=True)
    except paramiko.AuthenticationException:
        password = getpass.getpass(f"Password for {args.user}@{args.host}: ")
    return attempt(password=password, look_for_keys=False, allow_agent=False)
