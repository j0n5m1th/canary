#pragma once

// The built-in pages the Robot program does not want shown: the string[] on /Canary/ExcludedPages
// (canary_nt4/nt4_topic_names.h), turned into the Swipe tiers' exclusion mask and handed to the
// page
// manager when it changes. One list for every Board on the server: unlike the other settings, a
// Board has none of its own. Names that are not a built-in page's, and hidden pages' (diagnostics,
// Connecting, SafeAreaCalib), are ignored; no value, or one that is not a string[], excludes none.
// Nothing is stored: the Robot program publishes it (ADR 0003). The page manager holds the
// topic's permanent subscription. Radio is excluded as well while the Systemcore package is not
// installed (pkg_version/pkg_version_client.h). Flash-resident.

// Call once at boot, before the main loop decodes anything: tells the NT4 decoder to keep every entry of the list (other
// string[] topics keep only their "mjpg:" ones).
void excluded_pages_feed_init();

// Call once per main-loop iteration, after page_manager_init(), before page_manager_poll().
void excluded_pages_feed_poll();

void excluded_pages_feed_reset_for_test();
