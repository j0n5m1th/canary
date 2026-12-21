#pragma once

// The wire names of the /Canary/ topics the NT4 client and its consumers must agree on, with no
// client API: a header that only needs a name (page_manager.h) includes this instead of the whole
// transport (networktables_ws.h, which includes it too). The topics a feature owns are named by
// that feature's own header: NT4_BOOTSEL_MODE_TOPIC (bootsel_trigger.h), NT4_ACCENT_COLOR_TOPIC
// (accent/accent_color_feed.h), NT4_RENDER_ORIENTATION_TOPIC (orientation/render_orientation_feed.h).

// The NT4 topic a controlling app writes to select which page
// page_manager (see pages/page_manager.h) shows, and that this client
// also publishes (see networktables_ws.c) -- initialized to an empty
// string once connected, so it exists with a known type/value for any
// NT4 client to see and edit even before a controlling app ever
// publishes to it. Defined here, not in page_manager.h, since both this
// module (which publishes it) and page_manager (which subscribes to it)
// need the exact same wire name.
#define NT4_ACTIVE_PAGE_TOPIC "/Canary/ActivePage"

// One shared prefix subscription for everything under "/Canary/". Replaces
// one permanent subscription per /Canary/ input topic. nt4_subscribe() is
// refcounted by name, so every consumer (bootsel_trigger.cpp,
// page_manager.cpp, accent_color_feed.cpp, render_orientation_feed.cpp) calls it with this same string and they share one slot.
// Any new /Canary/ input topic (e.g. /Canary/AccentColor) is covered by
// this prefix subscription automatically.
#define NT4_CANARY_PREFIX_TOPIC "/Canary/"

// The status topics: what the firmware reports about itself (published by networktables_ws.c, see
// nt4_status_topic_t in nt4/nt4_status_topics.h) all live under this prefix.
#define NT4_STATUS_TOPIC_PREFIX "/Canary/Status/"
