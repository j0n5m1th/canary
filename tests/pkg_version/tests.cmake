# The page builder package's version check: semantic version comparison, reading its /version.json,
# the alert it raises, and the NT4 messages that publish it on the hub. Pure; links only the msgpack writer.
canary_add_test(test_pkg_version
                SOURCES test_pkg_version.c ${SRC}/pkg_version/pkg_version.c ${NT4_SRC_DIR}/nt4_msgpack.c
                INCLUDES ${SRC}/pkg_version MSVC_DISABLE 4996)
