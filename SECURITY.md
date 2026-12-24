# Security

How to report a security problem in Canary, and what the Board trusts by design.

## Reporting a problem

Report it privately through GitHub's
[private vulnerability reporting](https://github.com/j0n5m1th/canary/security/advisories/new).
Do not open a public issue or pull request for it. Say what you found, which firmware version it
affects (the last line of the System menu), and how to repeat it.

A fix ships as a new release ([docs/releasing.md](docs/releasing.md)); older versions get no
separate patches.

## What the Board trusts

Canary is built for a robot network, where every device is trusted.

- The Board connects out to an NT4 server. NT4 has no encryption and no authentication, so the
  Board cannot tell whether the server is the real one. Anything that can reach the Board over
  the USB link can act as that server.
- Any NT4 client on that network can change what the Board shows: its pages, its Accent color and
  its screen orientation, and which built-in pages it offers. A Robot program is expected to do
  this.
- Such a client can also publish another board's `Status/Info` or `Status/Saving` topic names, which
  keeps a board from serving the plain topics, or holds off its log save for up to 25 minutes.
- The Board writes values back to the Robot program only for a Write-back widget that a person
  touches, and only while the Robot-contact lock allows it (the Robot is known to be disabled).
- Restart Robot Code and Reboot Systemcore use a Systemcore port that has no authentication. The
  on-screen hold is the only safeguard. The Board refuses both while a Driver Station is attached.
- A release build has no debug log and no way to reboot into the bootloader over the network. A
  development build accepts a remote reboot into the bootloader with no authentication, so it is
  not meant for a robot at an event.
- The Systemcore package lets any device on the Systemcore's USB ports or WiFi reach everything on
  the robot network, through the Systemcore's own address. Remove the package to undo it.
- Release images are signed. The web flasher refuses an image whose signature does not verify
  ([docs/releasing.md](docs/releasing.md#the-model)).

## Known limits

- The NT4 server's identity is not verified, and there is no TLS. NT4 offers neither, so fixing
  this needs a protocol change.
- `scripts/dev/mjpeg-test-server.py` and `scripts/udp-log-listen.py` listen on all network
  interfaces by default, because the Board on the USB link must reach them. Run them only on a
  development computer.
- The SSH helper scripts for a Systemcore (`scripts/systemcore/`) accept whatever host key the
  Systemcore presents and print its fingerprint, unless `SYSTEMCORE_HOSTKEY` in `.env` (see
  `.env.example`) pins it. The key is not known in advance, and it changes when the Systemcore is
  reimaged.
- The Pico SDK (with TinyUSB and lwIP as its submodules) is pinned to a commit in `versions.env`,
  which `python scripts/setup-dev.py --fetch-toolchain` checks. A build against your own
  `PICO_SDK_PATH` uses whatever you checked out there. LVGL, JPEGDEC and the Unity test framework
  are pinned to commits in `cmake/pins.cmake`.
