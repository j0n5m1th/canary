# The boot-time walk through the network candidates (header-only logic).
canary_add_test(test_network_rotation SOURCES test_network_rotation.cpp)

canary_add_test(test_http_response_head SOURCES test_http_response_head.cpp ${SRC}/network/http_response_head.cpp)

# The shared wanted-until / next-at deadlines of the on-demand HTTP poll clients.
canary_add_test(test_wanted SOURCES test_wanted.cpp)
canary_add_test(test_http_poll_schedule SOURCES test_http_poll_schedule.cpp)
