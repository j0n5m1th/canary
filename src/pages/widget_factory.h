#pragma once

#include "lvgl.h"
#include "pages/page.h"

// Building and destroying the widgets of a page: one function per widget kind (widget_types.def)
// that turns a WidgetDescriptor into the kind's constructor call, and the matching destroy. Cold
// code that runs once per page build or teardown, so it lives here, in flash, and not in the
// SRAM-resident page_manager.cpp, which keeps only the poll table. The Mounted page
// (mounted_page.h) calls the create and destroy functions. The widget classes share no
// polymorphic base, so a built widget is handed back erased to void* with the WidgetType tag that
// made it.

// What widget_factory_create() built: the widget (erased to void*), its root object, and the type it is
// recorded as.
struct WidgetInstance {
  void *instance;
  lv_obj_t *object;
  WidgetType type;  // what was actually built (differs from the descriptor for kNT4AutoSelectable)
};

// Where a page's widgets are built.
struct WidgetParent {
  lv_obj_t *container;  // the page's widget container: every widget's parent object
  lv_obj_t
      *screen;  // the uninset screen the container sits in (the safe-area brackets reach its edge)
};

// Builds the widget `wd` describes. A kind that failed to build, or a type that is not a WidgetType, comes
// back as an empty slot (instance and object null, recorded as kNT4AutoSelectable), which nothing polls or
// destroys and whose cell stays blank.
WidgetInstance widget_factory_create(const WidgetDescriptor &wd, const WidgetParent &parent);

// Destroys a widget widget_factory_create() recorded as `type`.
void widget_factory_destroy(WidgetType type, void *instance);

// The most NetworkTables subscriptions one widget holds: its descriptor topic and one more.
constexpr size_t kMaxWidgetTopics = 2;

// The topics the widget of `type` reads from the robot: the one rule for what a page subscribes
// for a widget, since the widgets hold no subscriptions themselves (the Mounted page,
// pages/mounted_page.h, takes them and gives them back). `type` is what widget_factory_create()
// recorded, with its `instance` and the descriptor's `descriptor_topic`. Returns how many names
// it put in `out`; the pointers stay valid as long as the descriptor's strings and the instance.
// A switch over every kind, no default: a new kind does not compile until it says what it reads.
size_t widget_factory_topics(const char *descriptor_topic, WidgetType type, void *instance,
                             const char *out[kMaxWidgetTopics]);
