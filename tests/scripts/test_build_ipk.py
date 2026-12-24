#!/usr/bin/env python3
"""scripts/build-ipk.py: the Systemcore package that serves the page builder."""

import gzip
import hashlib
import http.client
import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
from pathlib import Path

sys.dont_write_bytecode = True  # the overlay is packaged as it stands: leave no .pyc in it
REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("build_ipk", REPO_ROOT / "scripts" / "build-ipk.py")
build_ipk = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(build_ipk)


# The page builder's Systemcore build (site: `node build.mjs --systemcore`), reduced to what the package build checks:
# the policy that also lets it reach the hub, and a header that links to the docs but not to the flasher.
PACKAGED_PAGE = (
    "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; connect-src 'self' ws://*:6810; img-src 'self'\">"
    "<title>Builder · Canary</title>"
    '<link rel="icon" href="/logo.svg"><link rel="stylesheet" href="/_astro/builder.css">'
    '<header class="site-header"><nav><a href="/">Builder</a><a href="/docs/getting-started/">Docs</a></nav></header>'
    '<main><img class="logo" src="/logo.svg" alt="">Page Builder</main>'
    '<script type="module" src="/_astro/builder.js"></script>'
)
# The hosted site's page: the default policy, with no hub. Passing this build to the package build is a mistake.
HOSTED_PAGE = PACKAGED_PAGE.replace(" ws://*:6810", "")
WASM_MAGIC = b"\0asm\1\0\0\0"


def fake_dist(root):
    files = {
        "index.html": PACKAGED_PAGE,
        "_astro/builder.js": "export {};",
        "_astro/builder.css": "",
        "examples/index.json": "[]",
        "pagebuilder/pagebuilder.js": "//",
        "pagebuilder/pagebuilder.wasm": "\0asm\1\0\0\0",
        "docs/index.html": "<title>Documentation</title>",
        "docs/getting-started/index.html": "<title>Getting started</title>",
        "pagefind/pagefind.js": "//",
        "logo.svg": "<svg/>",
        "theme-init.js": "//",
        "release-config.json": "{}",
        "systemcore-package.json": '{"available":false}',
    }
    for name, text in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode())  # bytes: Windows text mode would turn the test pages' newlines into CRLF
    return root


def read_ar(data):
    assert data.startswith(b"!<arch>\n")
    pos, members = 8, []
    while pos < len(data):
        header = data[pos : pos + 60]
        assert header[58:60] == b"`\n"
        name = header[:16].decode().strip().rstrip("/")
        size = int(header[48:58])
        members.append((name, data[pos + 60 : pos + 60 + size]))
        pos += 60 + size + (size % 2)
    return members


def untar(data):
    tar = tarfile.open(fileobj=io.BytesIO(gzip.decompress(data)))
    return {m.name: (m, tar.extractfile(m).read() if m.isfile() else None) for m in tar.getmembers()}


class BuildIpkTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        cls.target = build_ipk.build(fake_dist(tmp / "dist"), tmp / "out", "1.2.3")
        cls.members = read_ar(cls.target.read_bytes())
        cls.control = untar(cls.members[1][1])
        cls.data = untar(cls.members[2][1])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_archive_layout(self):
        self.assertEqual(self.target.name, "canary_1.2.3.ipk")
        self.assertEqual([n for n, _ in self.members], ["debian-binary", "control.tar.gz", "data.tar.gz"])
        self.assertEqual(self.members[0][1], b"2.0\n")

    def test_control_fields(self):
        fields = dict(
            line.split(": ", 1) for line in self.control["./control"][1].decode().splitlines() if ": " in line
        )
        self.assertEqual(fields["Package"], "canary")
        self.assertEqual(fields["X-Display-Name"], "Canary")
        # The package used to be called canary-page-builder; installing this one must not leave that service on the port.
        self.assertEqual(fields["Replaces"], "canary-page-builder")
        self.assertEqual(fields["Conflicts"], "canary-page-builder")
        self.assertEqual(fields["Version"], "1.2.3")
        self.assertEqual(fields["Architecture"], "all")
        self.assertEqual(fields["X-Has-UI"], "true")
        self.assertEqual(fields["X-Icon-Path"], "/usr/share/canary.png")
        serve = (REPO_ROOT / "ipk/overlay/usr/local/bin/canary/serve.py").read_text()
        self.assertIn(f"PORT = {fields['X-Port']}\n", serve)

    def test_the_firmware_asks_the_port_and_path_the_package_serves(self):
        # src/pkg_version/ fetches http://<systemcore>:<port><path> to learn the installed version.
        header = (REPO_ROOT / "src/pkg_version/pkg_version.h").read_text()
        port = re.search(r"#define PKG_VERSION_PORT (\d+)", header).group(1)
        path = re.search(r'#define PKG_VERSION_PATH "([^"]+)"', header).group(1)
        fields = dict(
            line.split(": ", 1) for line in self.control["./control"][1].decode().splitlines() if ": " in line
        )
        self.assertEqual(port, fields["X-Port"])
        self.assertIn("./usr/local/bin/canary/site" + path, self.data)

    def test_maintainer_scripts_are_executable(self):
        for name in ("postinst", "prerm", "postrm"):
            member, body = self.control["./" + name]
            self.assertTrue(member.mode & 0o111, name)
            self.assertTrue(body.startswith(b"#!/bin/sh"), name)

    def test_data_contents(self):
        names = set(self.data)
        self.assertIn("./etc/systemd/system/canary.service", names)
        self.assertIn("./usr/share/canary.png", names)
        self.assertIn("./usr/share/doc/canary/LICENSE", names)
        self.assertIn("./usr/share/doc/canary/THIRD_PARTY_NOTICES.md", names)
        site = "./usr/local/bin/canary/site/"
        # The page builder is the root page: its files sit at the root, next to the module and its fingerprinted assets.
        for rel in (
            "index.html",
            "_astro/builder.js",
            "_astro/builder.css",
            "examples/index.json",
            "pagebuilder/pagebuilder.wasm",
            "logo.svg",
        ):
            self.assertIn(site + rel, names)
        # The docs and their search index travel with it, so the references work with no internet.
        for rel in ("docs/index.html", "docs/getting-started/index.html", "pagefind/pagefind.js"):
            self.assertIn(site + rel, names)
        # No /builder/ path, and nothing of the flasher or the release files.
        self.assertFalse([n for n in names if "/site/builder/" in n or "/site/flash/" in n or "releases" in n])
        self.assertTrue(self.data["./usr/local/bin/canary/serve.py"][0].mode & 0o111)
        for member, _ in self.data.values():
            self.assertEqual((member.uid, member.gid), (0, 0))

    def test_radio_forwarding_is_installed_and_removed_with_the_package(self):
        self.assertTrue(self.data["./usr/local/bin/canary/radio-forward.sh"][0].mode & 0o111)
        service = self.data["./etc/systemd/system/canary-radio-forward.service"][1].decode()
        # ExecStop= would be skipped after a start that failed partway.
        self.assertIn("\nExecStopPost=/bin/sh /usr/local/bin/canary/radio-forward.sh stop\n", service)
        unit = 'systemctl {} "$PACKAGE_NAME-radio-forward.service"'
        for script, verb in (("postinst", "enable"), ("postinst", "restart"), ("prerm", "disable --now")):
            self.assertIn(unit.format(verb), self.control["./" + script][1].decode())

    def test_package_says_its_version_and_that_it_runs_on_a_systemcore(self):
        site = "./usr/local/bin/canary/site/"
        self.assertEqual(json.loads(self.data[site + "version.json"][1]), {"package": "canary", "version": "1.2.3"})
        self.assertEqual(
            json.loads(self.data[site + "systemcore-package.json"][1]),
            {"available": False, "onSystemcore": True, "version": "1.2.3"},
        )

    def test_the_root_page_is_the_page_builder(self):
        site = "./usr/local/bin/canary/site/"
        page = self.data[site + "index.html"][1].decode()
        # The site's --systemcore build is packaged as it is: only this copy may reach the hub over WebSocket, and it
        # links to the docs but not to the flasher (it cannot run from here).
        self.assertEqual(page, PACKAGED_PAGE)
        self.assertIn("ws://*:6810", page)
        self.assertNotIn('href="/flash/"', page)

    def test_the_hosted_build_is_refused(self):
        # Passing the hosted site's build (its policy has no hub) fails the package build
        # instead of shipping a page that cannot read the board's version alert.
        for text in (HOSTED_PAGE, "<title>no policy</title>"):
            with tempfile.TemporaryDirectory() as tmp:
                dist = fake_dist(Path(tmp) / "dist")
                (dist / "index.html").write_bytes(text.encode())
                with self.assertRaises(SystemExit, msg=text):
                    build_ipk.build(dist, Path(tmp) / "out", "1.2.3")

    def test_no_bytecode_in_package(self):
        self.assertFalse([n for n in self.data if "__pycache__" in n or n.endswith(".pyc")])

    def test_icon_is_the_logo_card(self):
        icon = self.data["./usr/share/canary.png"][1]
        self.assertEqual(icon, (REPO_ROOT / "ipk/canary.png").read_bytes())
        self.assertTrue(icon.startswith(b"\x89PNG\r\n\x1a\n"))
        # The web UI crops the tile image to a wide frame, so the card is landscape (16:9).
        width, height = int.from_bytes(icon[16:20], "big"), int.from_bytes(icon[20:24], "big")
        self.assertEqual(width * 9, height * 16)

    def test_no_vendor_name_in_package(self):
        blobs = [b for _, b in self.control.values() if b] + [b for _, b in self.data.values() if b]
        for blob in blobs:
            self.assertNotRegex(blob, rb"(?i)limelight")

    def test_reproducible(self):
        tmp = Path(self.tmp.name)
        again = build_ipk.build(tmp / "dist", tmp / "out2", "1.2.3")
        self.assertEqual(again.read_bytes(), self.target.read_bytes())

    def test_missing_module_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            dist = fake_dist(Path(tmp) / "dist")
            (dist / "pagebuilder" / "pagebuilder.wasm").unlink()
            with self.assertRaises(SystemExit):
                build_ipk.build(dist, Path(tmp) / "out", "1.2.3")

    def test_bad_version_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(SystemExit):
                build_ipk.build(fake_dist(Path(tmp) / "dist"), Path(tmp) / "out", "one")


class ChecksumTest(unittest.TestCase):
    def test_checksum_file_matches_the_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            ipk = build_ipk.build(fake_dist(Path(tmp) / "dist"), Path(tmp) / "out", "1.2.3")
            (sums,) = build_ipk.write_checksum(ipk)
            self.assertEqual(sums.name, ipk.name + ".sha256")
            self.assertEqual(
                sums.read_bytes(), f"{hashlib.sha256(ipk.read_bytes()).hexdigest()}  {ipk.name}\n".encode()
            )
            self.assertFalse(sums.with_name(sums.name + ".sig").exists(), "no key, no signature")

    def test_signature_verifies_with_the_public_key(self):
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

        key = Ed25519PrivateKey.generate()
        with tempfile.TemporaryDirectory() as tmp:
            key_path = Path(tmp) / "key.pem"
            key_path.write_bytes(
                key.private_bytes(
                    serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()
                )
            )
            ipk = build_ipk.build(fake_dist(Path(tmp) / "dist"), Path(tmp) / "out", "1.2.3")
            sums, sig = build_ipk.write_checksum(ipk, key_path)
            self.assertEqual(len(sig.read_bytes()), 64)
            key.public_key().verify(sig.read_bytes(), sums.read_bytes())  # raises on a bad signature


# Stands in for iptables: keeps one "table chain rule" line per rule, in order, in $IPT_STATE.
FAKE_IPTABLES = r"""#!/bin/sh
[ "$1" = -w ] && shift 2
table=filter
[ "$1" = -t ] && { table=$2; shift 2; }
op=$1 chain=$2
shift 2
rule="$table $chain $*"
drop() { grep "$@" "$IPT_STATE" >"$IPT_STATE.new"; mv "$IPT_STATE.new" "$IPT_STATE"; }
case $op in
  -N) echo "$table $chain :" >>"$IPT_STATE" ;;
  -A) echo "$rule" >>"$IPT_STATE" ;;
  -I) { echo "$rule"; cat "$IPT_STATE"; } >"$IPT_STATE.new"; mv "$IPT_STATE.new" "$IPT_STATE" ;;
  -D) grep -qxF -- "$rule" "$IPT_STATE" && drop -vxF -- "$rule" ;;
  -F) drop -v "^$table $chain -" ;;
  -X) drop -vxF -- "$table $chain :" ;;
esac
"""


@unittest.skipUnless(shutil.which("sh"), "no POSIX shell")
class RadioForwardTest(unittest.TestCase):
    # What is on the box already: the platform's own rules, which the package must leave alone.
    STOCK = ["filter FORWARD -j DOCKER-USER", "nat POSTROUTING -s 172.17.0.0/16 ! -o docker0 -j MASQUERADE"]

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        fake = Path(tmp.name) / "iptables-legacy"
        fake.write_bytes(FAKE_IPTABLES.encode())
        fake.chmod(0o755)
        self.state = Path(tmp.name) / "rules"
        self.state.write_bytes("".join(f"{r}\n" for r in self.STOCK).encode())
        self.env = dict(os.environ, PATH=tmp.name + os.pathsep + os.environ["PATH"], IPT_STATE=self.state.as_posix())

    def run_script(self, verb):
        script = REPO_ROOT / "ipk/overlay/usr/local/bin/canary/radio-forward.sh"
        subprocess.run([shutil.which("sh"), script.as_posix(), verb], env=self.env, check=True)
        return self.state.read_text().splitlines()

    def test_start_opens_every_device_interface_and_masquerades(self):
        rules = self.run_script("start")
        self.assertEqual(rules[0], "filter FORWARD -j CANARY-FWD")
        for dev in ("ethadapt+", "usb+", "wlan0"):
            self.assertIn(f"filter CANARY-FWD -i {dev} -o eth0 -j ACCEPT", rules)
            self.assertIn(
                f"filter CANARY-FWD -i eth0 -o {dev} -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT", rules
            )
        self.assertIn("nat CANARY-NAT -o eth0 ! -s 172.17.0.0/16 -j MASQUERADE", rules)
        self.assertIn("nat POSTROUTING -j CANARY-NAT", rules)

    def test_starting_twice_adds_nothing(self):
        once = self.run_script("start")
        self.assertEqual(sorted(self.run_script("start")), sorted(once))

    def test_stop_leaves_only_the_rules_that_were_there(self):
        self.run_script("start")
        self.assertEqual(self.run_script("stop"), self.STOCK)
        self.assertEqual(self.run_script("stop"), self.STOCK)


class ServeTest(unittest.TestCase):
    def test_serves_builder_with_wasm_mime(self):
        spec = importlib.util.spec_from_file_location("serve", REPO_ROOT / "ipk/overlay/usr/local/bin/canary/serve.py")
        serve = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(serve)
        with tempfile.TemporaryDirectory() as tmp:
            # The package's layout: the page builder is the root page, with the module beside it.
            site = Path(tmp)
            (site / "pagebuilder").mkdir()
            (site / "index.html").write_text("<title>Canary — Builder</title>", encoding="utf-8")
            (site / "pagebuilder" / "pagebuilder.wasm").write_bytes(WASM_MAGIC)
            import functools

            httpd = serve.Server(("127.0.0.1", 0), functools.partial(serve.Handler, directory=str(site)))
            threading.Thread(target=httpd.serve_forever, daemon=True).start()
            try:
                conn = http.client.HTTPConnection("127.0.0.1", httpd.server_address[1])
                conn.request("GET", "/")
                root = conn.getresponse()
                self.assertEqual(root.status, 200)
                self.assertIn("Canary — Builder".encode(), root.read())
                conn.request("GET", "/pagebuilder/pagebuilder.wasm")
                wasm = conn.getresponse()
                self.assertEqual(wasm.read(), b"\0asm\1\0\0\0")
                self.assertEqual(wasm.getheader("Content-Type"), "application/wasm")
                conn.request("HEAD", "/")
                head = conn.getresponse()
                head.read()
                self.assertEqual(head.status, 200)
            finally:
                httpd.shutdown()
                httpd.server_close()


if __name__ == "__main__":
    unittest.main()
