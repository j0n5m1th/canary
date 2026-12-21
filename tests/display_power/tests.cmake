# tests/display_power/ covers the pure screen on / dim / off policy (src/display_power/): no NT4, no
# hardware, no LVGL.
canary_add_test(test_display_power_policy SOURCES test_display_power_policy.cpp ${CONTROL_WORD})
# The plumbing that hands the board the Robot state and the page inputs.
canary_add_test(test_display_power_feed
                SOURCES test_display_power_feed.cpp ${SRC}/display_power/display_power_feed.cpp
                ${CONTROL_WORD} MSVC_DISABLE 4996 4244)
