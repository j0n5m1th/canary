#pragma once

// The wire names of the /Canary/ topics the NT4 client and its consumers must agree on, with no
// client API: a header that only needs a name (page_manager.h) includes this instead of the whole
// transport (networktables_ws.h, which includes it too). The topics a feature owns are named by
// that feature's own header: NT4_BOOTSEL_MODE_TOPIC (bootsel_trigger.h), NT4_ACCENT_COLOR_TOPIC
// (accent/accent_color_feed.h), NT4_RENDER_ORIENTATION_TOPIC (orientation/render_orientation_feed.h).

// The NT4 topic a controlling app writes to select which page every Board shows; a Board's own
// (identity/device_identity.h) overrides it (pages/page_request.h). Only a lone Board writes it,
// on a swipe (canary_nt4/nt4_solo.h).
#define NT4_ACTIVE_PAGE_TOPIC "/Canary/ActivePage"

// The custom page definitions every Board loads, one topic each (pages/page_loader.h).
#define NT4_PAGES_TOPIC_PREFIX "/Canary/Pages/"

// A string[] of built-in page keys the Robot program does not want shown (read by
// pages/excluded_pages_feed.cpp). Named here because the binary-frame decoder needs it too: unlike
// most string[] topics, every element of this one is kept.
#define NT4_EXCLUDED_PAGES_TOPIC "/Canary/ExcludedPages"

// The topics of one Board (its own inputs and /Canary/Devices/<id>/Status/*) are named in
// identity/device_identity.h. The Board subscribes to the common inputs one by one and to its own
// prefix, never to all of "/Canary/", so it is not sent the other Boards' topics.
