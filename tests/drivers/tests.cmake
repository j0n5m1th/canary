# tests/drivers/ mirrors src/drivers/{common,amoled164,lcd147}: the pure, hardware-free helpers.
# The driver classes themselves need SPI/GPIO/LVGL and are not covered.
foreach(t lcd147/test_st7789_pixel_ops amoled164/test_strip_buffers
          test_display_window_ops
          common/test_touch_trace common/test_imu_orientation common/test_imu_motion
          common/test_i2c_bus common/test_render_orientation common/test_display_pixel_shift)
  get_filename_component(name ${t} NAME)
  canary_add_test(${name} SOURCES ${t}.cpp)
endforeach()
# /wd4127: the read-period bounds checks are constant conditions by design (they pin
# kTouchReadPeriodMs against the hold feedback window).
canary_add_test(test_touch_gesture SOURCES common/test_touch_gesture.cpp MSVC_DISABLE 4127)
# /wd4244: LVGL's lv_color.h (pulled in for lv_display_rotate_area) narrows ints.
canary_add_test(test_co5300_pixel_ops SOURCES amoled164/test_co5300_pixel_ops.cpp MSVC_DISABLE 4244)
