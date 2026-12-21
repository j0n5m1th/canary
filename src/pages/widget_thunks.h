#pragma once

#include "auto_selectable/auto_selectable_widget.h"
#include "nt4_widgets/nt4_bandwidth_view.h"
#include "nt4_widgets/nt4_boolean_box.h"
#include "nt4_widgets/nt4_camera_stream.h"
#include "nt4_widgets/nt4_chassis_velocities.h"
#include "nt4_widgets/nt4_color_view.h"
#include "nt4_widgets/nt4_command_button.h"
#include "nt4_widgets/nt4_control_word_bool_box.h"
#include "nt4_widgets/nt4_double_key_value.h"
#include "nt4_widgets/nt4_field.h"
#include "nt4_widgets/nt4_match_time.h"
#include "nt4_widgets/nt4_number_bar.h"
#include "nt4_widgets/nt4_number_slider.h"
#include "nt4_widgets/nt4_numeric_key_value.h"
#include "nt4_widgets/nt4_pose2d.h"
#include "nt4_widgets/nt4_radial_gauge.h"
#include "nt4_widgets/nt4_selectable.h"
#include "nt4_widgets/nt4_string_key_value.h"
#include "nt4_widgets/nt4_swerve_chassis.h"
#include "nt4_widgets/nt4_toggle_switch.h"
#include "nt4_widgets/nt4_voltage_view.h"
#include "pages/page.h"
#include "widgets/lv_alert_count.h"
#include "widgets/lv_alerts_list.h"
#include "widgets/lv_can_status.h"
#include "widgets/lv_canivore_status.h"
#include "widgets/lv_channel_status.h"
#include "widgets/lv_connection_splash.h"
#include "widgets/lv_polled_key_value.h"
#include "widgets/lv_readout.h"
#include "widgets/lv_safe_area_calibration.h"

// The functions that poll and destroy a widget of each kind (widget_types.def), shared by the two files
// that use them: page_manager.cpp holds the poll table (SRAM-resident, read about 30,000 times a
// second) and widget_factory.cpp the create and destroy table (cold, flash). Header-only templates: each
// file instantiates only the half it takes the address of.

namespace widget_thunks {

// None of the NT4-aware widget classes (NT4BooleanBox, NT4Pose2d, ..., see src/nt4_widgets/)
// share a common polymorphic base (only SelectableView is virtual), so each active widget's
// concrete type is erased to void* alongside the WidgetType tag that made it, and the tables
// hold, per tag, the functions that get the concrete type back: poll and destroy are generated
// from the class named in widget_types.def (WidgetThunks), create is written out in
// widget_factory.cpp.

template <class T>
struct PollMember {
  static void poll(void *instance) {
    static_cast<T *>(instance)->poll();
  }
};
template <class T>
struct DestroyDelete {
  static void destroy(void *instance) {
    delete static_cast<T *>(instance);
  }
};
template <class T>
struct DestroyStatic {
  static void destroy(void *instance) {
    T::destroy(static_cast<T *>(instance));
  }
};
struct PollNothing {
  static void poll(void *) {}
};
struct DestroyNothing {
  static void destroy(void *) {}
};

// The usual widget: `->poll()` and `delete`. The kinds that differ are specialized below.
template <WidgetType Kind, class T>
struct WidgetThunks : PollMember<T>, DestroyDelete<T> {};

// Static once built: its corner brackets never change while the page is up, so nothing to poll.
template <class T>
struct WidgetThunks<WidgetType::kSafeAreaCalibration, T> : PollNothing, DestroyDelete<T> {};
// Destroyed through its own destroy(), not delete.
template <class T>
struct WidgetThunks<WidgetType::kAlertCount, T> : PollMember<T>, DestroyStatic<T> {};
template <class T>
struct WidgetThunks<WidgetType::kConnectionSplash, T> : PollMember<T>, DestroyStatic<T> {};
// Never stored as a widget type: widget_factory_create() records what it actually built.
template <class T>
struct WidgetThunks<WidgetType::kNT4AutoSelectable, T> : PollNothing, DestroyNothing {};

}  // namespace widget_thunks
