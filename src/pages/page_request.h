// The page this Board is being asked for (docs/nt4-api.md, "More than one Canary"). As for every
// setting, the Board's own /Canary/Devices/<id>/ActivePage, when not empty, overrides the common
// /Canary/ActivePage that every Board follows.
//
// A swipe (or a tap that opens a page) is this Board's own choice: it holds until the request from
// the topics changes. A lone Board also writes it to /Canary/ActivePage (nt4_set_active_page()).
#pragma once

#include <cstddef>
#include <cstdint>
#include "canary_nt4/device_setting.h"
#include "canary_nt4/nt4_topic_names.h"

// One reader's cached references to the two topics; zero-initialize it.
using PageRequestRefs = DeviceSettingRefs;

extern uint32_t g_page_swipe_generation;  // moves on every swipe

// Changes whenever the answer can (generations are table-wide and only grow, so their sum moves
// with any of them). Inline: the page manager asks on every main-loop iteration, from SRAM.
inline uint32_t page_request_generation(PageRequestRefs &refs) {
  return device_setting_generation(refs, NT4_ACTIVE_PAGE_TOPIC, DEVICE_TOPIC_ACTIVE_PAGE) +
         g_page_swipe_generation;
}

// Copies the page asked for into out ("" if only empty values ask). False if nothing asks.
bool page_request_get(PageRequestRefs &refs, char *out, size_t out_size);

// The user chose `key` on the screen.
void page_request_swipe(const char *key);

// Forgets the user's choice.
void page_request_reset();
