# tests/widgets/ mirrors src/widgets/. The first group is the pure, LVGL-free logic pulled out of each
# widget; the rest run a widget against a REAL LVGL display (every target links lvgl).
foreach(t test_lv_key_value_format test_lv_bar_gauge_format test_lv_radial_gauge_format
          test_lv_match_time_format test_lv_color_view_format test_lv_field_format
          test_poll_rate_limiter test_command_button_state test_toggle_switch_state
          test_number_slider_state test_lv_toggle_switch_layout test_selectable_state
          test_accent_color test_lv_page_indicator_format test_lv_robot_enabled_border_format test_lv_can_status_format
          test_lv_can_status_layout test_lv_canivore_status_layout test_lv_channel_status_layout
          test_lv_readout_layout test_lv_key_value_layout test_lv_adaptive_layouts)
  canary_add_test(${t} SOURCES ${t}.cpp INCLUDES ${SRC}/widgets)
endforeach()
canary_add_test(test_lv_connection_splash_format SOURCES test_lv_connection_splash_format.cpp
                INCLUDES ${SRC}/widgets MSVC_DISABLE 4996)
canary_add_test(test_touch_click_guard SOURCES test_touch_click_guard.cpp)
canary_add_test(test_page_modal SOURCES test_page_modal.cpp ${SRC}/widgets/page_modal.cpp)

# One widget, one test, same name: the card, its states and layouts against a real display.
# /wd4244: LVGL's lv_color16_to_color() narrows int to uint8_t with a runtime theme color.
foreach(w can_status canivore_status channel_status readout safe_area_calibration page_indicator robot_enabled_border)
  canary_add_test(test_lv_${w} SOURCES test_lv_${w}.cpp ${SRC}/widgets/lv_${w}.cpp
                  INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
endforeach()
canary_add_test(test_lv_pool_allocated SOURCES test_lv_pool_allocated.cpp MSVC_DISABLE 4996 4244)
canary_add_test(test_lv_alerts_list
                SOURCES test_lv_alerts_list.cpp ${SRC}/widgets/lv_alerts_list.cpp
                ${SRC}/widgets/lv_key_value.cpp ${SRC}/widgets/lv_card_row.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
canary_add_test(test_lv_alert_count
                SOURCES test_lv_alert_count.cpp ${SRC}/widgets/lv_alert_count.cpp
                ${SRC}/widgets/lv_polled_key_value.cpp ${SRC}/widgets/lv_key_value.cpp
                ${SRC}/widgets/lv_card_row.cpp ${SRC}/widgets/lv_click_guard.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
canary_add_test(test_lv_connection_splash
                SOURCES test_lv_connection_splash.cpp ${SRC}/widgets/lv_connection_splash.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
canary_add_test(test_lv_system_menu
                SOURCES test_lv_system_menu.cpp ${SRC}/system_menu/lv_system_menu.cpp
                ${SRC}/widgets/lv_click_guard.cpp ${SRC}/widgets/lv_modal_overlay.cpp
                ${SRC}/widgets/lv_theme_canary.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244 4127)
canary_add_test(test_lv_hold_ring
                SOURCES test_lv_hold_ring.cpp ${SRC}/widgets/lv_hold_ring.cpp
                ${SRC}/widgets/lv_theme_canary.cpp INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
canary_add_test(test_lv_exit_button
                SOURCES test_lv_exit_button.cpp ${SRC}/widgets/lv_exit_button.cpp
                ${SRC}/widgets/lv_click_guard.cpp ${SRC}/widgets/lv_theme_canary.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
# The Selectable card and picker, and the button group, against a scripted touch pointer.
# The picker builds its scaffold with the shared modal overlay builder.
canary_add_test(test_lv_selectable SOURCES test_lv_selectable.cpp ${SRC}/widgets/lv_selectable.cpp
                ${SRC}/widgets/lv_click_guard.cpp ${SRC}/widgets/lv_modal_overlay.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244 TIMEOUT 60)
canary_add_test(test_lv_button_group SOURCES test_lv_button_group.cpp ${SRC}/widgets/lv_button_group.cpp
                ${SRC}/widgets/lv_click_guard.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244 TIMEOUT 60)
# The theme's accent state, applied to real widget styles.
set(accent_widgets selectable button_group command_button toggle_switch click_guard bar_gauge
    page_indicator safe_area_calibration boolean_box color_view)
list(TRANSFORM accent_widgets PREPEND ${SRC}/widgets/lv_)
list(TRANSFORM accent_widgets APPEND .cpp)
canary_add_test(test_accent_theme SOURCES test_accent_theme.cpp ${accent_widgets}
                ${SRC}/widgets/lv_card_row.cpp ${SRC}/widgets/lv_modal_overlay.cpp
                INCLUDES ${FAKES} MSVC_DISABLE 4996 4244 TIMEOUT 60)
canary_add_test(test_widget_size_guard SOURCES test_widget_size_guard.cpp
                ${SRC}/pages/widget_size_guard.cpp INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
# The Field map: the robot's placement held to the real field's geometry, and a pose update that
# flushes only the robot's old and new footprints.
canary_add_test(test_field_placement SOURCES test_field_placement.cpp ${SRC}/img/field26_img.c
                INCLUDES ${SRC}/widgets MSVC_DISABLE 4996 4244)
canary_add_test(test_lv_field SOURCES test_lv_field.cpp ${SRC}/widgets/lv_field.cpp
                ${SRC}/img/field26_img.c MSVC_DISABLE 4244)
