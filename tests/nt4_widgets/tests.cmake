# tests/nt4_widgets/ mirrors src/nt4_widgets/, against the NT4 fake and a real LVGL context.
set(NT4W ${SRC}/nt4_widgets)
# The geometry test #includes nt4_swerve_chassis.cpp (the maths is in its anonymous namespace), so
# never add that file as a source: compiled twice it is a duplicate symbol.
canary_add_test(test_nt4_swerve_chassis_geometry
                SOURCES test_nt4_swerve_chassis_geometry.cpp ${SRC}/debug_log.c ${SRC}/swerve/swerve_source.cpp ${FAKE_NT4}
                INCLUDES ${FAKES} ${NT4W} MSVC_DISABLE 4996 4244)
canary_add_test(test_nt4_numeric_value
                SOURCES test_nt4_numeric_value.cpp ${SRC}/debug_log.c ${FAKE_NT4}
                INCLUDES ${FAKES} ${NT4W} MSVC_DISABLE 4996)
# NT4BoundTopic: the name buffer's copy rules and that every read goes through the topic's own
# name against the fake's topic table, including after the object is re-pointed elsewhere.
canary_add_test(test_nt4_bound_topic
                SOURCES test_nt4_bound_topic.cpp ${SRC}/debug_log.c ${FAKE_NT4}
                INCLUDES ${FAKES} ${NT4W} MSVC_DISABLE 4996)
# NT4NumberBar and NT4RadialGauge: what each shows for a double, an int, a change and another topic.
canary_add_test(test_nt4_numeric_gauges
                SOURCES test_nt4_numeric_gauges.cpp ${NT4W}/nt4_number_bar.cpp
                ${NT4W}/nt4_radial_gauge.cpp ${NT4W}/nt4_bandwidth_view.cpp ${SRC}/widgets/lv_bar_gauge.cpp
                ${SRC}/widgets/lv_radial_gauge.cpp ${SRC}/debug_log.c ${FAKE_NT4}
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
# NT4CameraStream's frame-buffer ownership (freed only after an idle close).
canary_add_test(test_nt4_camera_stream
                SOURCES test_nt4_camera_stream.cpp ${NT4W}/nt4_camera_stream.cpp
                ${FAKES}/fake_camera_stream.cpp ${SRC}/debug_log.c ${FAKE_NT4}
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
# The same widget on a display profile with no blit: the "not supported" caption, no buffers, no stream.
canary_add_test(test_nt4_camera_stream_unsupported
                SOURCES test_nt4_camera_stream_unsupported.cpp ${NT4W}/nt4_camera_stream.cpp
                ${FAKES}/fake_camera_stream.cpp ${SRC}/debug_log.c ${FAKE_NT4}
                INCLUDES ${FAKES} PROFILE ${TESTS_DIR}/fakes/boards/compact_board MSVC_DISABLE 4996 4244)
