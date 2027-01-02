#pragma once

// Asks the Systemcore this board is attached to whether the page builder package (ipk/) is installed, and which
// version, by fetching http://<systemcore>:5804/version.json; compares it with the firmware's version
// (pkg_version.h) and hands the resulting alert to the hub client, which shows it on the Alerts page and
// publishes it as a standard alert. lwIP glue like hwmon_client.cpp: the logic it calls is host-tested
// (tests/pkg_version/), this is not.
//
// Polled every 15 s while the main NT4 connection is up, so installing, removing or updating the package
// changes the alert within about that long. A refused connection or a non-200 answer means "not installed"
// (no alert); a timeout or a dropped transfer changes nothing, so a busy Systemcore never makes the alert flap.

// Once at boot, after lwIP is up.
void pkg_version_client_init();

// Once per main-loop iteration. Does nothing until the main NT4 connection is up.
void pkg_version_client_poll();

// Whether the last check that settled it found the package. False until one has; a check that says
// nothing either way, or a dropped link, leaves it.
bool pkg_version_client_package_installed();
