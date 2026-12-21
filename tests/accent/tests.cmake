# The NT4 plumbing that reads the AccentColor topic, against the NT4 fake.
canary_add_test(test_accent_color_feed
                SOURCES test_accent_color_feed.cpp ${SRC}/accent/accent_color_feed.cpp ${FAKE_NT4}
                INCLUDES ${FAKES} MSVC_DISABLE 4996)
