# test_user_flows: the behavioral (user-workflow) tests. A simulated board (the REAL touch driver on a
# fake I2C bus, the real gesture router, System menu, page manager, pages, widgets, page loader,
# camera discovery and NT4 decoders on a real LVGL display, with a hand-driven clock) is driven by a
# finger and asserted on what the user would see. See sim_board.h. Each case runs in its own process
# (the page manager keeps file-scope state), so the one CTest entry runs them through run_cases.cmake,
# which asks the binary for its cases (--list). Each case simulates a few seconds of board time; the
# timeout turns a hang into a failure.
canary_add_test(test_user_flows
                SOURCES test_user_flows.cpp sim_board.cpp sim_touch.cpp
                ${TESTS_DIR}/fakes/boards/null_board/board_null.cpp
                ${SRC}/app_loop_ui.cpp
                ${SRC}/accent/accent_color_feed.cpp ${SRC}/accent/accent_color_apply.cpp
                ${SRC}/orientation/render_orientation_feed.cpp
                ${SRC}/pages/excluded_pages_feed.cpp
                ${SRC}/nt4_widgets/nt4_swerve_chassis.cpp ${SRC}/pages/page_loader.cpp
                ${SRC}/pages/page_def_json.c ${SRC}/camera/camera_pages.cpp
                ${SRC}/camera/camera_discovery_parser.c ${SRC}/pages/diagnostics_exit.cpp
                ${SRC}/input/gesture_router.cpp ${SRC}/input/hold_decision.cpp
                ${SRC}/input/robot_contact_touch.cpp
                ${SRC}/widgets/lv_robot_enabled_border.cpp ${SRC}/system_menu/system_menu.cpp
                ${SRC}/system_menu/lv_system_menu.cpp ${SRC}/widgets/lv_hold_ring.cpp
                ${SRC}/widgets/lv_exit_button.cpp ${SRC}/drivers/amoled164/ft3168_touch.cpp
                LIBS canary_pages_drive INCLUDES ${FAKES}/touch ${CMAKE_CURRENT_LIST_DIR} ${BOARDS_DIR}/amoled164
                DEFINES CANARY_NULL_BOARD_SKIP_TOUCH CANARY_NULL_BOARD_SKIP_ORIENTATION
                MSVC_DISABLE 4996 4244 RUNNER ${CMAKE_CURRENT_LIST_DIR}/run_cases.cmake TIMEOUT 300)
