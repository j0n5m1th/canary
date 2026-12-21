# tests/log_store/: the saved-logs store. The flash and SD writers run against a RAM flash with real
# NOR rules (tests/fakes/pico_sdk/) and a RAM disk; the rest is pure.
canary_add_test(test_log_store_layout SOURCES test_log_store_layout.cpp)
canary_add_test(test_log_store_fat_view SOURCES test_log_store_fat_view.cpp MSVC_DISABLE 4996)
canary_add_test(test_sd_log_names SOURCES test_sd_log_names.cpp MSVC_DISABLE 4996)
canary_add_test(test_log_fetch_session SOURCES test_log_fetch_session.cpp ${SRC}/network/http_response_head.cpp)
canary_add_test(test_log_auto_capture SOURCES test_log_auto_capture.cpp)

# log_store.cpp itself, the only runtime flash writer: init guards, erase -> write -> commit order,
# failed erases and programs, aborts, eviction, the export marker, a rescan after a "reboot".
canary_add_test(test_log_store
                SOURCES test_log_store.cpp ${FAKES}/pico_sdk/fake_flash.cpp ${SRC}/log_store/log_store.cpp
                ${SRC}/debug_log.c INCLUDES ${FAKES}/pico_sdk MSVC_DISABLE 4996 4244)

# sd_store.cpp on a RAM disk formatted FAT32, through the vendored FatFs (built with f_mkfs for this
# test only, and not ours to warning-clean).
set(fatfs ${TESTS_DIR}/../vendor/fatfs)
canary_add_test(test_sd_store
                SOURCES test_sd_store.cpp ${SRC}/log_store/sd_store.cpp ${SRC}/debug_log.c
                ${fatfs}/ff.c ${fatfs}/ffunicode.c
                INCLUDES ${fatfs} ${FAKES}/pico_sdk DEFINES CANARY_FATFS_HOST_TEST=1
                MSVC_DISABLE 4996 4244 4100)
if (MSVC)
  set_source_files_properties(${fatfs}/ff.c ${fatfs}/ffunicode.c PROPERTIES COMPILE_OPTIONS "/W0")
endif()
