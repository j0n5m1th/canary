#pragma once

// The built-in pages the Robot program does not want shown: the string[] on /Canary/ExcludedPages
// (nt4/nt4_topic_names.h), or this Board's own /Canary/Devices/<id>/ExcludedPages while that is not
// empty, turned into the Swipe tiers' exclusion mask and handed to the page
// manager when it changes. Names that are not a built-in page's, and hidden pages' (diagnostics,
// Connecting, SafeAreaCalib), are ignored; no value, or one that is not a string[], excludes none.
// Nothing is stored: the Robot program publishes it (ADR 0003). The page manager holds the
// topic's permanent subscription. Flash-resident: a generation check per main-loop iteration.

// Call once per main-loop iteration, after page_manager_init(), before page_manager_poll().
void excluded_pages_feed_poll();

void excluded_pages_feed_reset_for_test();
