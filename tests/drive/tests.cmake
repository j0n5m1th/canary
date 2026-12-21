# The scripted drive-regression test. Replays tests/data/drive_scenario.txt (a CTRE-swerve robot
# announcing its topics, enabling, driving a line and an arc at 50 Hz, losing and re-announcing its
# Pose topic, e-stopping, plus damaged frames) through the REAL announce/binary-frame processors into
# the REAL topic table, and polls the REAL page manager, registry and widgets on a real LVGL display,
# asserting what the dashboard shows at checkpoints (canary_pages_drive: hand-driven clock). The test
# #includes nt4_swerve_chassis.cpp to read its layout cache, so it is deliberately not a source here.
# The timeout turns a runaway replay loop into a failure.
canary_add_test(test_scripted_drive SOURCES test_scripted_drive.cpp LIBS canary_pages_drive
                DEFINES DRIVE_SCENARIO_PATH="${TESTS_DIR}/data/drive_scenario.txt"
                _ALLOW_KEYWORD_MACROS  # the test makes some class members public to read them
                MSVC_DISABLE 4996 4244 TIMEOUT 60)
