#include "pages/page_request.h"
#include "pages/widget_factory.h"

#include "alerts/alerts_providers.h"
#include "compiler_attrs.h"
#include "diagnostics/diagnostics_splash.h"
#include "drivers/common/display_pixel_shift.h"
#include "nt4/networktables_ws.h"
#include "page_keys.h"
#include "pages/swipe_tiers.h"
#include "pages/widget_thunks.h"
#include "swerve/swerve_source.h"
#include "widgets/nothrow_new.h"
#include "widgets/page_safe_area.h"

namespace {

// A tap on the Alert Count card.
void open_alerts_page() {
  // Not while excluded: the request would open it later, when it is allowed again.
  if (swipe_tiers_find(PAGE_KEY_ALERTS) != nullptr) {
    page_request_swipe(PAGE_KEY_ALERTS);
  }
}

// One create_<enumerator>() per line of widget_types.def, holding what that kind's constructor
// call needs from the descriptor. (The widget kinds that are not polled, deleted or built the
// usual way are in widget_thunks.h.)
//
// Every widget is made with `new (kNoThrow)` (widgets/nothrow_new.h): a failed one is a null
// instance, which widget_factory_create() turns into a slot that is never polled or deleted.
template <class W>
WidgetInstance built(W *widget, WidgetType type) {
  return {widget, widget != nullptr ? widget->object() : nullptr, type};
}

// The descriptor's Decimals when it names one (it holds -1 when the page named none), else
// `fallback` -- the numeric widgets' own default of one decimal.
uint8_t descriptor_decimals(const WidgetDescriptor &wd, uint8_t fallback) {
  return wd.decimals >= 0 ? static_cast<uint8_t>(wd.decimals) : fallback;
}

WidgetInstance create_kNT4BooleanBox(const WidgetDescriptor &wd, const WidgetParent &parent) {
  auto *widget = new (kNoThrow) NT4BooleanBox(parent.container, wd.label, wd.topic);
  if (widget != nullptr) {
    widget->set_inverted(wd.invert);
    widget->set_source(wd.bool_provider);
  }
  return built(widget, WidgetType::kNT4BooleanBox);
}

WidgetInstance create_kLocalKeyValue(const WidgetDescriptor &wd, const WidgetParent &parent) {
  auto *widget = new (kNoThrow)
      LVPolledKeyValue(parent.container, wd.label, wd.provider, wd.wrap_value, wd.compact_text);
  return built(widget, WidgetType::kLocalKeyValue);
}

WidgetInstance create_kNT4Pose2d(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4Pose2d(parent.container, wd.label, wd.topic),
               WidgetType::kNT4Pose2d);
}

WidgetInstance create_kNT4ChassisVelocities(const WidgetDescriptor &wd,
                                            const WidgetParent &parent) {
  return built(new (kNoThrow) NT4ChassisVelocities(parent.container, wd.label, wd.topic),
               WidgetType::kNT4ChassisVelocities);
}

WidgetInstance create_kNT4SwerveChassis(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4SwerveChassis(parent.container, wd.topic),
               WidgetType::kNT4SwerveChassis);
}

WidgetInstance create_kNT4DoubleKeyValue(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4DoubleKeyValue(parent.container, wd.label, wd.topic),
               WidgetType::kNT4DoubleKeyValue);
}

WidgetInstance create_kNT4ControlWordBoolBox(const WidgetDescriptor &wd,
                                             const WidgetParent &parent) {
  return built(new (kNoThrow) NT4ControlWordBoolBox(parent.container, wd.label, wd.topic,
                                                    wd.control_word_field),
               WidgetType::kNT4ControlWordBoolBox);
}

WidgetInstance create_kNT4NumericKeyValue(const WidgetDescriptor &wd, const WidgetParent &parent) {
  auto *widget = new (kNoThrow)
      NT4NumericKeyValue(parent.container, wd.label, wd.topic, {descriptor_decimals(wd, 1)});
  if (widget != nullptr) {
    widget->set_unit(wd.unit);
  }
  return built(widget, WidgetType::kNT4NumericKeyValue);
}

WidgetInstance create_kNT4StringKeyValue(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4StringKeyValue(parent.container, wd.label, wd.topic),
               WidgetType::kNT4StringKeyValue);
}

WidgetInstance create_kNT4VoltageView(const WidgetDescriptor &wd, const WidgetParent &parent) {
  auto *widget = new (kNoThrow) NT4VoltageView(parent.container, wd.label, wd.topic);
  if (widget != nullptr) {
    widget->set_source(wd.double_provider);
  }
  return built(widget, WidgetType::kNT4VoltageView);
}

WidgetInstance create_kNT4BandwidthView(const WidgetDescriptor &wd, const WidgetParent &parent) {
  auto *widget = new (kNoThrow) NT4BandwidthView(parent.container, wd.label, wd.topic);
  if (widget != nullptr) {
    widget->set_source(wd.double_provider);
  }
  return built(widget, WidgetType::kNT4BandwidthView);
}

WidgetInstance create_kNT4NumberBar(const WidgetDescriptor &wd, const WidgetParent &parent) {
  auto *widget =
      new (kNoThrow) NT4NumberBar(parent.container, wd.label, wd.topic,
                                  {wd.min_value, wd.max_value, descriptor_decimals(wd, 1)});
  if (widget != nullptr) {
    widget->set_unit(wd.unit);
  }
  return built(widget, WidgetType::kNT4NumberBar);
}

WidgetInstance create_kNT4RadialGauge(const WidgetDescriptor &wd, const WidgetParent &parent) {
  // wd.col_span doubles as the gauge's initial span (it sets the arc
  // until the card is sized); a built-in page never uses this
  // WidgetType, so there is no other span convention to collide with.
  auto *widget = new (kNoThrow)
      NT4RadialGauge(parent.container, wd.label, wd.topic,
                     {wd.min_value, wd.max_value, descriptor_decimals(wd, 1), wd.col_span});
  if (widget != nullptr) {
    widget->set_unit(wd.unit);
  }
  return built(widget, WidgetType::kNT4RadialGauge);
}

WidgetInstance create_kNT4MatchTime(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4MatchTime(parent.container, wd.label, wd.topic),
               WidgetType::kNT4MatchTime);
}

WidgetInstance create_kNT4ColorView(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4ColorView(parent.container, wd.label, wd.topic),
               WidgetType::kNT4ColorView);
}

WidgetInstance create_kNT4Field(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4Field(parent.container, wd.topic), WidgetType::kNT4Field);
}

WidgetInstance create_kNT4CommandButton(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4CommandButton(parent.container, wd.label, wd.topic),
               WidgetType::kNT4CommandButton);
}

WidgetInstance create_kNT4Selectable(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4Selectable(parent.container, wd.label, wd.topic),
               WidgetType::kNT4Selectable);
}

WidgetInstance create_kNT4ButtonGroup(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4Selectable(parent.container, wd.label, wd.topic,
                                            SelectableMode::kButtonGroup),
               WidgetType::kNT4ButtonGroup);
}

WidgetInstance create_kNT4ToggleSwitch(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) NT4ToggleSwitch(parent.container, wd.label, wd.topic),
               WidgetType::kNT4ToggleSwitch);
}

WidgetInstance create_kNT4NumberSlider(const WidgetDescriptor &wd, const WidgetParent &parent) {
  // A slider's step is its Decimals; none given means whole numbers (a number bar's default of
  // one decimal would make a 0..5000 rpm slider move in tenths).
  auto *widget = new (kNoThrow)
      NT4NumberSlider(parent.container, wd.label, wd.topic, wd.min_value, wd.max_value,
                      wd.decimals >= 0 ? static_cast<uint8_t>(wd.decimals) : 0);
  if (widget != nullptr) {
    widget->set_unit(wd.unit);
  }
  return built(widget, WidgetType::kNT4NumberSlider);
}

WidgetInstance create_kAlertsList(const WidgetDescriptor &, const WidgetParent &parent) {
  // Built in a cold translation unit (SRAM: see alerts/alerts_providers.h), which binds
  // the alerts table's provider.
  return built(alerts_list_create(parent.container), WidgetType::kAlertsList);
}

WidgetInstance create_kSafeAreaCalibration(const WidgetDescriptor &, const WidgetParent &parent) {
  // parent.screen, not parent.container: the corner brackets must reach the uninset screen edge (see
  // lv_safe_area_calibration.h).
  return built(new (kNoThrow)
                   LVSafeAreaCalibration(parent.container, parent.screen, kPageBezelClearancePx),
               WidgetType::kSafeAreaCalibration);
}

WidgetInstance create_kCameraStream(const WidgetDescriptor &wd, const WidgetParent &parent) {
  auto *widget = new (kNoThrow) NT4CameraStream(parent.container, wd.label, wd.topic);
  if (widget != nullptr) {
    widget->set_url_source(wd.live_text);
  }
  return built(widget, WidgetType::kCameraStream);
}

WidgetInstance create_kLocalCanStatus(const WidgetDescriptor &wd, const WidgetParent &parent) {
  // The provider is already on the descriptor: the built-in registry binds it, and the
  // loader wires a custom page's can_status from the kKinds table (pages/page_kinds.def).
  return built(new (kNoThrow) LVCanStatus(parent.container, wd.label, wd.can_status_provider),
               WidgetType::kLocalCanStatus);
}

WidgetInstance create_kLocalCanivoreStatus(const WidgetDescriptor &wd, const WidgetParent &parent) {
  // The CANbus name is the label; a custom page's widget names no provider (the loader wires it).
  return built(new (kNoThrow)
                   LVCanivoreStatus(parent.container, wd.label, wd.canivore_status_provider),
               WidgetType::kLocalCanivoreStatus);
}

WidgetInstance create_kNT4AutoSelectable(const WidgetDescriptor &wd, const WidgetParent &parent) {
  // Built in a cold translation unit (SRAM: see auto_selectable_widget.h); recorded as
  // the type it actually is, so poll_widget()/delete_widget() handle it as that.
  const AutoSelectableWidget made = auto_selectable_widget_create(parent.container, wd.label);
  return made.selectable != nullptr ? built(made.selectable, WidgetType::kNT4Selectable)
                                    : built(made.card, WidgetType::kLocalKeyValue);
}

WidgetInstance create_kConnectionSplash(const WidgetDescriptor &, const WidgetParent &parent) {
  // Built in a cold translation unit (SRAM: see diagnostics/diagnostics_splash.h), which binds
  // the provider that reads the candidate rotation and NT4 state.
  return built(connection_splash_create(parent.container), WidgetType::kConnectionSplash);
}

WidgetInstance create_kLocalChannelStatus(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow)
                   LVChannelStatus(parent.container, wd.label, wd.channel_status_provider),
               WidgetType::kLocalChannelStatus);
}

WidgetInstance create_kLocalReadout(const WidgetDescriptor &wd, const WidgetParent &parent) {
  return built(new (kNoThrow) LVReadout(parent.container, wd.label, wd.readout_provider),
               WidgetType::kLocalReadout);
}

WidgetInstance create_kAlertCount(const WidgetDescriptor &wd, const WidgetParent &parent) {
  // The cold factory (alerts/alerts_providers.h) binds the alerts table's count provider.
  return built(alerts_count_create(parent.container, wd.label, &open_alerts_page),
               WidgetType::kAlertCount);
}

// What runs once per page build or teardown: create and destroy.
struct WidgetOps {
  WidgetInstance (*create)(const WidgetDescriptor &wd, const WidgetParent &parent);
  void (*destroy)(void *instance);
};

// One row per line of widget_types.def, in enum order, so a WidgetType indexes both tables. A line
// with no create_<enumerator>() function above does not compile. Cold, so it stays in flash.
#define WIDGET_TYPE(enumerator, widget_class, owns_long_press) \
  {&create_##enumerator,                                       \
   &widget_thunks::WidgetThunks<WidgetType::enumerator, widget_class>::destroy},
const WidgetOps kWidgetOps[] = {
#include "pages/widget_types.def"
};
#undef WIDGET_TYPE
static_assert(sizeof(kWidgetOps) / sizeof(kWidgetOps[0]) == kWidgetTypeCount,
              "one kWidgetOps row per line of widget_types.def");

}  // namespace

WidgetInstance widget_factory_create(const WidgetDescriptor &wd, const WidgetParent &parent) {
  const size_t index = static_cast<size_t>(wd.type);
  if (index >= kWidgetTypeCount) {
    // Not a WidgetType (never expected): record the kind that is never polled or deleted.
    return {nullptr, nullptr, WidgetType::kNT4AutoSelectable};
  }
  const WidgetInstance made = kWidgetOps[index].create(wd, parent);
  if (made.instance == nullptr) {
    // Failed to build: an empty slot, so nothing polls or deletes it and its cell stays blank.
    return {nullptr, nullptr, WidgetType::kNT4AutoSelectable};
  }
  return made;
}

void widget_factory_destroy(WidgetType type, void *instance) {
  kWidgetOps[static_cast<size_t>(type)].destroy(instance);
}

// What each kind reads. Its descriptor topic is what most kinds read; the command button and the selectable
// read topics derived from it, which the widget itself names; the field and the swerve diagram read a second,
// fixed topic besides it; the local kinds read the board's own sources and no topic at all.
size_t widget_factory_topics(const char *descriptor_topic, WidgetType type, void *instance,
                             const char *out[kMaxWidgetTopics]) {
  size_t count = 0;
  auto add = [&](const char *topic) {
    if (topic != nullptr && count < kMaxWidgetTopics) {
      out[count++] = topic;
    }
  };
  switch (type) {
    case WidgetType::kNT4BooleanBox:
    case WidgetType::kNT4Pose2d:
    case WidgetType::kNT4ChassisVelocities:
    case WidgetType::kNT4DoubleKeyValue:
    case WidgetType::kNT4ControlWordBoolBox:
    case WidgetType::kNT4NumericKeyValue:
    case WidgetType::kNT4StringKeyValue:
    case WidgetType::kNT4VoltageView:
    case WidgetType::kNT4BandwidthView:
    case WidgetType::kNT4NumberBar:
    case WidgetType::kNT4RadialGauge:
    case WidgetType::kNT4MatchTime:
    case WidgetType::kNT4ColorView:
    case WidgetType::kNT4ToggleSwitch:
    case WidgetType::kNT4NumberSlider:
    case WidgetType::kCameraStream:
      add(descriptor_topic);
      break;
    case WidgetType::kNT4Field:
      add(descriptor_topic);
      add(NT4Field::alliance_topic());
      break;
    case WidgetType::kNT4SwerveChassis:
      add(descriptor_topic);
      add(swerve_source_pose_topic());
      break;
    case WidgetType::kNT4CommandButton:
      add(instance != nullptr ? static_cast<NT4CommandButton *>(instance)->running_topic()
                              : nullptr);
      break;
    case WidgetType::kNT4Selectable:
    case WidgetType::kNT4ButtonGroup:
      add(instance != nullptr ? static_cast<NT4Selectable *>(instance)->subscription_topic()
                              : nullptr);
      break;
    case WidgetType::kLocalKeyValue:
    case WidgetType::kAlertsList:
    case WidgetType::kSafeAreaCalibration:
    case WidgetType::kLocalCanStatus:
    case WidgetType::kLocalCanivoreStatus:
    case WidgetType::kNT4AutoSelectable:
    case WidgetType::kConnectionSplash:
    case WidgetType::kLocalChannelStatus:
    case WidgetType::kLocalReadout:
    case WidgetType::kAlertCount:
      break;
  }
  return count;
}
