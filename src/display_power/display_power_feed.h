#pragma once

// Feeds the screen policy its inputs: the Robot's state (robot_contact/robot_contact.h: whether it is
// enabled and attached to the FMS, which that module decodes from "/DriverStation/ControlWord") and
// the two it needs from the page manager (pages/page_manager.h): a page becoming active counts as
// activity that wakes a dimmed screen, and the page on screen says whether the screen is held on.
// This file is only the plumbing, in the same shape as bootsel_trigger.{h,cpp}.
//
// Flash-resident glue (not in ld/default_text_excludes.incl): the inputs are plain loads per call.

// Call every main-loop iteration, after robot_contact_poll(): it hands the Robot's state to
// canary_board_set_robot_state(), and feeds the screen policy its page inputs: one
// canary_board_note_activity() per detected change in page_manager_page_change_count(), and the
// active page's page_manager_active_page_keeps_display_awake() handed to
// canary_board_set_display_held_on() as-is.
void display_power_feed_poll();
