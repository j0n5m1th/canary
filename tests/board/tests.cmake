# tests/board/: the board interface (src/board/). Tests of one board's own code live in tests/boards/<id>/.
# Each board's and each host profile's BoardInfo data is self-consistent (a new board's data must
# pass the same checks).
canary_add_test(test_board_info SOURCES test_board_info.cpp INCLUDES ${BOARDS_DIR} ${TESTS_DIR}/fakes/boards MSVC_DISABLE 4244)
# Every function of board.h exists in the host-only null board (tests/fakes/boards/null_board/).
# 4244: LVGL's lv_color.h (reached through board.h), not our code.
canary_add_test(test_null_board_interface
                SOURCES test_null_board_interface.cpp ${TESTS_DIR}/fakes/boards/null_board/board_null.cpp
                PROFILE ${TESTS_DIR}/fakes/boards/null_board MSVC_DISABLE 4244)
canary_add_test(test_boot_trace_policy SOURCES test_boot_trace_policy.cpp)
# The output side of the screen policy against a fake panel: ramp, panel off/on, retries.
canary_add_test(test_board_display_power
                SOURCES test_board_display_power.cpp ${SRC}/board/board_display_power.cpp ${CONTROL_WORD})
