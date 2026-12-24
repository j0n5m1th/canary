# Release images are silent

A release build (`CANARY_RELEASE`) compiles the debug log out entirely: the log functions do nothing, their arguments are not evaluated, the boot trace carries file and line codes instead of labels, and the checkout, build, SDK and home paths are mapped away. `scripts/check-release-image.py` reads the staged UF2 and fails the build if log text or a build-machine path is left. Remote BOOTSEL over NetworkTables is a development-build control, so a release image ignores it.

A release Board therefore tells a person very little on its own. Its feedback channel is the Status topics, above all `/Canary/Devices/<id>/Status/Pages`, which is the only answer to "did my page load?" in a release build (see ADR 0004). Code that formats a log line starts with `if (CANARY_RELEASE) return;`, and log arguments must have no side effects, because in a release build they never run.

The reasons recorded in the docs are image size and SRAM (the debug-log queue is compiled out of the release image, which is why release headroom differs from the development build), and shipping no internal strings or paths. The original reasoning beyond that is not recorded. The cost is that a problem seen only on a release image has to be reproduced on a development one.
