#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_boolean_box.h"

// One of ControlWord's derived boolean accessors (control_word_is_enabled,
// control_word_is_estopped, ...) -- see wpilib/control_word.h. All share
// this signature, so a single widget class can be parameterized by
// whichever one it should display instead of needing one widget class
// per field.
using ControlWordFieldAccessor = bool (*)(uint64_t word);

// Boolean Box bound to one derived field of an NT4 "ControlWord" struct
// topic (e.g. "/DriverStation/ControlWord") -- WPILib's packed 64-bit HAL
// control word, published as an 8-byte little-endian raw/struct value
// (NT4 wire type 5). Confirmed both by hal.struct.ControlWordStruct
// (org.wpilib.hardware.hal.struct) and by Elastic Dashboard's own
// driver_station_info.dart, which subscribes to "<table>/ControlWord"
// as raw bytes and parses them via its NT4 struct-schema decoder.
// Reassembles those 8 bytes into a uint64_t and hands it to `field`
// (e.g. control_word_is_enabled) to get this widget's boolean.
//
// Same page-subscribed, "pending until first value" behavior as
// NT4BooleanBox (see nt4_boolean_box.h). Multiple instances bound to the
// same topic -- different ControlWord fields -- share one NT4
// subscription slot, since nt4_subscribe()/nt4_subscriptions_add() dedupe
// by exact topic name (refcounted -- each instance holds one reference,
// released by mounted_page.cpp's unmount()).
class NT4ControlWordBoolBox : public LVBooleanBox {
public:
  using Options = NT4WidgetOptions;

  // `field` stays positional: it is this widget's identity (which derived boolean it shows), not
  // an option.
  NT4ControlWordBoolBox(lv_obj_t *parent, const char *key, const char *topic,
                        ControlWordFieldAccessor field, Options opts = {});

  // Call once per main-loop iteration. Reads the current raw value
  // for this widget's topic and, once it's at least a full
  // ControlWord's worth of bytes, decodes and displays `field`'s
  // result. A no-op until then, and a no-op on most calls once gate_'s
  // rate limiter has fired once -- see that member's doc comment
  // (poll_rate_limiter.h) for why.
  void poll();

  // True once this topic's first well-formed value has been received.
  bool has_data() const;

private:
  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
  ControlWordFieldAccessor field_;
  bool has_data_ = false;
};
