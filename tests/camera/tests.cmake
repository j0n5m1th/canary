# tests/camera/ mirrors src/camera/'s pure part. camera_stream.cpp (the lwIP pcb and the core1
# decoder) is not covered; its connection policy is camera_connection.h and its two-core frame
# handoff frame_exchange.h, both tested here.
canary_add_test(test_mjpeg_stream SOURCES test_mjpeg_stream.c ${SRC}/camera/mjpeg_stream.c
                MSVC_DISABLE 4996)
canary_add_test(test_camera_connection SOURCES test_camera_connection.cpp)
canary_add_test(test_frame_exchange SOURCES test_frame_exchange.cpp)
canary_add_test(test_camera_layout SOURCES test_camera_layout.cpp MSVC_DISABLE 4996 4244)
# The same layout cases on the compact display profile (172x320 native, 320x172 for the pages).
canary_add_test(test_camera_layout_compact SOURCES test_camera_layout.cpp
                PROFILE ${TESTS_DIR}/fakes/boards/compact_board MSVC_DISABLE 4996 4244)

# camera_jpeg.c against the real JPEGDEC built for the host. JPEGDEC's jpeg.inl is compiled inside
# camera_jpeg.c and is not ours to warning-clean.
canary_add_test(test_camera_jpeg SOURCES test_camera_jpeg.c ${SRC}/camera/camera_jpeg.c
                INCLUDES ${jpegdec_SOURCE_DIR}/src ${CMAKE_CURRENT_LIST_DIR} MSVC_DISABLE 4996)
# JPEGDEC (not ours) does misaligned 16/64-bit loads and shifts by a negative count, both defined on
# the Cortex-M33 and harmless on x86: only UBSan's alignment and shift checks are off for this file.
set_source_files_properties(${SRC}/camera/camera_jpeg.c PROPERTIES
                            COMPILE_OPTIONS "$<IF:$<BOOL:${MSVC}>,/W0,-w>;$<$<BOOL:${CANARY_SANITIZE}>:-fno-sanitize=alignment,shift>")
# JPEGDEC's own refusals (frame-header component count), with the pre-validation out of the way:
# fails if the pin goes back to a source without them. Compiles jpeg.inl itself, so the same
# third-party warning and sanitizer exclusions as camera_jpeg.c apply.
canary_add_test(test_jpegdec_pin SOURCES test_jpegdec_pin.c
                INCLUDES ${jpegdec_SOURCE_DIR}/src MSVC_DISABLE 4996)
set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/test_jpegdec_pin.c PROPERTIES
                            COMPILE_OPTIONS "$<IF:$<BOOL:${MSVC}>,/W0,-w>;$<$<BOOL:${CANARY_SANITIZE}>:-fno-sanitize=alignment,shift>")
