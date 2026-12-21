#include "pages/mounted_page.h"

#include "auto_selectable/auto_selectable_discovery.h"
#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "pages/page_manager.h"
#include "pages/page_presentation.h"
#include "pages/widget_size_guard.h"
#include "swerve/swerve_source.h"

namespace mounted_page {

namespace {

// Takes one reference to each topic widget_factory_topics() says the widget reads and records the
// names that were granted in `granted`. The set is small and fixed, so a request can be refused: the
// widget then stays on "no value" and nothing is released for that topic later.
void subscribe_widget(const char *descriptor_topic, WidgetType type, void *instance,
                      const char *(&granted)[kMaxWidgetTopics]) {
  const char *topics[kMaxWidgetTopics];
  const size_t count = widget_factory_topics(descriptor_topic, type, instance, topics);
  for (size_t k = 0; k < count; ++k) {
    if (nt4_subscribe(topics[k])) {
      granted[k] = topics[k];
    } else {
      debug_log_trace_linef("[PageManager] no free subscription for '%s'", topics[k]);
    }
  }
}

}  // namespace

// Places the mounted page's widgets on its landscape grid or its portrait grid (portrait_cells).
void relayout(bool portrait) {
  MountedPage &mounted = g_page;
  const PageDescriptor *page = mounted.descriptor;
  portrait = portrait && mounted.has_portrait;
  const uint8_t grid_cols = portrait ? page->portrait_grid_cols : page->grid_cols;
  const uint8_t grid_rows = portrait ? page->portrait_grid_rows : page->grid_rows;

  // lv_obj_set_grid_dsc_array keeps the pointer, so these need static storage (one container
  // exists at a time) and are re-applied after every rewrite.
  static int32_t s_grid_cols[PAGE_MANAGER_MAX_GRID_COLS + 1];
  static int32_t s_grid_rows[PAGE_MANAGER_MAX_GRID_ROWS + 1];
  for (uint8_t i = 0; i < grid_cols; ++i) {
    s_grid_cols[i] = LV_GRID_FR(1);
  }
  s_grid_cols[grid_cols] = LV_GRID_TEMPLATE_LAST;
  for (uint8_t i = 0; i < grid_rows; ++i) {
    s_grid_rows[i] = LV_GRID_FR(1);
  }
  s_grid_rows[grid_rows] = LV_GRID_TEMPLATE_LAST;
  lv_obj_set_grid_dsc_array(mounted.container, s_grid_cols, s_grid_rows);

  for (size_t i = 0; i < mounted.widget_count; ++i) {
    if (mounted.widget_objects[i] == nullptr) {
      continue;
    }
    const WidgetDescriptor &wd = page->widgets[i];
    const GridCell cell =
        portrait ? page->portrait_cells[i] : GridCell{wd.col, wd.row, wd.col_span, wd.row_span};

    // Stretch every widget root across its cell so the card marks the cell bounds; each widget
    // still lays out its own content (the radial gauge keeps its arc square and centered).
    lv_obj_set_grid_cell(mounted.widget_objects[i], LV_GRID_ALIGN_STRETCH, cell.col, cell.col_span,
                         LV_GRID_ALIGN_STRETCH, cell.row, cell.row_span);
  }
  mounted.layout_is_portrait = portrait;
}

bool mount(const PageDescriptor *page, lv_obj_t *parent, uint32_t shift_step) {
  if (page == nullptr) {
    return false;
  }
  if (page->grid_cols == 0 || page->grid_cols > PAGE_MANAGER_MAX_GRID_COLS ||
      page->grid_rows == 0 || page->grid_rows > PAGE_MANAGER_MAX_GRID_ROWS) {
    debug_log_linef(
        "[PageManager] page '%s' grid %ux%u exceeds manager limit %ux%u, not activating\n",
        page->key, (unsigned)page->grid_cols, (unsigned)page->grid_rows, PAGE_MANAGER_MAX_GRID_COLS,
        PAGE_MANAGER_MAX_GRID_ROWS);
    return false;
  }

  MountedPage &mounted = g_page;
  mounted.has_portrait = page->portrait_cells != nullptr;
  if (mounted.has_portrait &&
      (page->portrait_grid_cols == 0 || page->portrait_grid_cols > PAGE_MANAGER_MAX_GRID_COLS ||
       page->portrait_grid_rows == 0 || page->portrait_grid_rows > PAGE_MANAGER_MAX_GRID_ROWS)) {
    debug_log_linef(
        "[PageManager] page '%s' portrait grid %ux%u exceeds manager limit, using its landscape "
        "layout\n",
        page->key, (unsigned)page->portrait_grid_cols, (unsigned)page->portrait_grid_rows);
    mounted.has_portrait = false;
  }

  mounted.container = lv_obj_create(parent);
  lv_obj_remove_style_all(mounted.container);
  // Never touch-scrolled: the burn-in shift overflows the parent, and a scrollable container would
  // let a finger drag the page (docs/internals/gotchas.md, "A page is never touch-scrolled").
  lv_obj_remove_flag(mounted.container, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(mounted.container, LV_PCT(100), LV_PCT(100));
  lv_obj_set_layout(mounted.container, LV_LAYOUT_GRID);

  // Explicit gaps, equal in both holds, and the safe-area inset (docs/internals/pages.md, "Grid
  // gaps and the safe-area inset").
  lv_obj_set_style_pad_all(mounted.container, PAGE_MANAGER_SAFE_AREA_INSET_PX, 0);
  lv_obj_set_style_pad_row(mounted.container, PAGE_MANAGER_GRID_GAP_PX, 0);
  lv_obj_set_style_pad_column(mounted.container, PAGE_MANAGER_GRID_GAP_PX, 0);
  page_apply_pixel_shift(mounted.container, shift_step);

  if (page->widget_count > PAGE_MAX_WIDGETS) {
    debug_log_linef("[PageManager] page '%s' has %u widgets, showing the first %u\n", page->key,
                    (unsigned)page->widget_count, (unsigned)PAGE_MAX_WIDGETS);
  }
  const uint8_t widget_count = page->usable_widget_count();
  bool names_swerve_role = false;
  for (uint8_t i = 0; i < widget_count; ++i) {
    names_swerve_role = names_swerve_role || swerve_source_topic_is_role(page->widgets[i].topic);
  }
  if (names_swerve_role) {
    swerve_source_begin_search();  // before any widget subscribes
    mounted.has_swerve_source = true;
    mounted.swerve_source_seen = swerve_source_generation();
  }
  for (uint8_t i = 0; i < widget_count; ++i) {
    // A topic naming a swerve source role becomes the active source's topic.
    WidgetDescriptor wd = page->widgets[i];
    wd.topic = swerve_source_resolve(wd.topic);
    const WidgetInstance created = widget_factory_create(wd, {mounted.container, parent});
    widget_size_guard_attach(created.object, created.type);  // "too small" placeholder

    const size_t slot = mounted.widget_count++;
    mounted.widget_types[slot] = created.type;
    mounted.widget_instances[slot] = created.instance;
    mounted.widget_objects[slot] = created.object;
    // The page holds every subscription of its widgets (widget_factory_topics() is the rule for
    // which topics a widget reads) and unmount() gives each back only if granted.
    subscribe_widget(wd.topic, created.type, created.instance, mounted.granted_topics[slot]);
    if (wd.type == WidgetType::kNT4AutoSelectable) {
      mounted.has_auto_selectable = true;
      mounted.auto_selectable_seen = auto_selectable_generation();
    }
  }

  mounted.keeps_display_awake = page_draws_outside_lvgl(page);
  mounted.can_slide = page_can_slide_in(page);
  mounted.descriptor = page;
  relayout(display_is_portrait(parent));
  debug_log_linef("[PageManager] activated '%s' with %zu widget(s)\n", page->key,
                  mounted.widget_count);
  return true;
}

void unmount() {
  MountedPage &mounted = g_page;
  if (mounted.descriptor != nullptr) {
    debug_log_linef("[PageManager] deactivating '%s' (%zu widget(s))\n", mounted.descriptor->key,
                    mounted.widget_count);
  }
  if (mounted.has_auto_selectable) {
    auto_selectable_discovery_release();
  }
  if (mounted.has_swerve_source) {
    swerve_source_release();
  }

  for (size_t i = 0; i < mounted.widget_count; ++i) {
    // Gives back exactly what mount() was granted for this widget, before the widget (whose own
    // strings name some of the topics) goes.
    for (const char *topic : mounted.granted_topics[i]) {
      if (topic != nullptr) {
        nt4_unsubscribe(topic);
      }
    }
    widget_factory_destroy(mounted.widget_types[i], mounted.widget_instances[i]);
  }

  if (mounted.container != nullptr) {
    lv_obj_delete(mounted.container);
  }

  // The wholesale reset: page, flags, inventory and container pointer all go back to MountedPage's
  // defaults in one assignment, so nothing can survive into the next page. It must come last: the
  // loop above reads the old inventory, and the container has to be deleted before the reset drops
  // its pointer.
  mounted = {};
}

bool swap(lv_obj_t *parent, uint32_t shift_step, NextPage next, const void *ctx) {
  nt4_subscribe_defer_begin();
  unmount();
  const bool mounted = mount(next(ctx), parent, shift_step);
  nt4_subscribe_defer_end();
  return mounted;
}

bool swap(lv_obj_t *parent, uint32_t shift_step, const PageDescriptor *page) {
  return swap(
      parent, shift_step,
      [](const void *known) { return static_cast<const PageDescriptor *>(known); }, page);
}

}  // namespace mounted_page
