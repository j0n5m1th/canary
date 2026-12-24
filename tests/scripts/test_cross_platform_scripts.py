#!/usr/bin/env python3
"""Tests for the cross-platform paths of bootsel_drive.py, flash-bootsel.py and host-check.py.

Nothing here runs a real command or touches a device: platform.system, subprocess.run and
shutil.which are faked, and the macOS /Volumes layout is a temp folder.
"""

import importlib.util
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = REPO_ROOT / "scripts"
sys.path.insert(0, str(SCRIPTS))

import bootsel_drive  # noqa: E402


def load_script(filename):
    spec = importlib.util.spec_from_file_location(filename.replace("-", "_").removesuffix(".py"), SCRIPTS / filename)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


flash_bootsel = load_script("flash-bootsel.py")
host_check = load_script("host-check.py")


class FakeStdout(io.StringIO):
    def reconfigure(self, **_kwargs):
        pass


class BootselDriveTest(unittest.TestCase):
    def test_macos_finds_volume_by_label(self):
        for label in bootsel_drive.BOOTSEL_VOLUME_LABELS:
            with tempfile.TemporaryDirectory() as volumes:
                (Path(volumes) / "Macintosh HD").mkdir()
                (Path(volumes) / label).mkdir()
                self.assertEqual(bootsel_drive.find_rpi_rp2_drive_macos(volumes), str(Path(volumes) / label))

    def test_macos_ignores_other_volumes_and_missing_root(self):
        with tempfile.TemporaryDirectory() as volumes:
            (Path(volumes) / "Macintosh HD").mkdir()
            (Path(volumes) / "NOTBOOT").mkdir()
            self.assertIsNone(bootsel_drive.find_rpi_rp2_drive_macos(volumes))
            self.assertIsNone(bootsel_drive.find_rpi_rp2_drive_macos(str(Path(volumes) / "absent")))

    def test_macos_label_must_be_a_folder(self):
        with tempfile.TemporaryDirectory() as volumes:
            (Path(volumes) / "RP2350").write_text("file")
            self.assertIsNone(bootsel_drive.find_rpi_rp2_drive_macos(volumes))

    def test_dispatch_uses_the_macos_lookup_on_darwin(self):
        with (
            mock.patch.object(bootsel_drive.platform, "system", return_value="Darwin"),
            mock.patch.object(bootsel_drive, "find_rpi_rp2_drive_macos", return_value="/Volumes/RP2350") as macos,
            mock.patch.object(bootsel_drive, "find_rpi_rp2_drive_posix") as posix,
        ):
            self.assertEqual(bootsel_drive.find_rpi_rp2_drive(), "/Volumes/RP2350")
        macos.assert_called_once()
        posix.assert_not_called()

    def test_linux_lookup_reads_the_given_mounts_and_media_roots(self):
        with tempfile.TemporaryDirectory() as tmp:
            mounts = Path(tmp) / "mounts"
            mounts.write_text("/dev/sda1 /media/user/RP2350 vfat rw 0 0\n")
            self.assertEqual(bootsel_drive.find_rpi_rp2_drive_posix(str(mounts), media_roots=()), "/media/user/RP2350")
            media = Path(tmp) / "media"
            (media / "user" / "RPI-RP2").mkdir(parents=True)
            self.assertEqual(
                bootsel_drive.find_rpi_rp2_drive_posix(str(Path(tmp) / "none"), media_roots=(str(media),)),
                str(media / "user" / "RPI-RP2"),
            )


class FindPicotoolTest(unittest.TestCase):
    def make_home(self, tmp, versions):
        for version in versions:
            exe = Path(tmp) / ".pico-sdk" / "picotool" / version / "picotool" / "picotool"
            exe.parent.mkdir(parents=True)
            exe.write_text("")
        return tmp

    def test_path_lookup_wins_over_the_versioned_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            home = self.make_home(tmp, ["2.2.0"])
            found = flash_bootsel.find_picotool(
                home=home,
                which=lambda name: "/usr/bin/picotool" if name == "picotool" else None,
                system=lambda: "Linux",
                pins=lambda: {"PICOTOOL_VERSION": "2.2.0"},
            )
            self.assertEqual(found, Path("/usr/bin/picotool"))

    def test_pinned_version_folder_when_not_on_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            home = self.make_home(tmp, ["2.1.0", "2.2.0"])
            found = flash_bootsel.find_picotool(
                home=home, which=lambda _n: None, system=lambda: "Linux", pins=lambda: {"PICOTOOL_VERSION": "2.1.0"}
            )
            self.assertEqual(found, Path(home) / ".pico-sdk/picotool/2.1.0/picotool/picotool")

    def test_newest_installed_folder_when_pin_file_is_unreadable(self):
        def broken_pins():
            raise OSError("no versions.env")

        with tempfile.TemporaryDirectory() as tmp:
            home = self.make_home(tmp, ["2.1.0", "2.2.0"])
            found = flash_bootsel.find_picotool(
                home=home, which=lambda _n: None, system=lambda: "Linux", pins=broken_pins
            )
            self.assertEqual(found, Path(home) / ".pico-sdk/picotool/2.2.0/picotool/picotool")

    def test_none_when_nothing_is_installed(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertIsNone(
                flash_bootsel.find_picotool(
                    home=tmp, which=lambda _n: None, system=lambda: "Darwin", pins=lambda: {"PICOTOOL_VERSION": "9"}
                )
            )

    def test_windows_looks_for_the_exe_name(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ".pico-sdk" / "picotool" / "2.2.0" / "picotool" / "picotool.exe"
            exe.parent.mkdir(parents=True)
            exe.write_text("")
            found = flash_bootsel.find_picotool(
                home=tmp, which=lambda _n: None, system=lambda: "Windows", pins=lambda: {"PICOTOOL_VERSION": "2.2.0"}
            )
            self.assertEqual(found, exe)


class HostCheckTest(unittest.TestCase):
    def run_main(self, system, outputs):
        """Run host_check.main() as `system`; `outputs` maps argv[0] to fake stdout. Returns (code, argvs, printed)."""
        calls = []

        def fake_run(argv, **_kwargs):
            calls.append(list(argv))
            return mock.Mock(stdout=outputs.get(argv[0], ""), returncode=0)

        out, err = FakeStdout(), FakeStdout()
        with (
            mock.patch.object(host_check.platform, "system", return_value=system),
            mock.patch.object(host_check.subprocess, "run", side_effect=fake_run),
            mock.patch.object(sys, "stdout", out),
            mock.patch.object(sys, "stderr", err),
        ):
            code = host_check.main()
        return code, calls, out.getvalue() + err.getvalue()

    def test_unsupported_system_exits_1_without_running_anything(self):
        code, calls, printed = self.run_main("Plan9", {})
        self.assertEqual(code, 1)
        self.assertEqual(calls, [])
        self.assertIn("not Plan9", printed)

    def test_windows_branch_calls_powershell_only(self):
        code, calls, _ = self.run_main("Windows", {})
        self.assertEqual(code, 0)
        self.assertEqual([c[0] for c in calls], ["powershell.exe"])

    def test_linux_branch_pings_the_dot_one_host(self):
        ip_out = "lo UNKNOWN 127.0.0.1/8\nenx001122334455 UP 192.168.7.2/24 fe80::1/64\n"
        code, calls, printed = self.run_main("Linux", {"ip": ip_out, "ping": "64 bytes from 192.168.7.1\n"})
        self.assertEqual(code, 0)
        self.assertIn(["ping", "-c", "2", "192.168.7.1"], calls)
        self.assertNotIn("powershell.exe", [c[0] for c in calls])
        self.assertIn("Pinging 192.168.7.1", printed)

    def test_each_board_is_the_first_address_of_its_own_29(self):
        ip_out = "enx0a UP 172.28.5.10/29\nenx0b UP 172.29.200.250/29\n"
        code, calls, _ = self.run_main("Linux", {"ip": ip_out, "ping": "64 bytes from x\n"})
        self.assertEqual(code, 0)
        self.assertIn(["ping", "-c", "2", "172.28.5.9"], calls)
        self.assertIn(["ping", "-c", "2", "172.29.200.249"], calls)

    def test_linux_without_adapter_exits_1(self):
        code, _, printed = self.run_main("Linux", {"ip": "lo UNKNOWN 127.0.0.1/8\n"})
        self.assertEqual(code, 1)
        self.assertIn("No USB network adapter", printed)

    def test_macos_branch_uses_networksetup_ifconfig_and_ping(self):
        ports = (
            "Hardware Port: Wi-Fi\nDevice: en0\nEthernet Address: aa\n\n"
            "Hardware Port: RNDIS/Ethernet Gadget\nDevice: en7\nEthernet Address: bb\n"
        )
        ifconfig = "en7: flags=8863<UP>\n\tether bb\n\tinet 192.168.7.2 netmask 0xffffff00 broadcast 192.168.7.255\n"
        code, calls, _ = self.run_main(
            "Darwin", {"networksetup": ports, "ifconfig": ifconfig, "ping": "64 bytes from 192.168.7.1\n"}
        )
        self.assertEqual(code, 0)
        self.assertIn(["ifconfig", "en7"], calls)
        self.assertNotIn(["ifconfig", "en0"], calls)
        self.assertIn(["ping", "-c", "2", "192.168.7.1"], calls)

    def test_macos_unanswered_ping_exits_2(self):
        ports = "Hardware Port: USB 10/100 LAN\nDevice: en5\n"
        ifconfig = "en5: flags=1\n\tinet 192.168.7.2 netmask 0xffffff00\n"
        code, _, printed = self.run_main("Darwin", {"networksetup": ports, "ifconfig": ifconfig, "ping": ""})
        self.assertEqual(code, 2)
        self.assertIn("did not respond", printed)

    def test_parsers(self):
        self.assertEqual(
            host_check.parse_networksetup_devices("Hardware Port: Thunderbolt Bridge\nDevice: bridge0\n"), []
        )
        self.assertEqual(
            host_check.parse_ifconfig_ipv4("\tinet6 fe80::1 prefixlen 64\n\tinet 10.0.0.5 netmask 0x\n"), ["10.0.0.5"]
        )


if __name__ == "__main__":
    unittest.main()
