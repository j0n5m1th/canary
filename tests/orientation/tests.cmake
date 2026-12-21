# The NT4 plumbing that reads the RenderOrientation topic, against the NT4 fake. /wd4244: board.h
# pulls in LVGL's lv_color16_to_color().
canary_add_test(test_render_orientation_feed
                SOURCES test_render_orientation_feed.cpp ${SRC}/orientation/render_orientation_feed.cpp
                ${FAKE_NT4} INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
