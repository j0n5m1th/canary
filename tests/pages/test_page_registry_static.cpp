// Host-side structural validation of the REAL kBuiltinPages table
// (src/pages/page_registry.cpp, linked here unmodified) against invariants
// page_manager.cpp either enforces at runtime (grid size vs.
// PAGE_MANAGER_MAX_GRID_COLS/ROWS) or silently ASSUMES without checking at
// all (a widget's cell fitting inside its page's grid, a provider/topic
// actually being set for a widget kind that needs one) -- see each test
// below for which invariant it's guarding and why a violation would
// otherwise only surface as a runtime bug the first time that exact page
// is switched to, not at compile time.
//
// Deliberately static/structural only -- this does NOT catch the class of
// bug test_page_activation_memory.cpp guards against (LVGL memory
// pressure from actually constructing a page's widgets). The two are
// complementary: this one is instant and needs no LVGL context at all.
//
// BEHAVIOR: PAGE-010 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include <cstdio>
#include <cstring>

#include "pages/page.h"
#include "pages/page_manager.h"
#include "page_keys.h"
#include "pages/page_registry.h"
#include "widgets/lv_page_indicator_format.h"
#include "systemcore_diag/systemcore_diag_client.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_every_page_grid_size_is_within_manager_limits(void) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    char message[128];
    snprintf(message, sizeof(message), "page '%s': grid_cols=%u", page.key,
             (unsigned)page.grid_cols);
    TEST_ASSERT_TRUE_MESSAGE(page.grid_cols >= 1 && page.grid_cols <= PAGE_MANAGER_MAX_GRID_COLS,
                             message);
    snprintf(message, sizeof(message), "page '%s': grid_rows=%u", page.key,
             (unsigned)page.grid_rows);
    TEST_ASSERT_TRUE_MESSAGE(page.grid_rows >= 1 && page.grid_rows <= PAGE_MANAGER_MAX_GRID_ROWS,
                             message);
  }
}

static void test_every_page_widget_count_is_within_the_hard_cap(void) {
  // mounted_page.cpp's mount() silently CLIPS widget_count to
  // PAGE_MAX_WIDGETS rather than rejecting the page -- a page authored
  // with more widgets than that wouldn't fail loudly, it would just lose
  // whichever widgets fall past the cap. Catching it here means an
  // over-cap page table is a build-time/test failure, not a silently
  // incomplete page discovered by noticing a missing row on screen.
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    char message[128];
    snprintf(message, sizeof(message), "page '%s': widget_count=%u exceeds PAGE_MAX_WIDGETS=%d",
             page.key, (unsigned)page.widget_count, PAGE_MAX_WIDGETS);
    TEST_ASSERT_TRUE_MESSAGE(page.widget_count <= PAGE_MAX_WIDGETS, message);
  }
}

static void test_swerve_uses_the_standard_grid_without_odometry_frequency(void) {
  const PageDescriptor *page = nullptr;
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    if (strcmp(kBuiltinPages[i].key, "Swerve") == 0) {
      page = &kBuiltinPages[i];
      break;
    }
  }

  TEST_ASSERT_NOT_NULL(page);
  TEST_ASSERT_EQUAL_INT(8, page->grid_cols);
  TEST_ASSERT_EQUAL_INT(4, page->grid_rows);
  TEST_ASSERT_EQUAL_INT(3, page->widget_count);

  const WidgetDescriptor &pose = page->widgets[0];
  const WidgetDescriptor &speeds = page->widgets[1];
  const WidgetDescriptor &diagram = page->widgets[2];
  TEST_ASSERT_EQUAL_STRING("@swerve/pose", pose.topic);
  TEST_ASSERT_EQUAL_STRING("@swerve/speeds", speeds.topic);
  TEST_ASSERT_EQUAL_STRING("@swerve/module_states", diagram.topic);
  TEST_ASSERT_TRUE(pose.col == 0 && pose.row == 0 && pose.col_span == 4 && pose.row_span == 2);
  TEST_ASSERT_TRUE(speeds.col == 0 && speeds.row == 2 && speeds.col_span == 4 &&
                   speeds.row_span == 2);
  TEST_ASSERT_TRUE(diagram.col == 4 && diagram.row == 0 && diagram.col_span == 4 &&
                   diagram.row_span == 4);

  TEST_ASSERT_EQUAL_INT(4, page->portrait_grid_cols);
  TEST_ASSERT_EQUAL_INT(8, page->portrait_grid_rows);
  TEST_ASSERT_EQUAL_INT(4, page->portrait_cells[2].row_span);
}

static void test_every_widget_cell_fits_inside_its_page_grid(void) {
  // mounted_page.cpp's mount() passes wd.col/row/col_span/row_span
  // straight to lv_obj_set_grid_cell() with NO bounds check against the
  // page's own grid_cols/grid_rows -- a widget placed (or spanning)
  // outside the grid isn't rejected, it just renders wherever LVGL's grid
  // layout puts an out-of-range cell (typically clipped or overlapping
  // the next page's would-be content). This is exactly the kind of
  // mistake that's invisible until that specific page is actually shown.
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t w = 0; w < widget_count; ++w) {
      const WidgetDescriptor &wd = page.widgets[w];
      char message[160];
      snprintf(message, sizeof(message),
               "page '%s' widget %u ('%s'): col=%u col_span=%u exceeds grid_cols=%u", page.key,
               (unsigned)w, wd.label != nullptr ? wd.label : "(null label)", (unsigned)wd.col,
               (unsigned)wd.col_span, (unsigned)page.grid_cols);
      TEST_ASSERT_TRUE_MESSAGE(
          wd.col_span >= 1 && static_cast<unsigned>(wd.col) + static_cast<unsigned>(wd.col_span) <=
                                  static_cast<unsigned>(page.grid_cols),
          message);

      snprintf(message, sizeof(message),
               "page '%s' widget %u ('%s'): row=%u row_span=%u exceeds grid_rows=%u", page.key,
               (unsigned)w, wd.label != nullptr ? wd.label : "(null label)", (unsigned)wd.row,
               (unsigned)wd.row_span, (unsigned)page.grid_rows);
      TEST_ASSERT_TRUE_MESSAGE(
          wd.row_span >= 1 && static_cast<unsigned>(wd.row) + static_cast<unsigned>(wd.row_span) <=
                                  static_cast<unsigned>(page.grid_rows),
          message);
    }
  }
}

static void test_no_two_widgets_on_the_same_page_overlap(void) {
  // Not something page_manager.cpp checks either -- two widgets
  // accidentally placed on the same cell (a copy-paste row/col mistake)
  // would just render on top of each other rather than fail to build.
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t a = 0; a < widget_count; ++a) {
      for (uint8_t b = a + 1; b < widget_count; ++b) {
        const WidgetDescriptor &wa = page.widgets[a];
        const WidgetDescriptor &wb = page.widgets[b];
        const bool col_overlap = wa.col < wb.col + wb.col_span && wb.col < wa.col + wa.col_span;
        const bool row_overlap = wa.row < wb.row + wb.row_span && wb.row < wa.row + wa.row_span;
        char message[160];
        snprintf(message, sizeof(message), "page '%s': widgets %u and %u overlap", page.key,
                 (unsigned)a, (unsigned)b);
        TEST_ASSERT_FALSE_MESSAGE(col_overlap && row_overlap, message);
      }
    }
  }
}

static void test_local_key_value_widgets_have_a_provider(void) {
  // LVPolledKeyValue::poll() calls provider_(...) unconditionally once
  // provider_ != nullptr is assumed true -- see lv_polled_key_value.cpp.
  // A kLocalKeyValue widget with WidgetDescriptor::provider left null
  // would only be caught the moment that page is first polled (a null
  // function pointer call), not at construction.
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t w = 0; w < widget_count; ++w) {
      const WidgetDescriptor &wd = page.widgets[w];
      if (wd.type != WidgetType::kLocalKeyValue) {
        continue;
      }
      char message[128];
      snprintf(message, sizeof(message),
               "page '%s' widget %u ('%s'): kLocalKeyValue with no provider", page.key, (unsigned)w,
               wd.label != nullptr ? wd.label : "(null label)");
      TEST_ASSERT_NOT_NULL_MESSAGE(wd.provider, message);
    }
  }
}

static void test_local_can_status_widgets_have_a_provider(void) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t w = 0; w < widget_count; ++w) {
      const WidgetDescriptor &wd = page.widgets[w];
      if (wd.type != WidgetType::kLocalCanStatus) {
        continue;
      }
      char message[128];
      snprintf(message, sizeof(message),
               "page '%s' widget %u ('%s'): kLocalCanStatus with no provider", page.key,
               (unsigned)w, wd.label != nullptr ? wd.label : "(null label)");
      TEST_ASSERT_NOT_NULL_MESSAGE(wd.can_status_provider, message);
    }
  }
}

static void test_local_channel_status_widgets_have_a_provider(void) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t w = 0; w < widget_count; ++w) {
      const WidgetDescriptor &wd = page.widgets[w];
      if (wd.type != WidgetType::kLocalChannelStatus) {
        continue;
      }
      char message[128];
      snprintf(message, sizeof(message),
               "page '%s' widget %u ('%s'): kLocalChannelStatus with no provider", page.key,
               (unsigned)w, wd.label != nullptr ? wd.label : "(null label)");
      TEST_ASSERT_NOT_NULL_MESSAGE(wd.channel_status_provider, message);
    }
  }
}

static void test_local_readout_widgets_have_a_provider(void) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t w = 0; w < widget_count; ++w) {
      const WidgetDescriptor &wd = page.widgets[w];
      if (wd.type != WidgetType::kLocalReadout) {
        continue;
      }
      char message[128];
      snprintf(message, sizeof(message),
               "page '%s' widget %u ('%s'): kLocalReadout with no provider", page.key, (unsigned)w,
               wd.label != nullptr ? wd.label : "(null label)");
      TEST_ASSERT_NOT_NULL_MESSAGE(wd.readout_provider, message);
    }
  }
}

static void test_control_word_bool_box_widgets_have_a_field_accessor(void) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t w = 0; w < widget_count; ++w) {
      const WidgetDescriptor &wd = page.widgets[w];
      if (wd.type != WidgetType::kNT4ControlWordBoolBox) {
        continue;
      }
      char message[128];
      snprintf(message, sizeof(message),
               "page '%s' widget %u ('%s'): kNT4ControlWordBoolBox with no control_word_field",
               page.key, (unsigned)w, wd.label != nullptr ? wd.label : "(null label)");
      TEST_ASSERT_NOT_NULL_MESSAGE(wd.control_word_field, message);
    }
  }
}

static void test_nt4_bound_widgets_have_a_topic(void) {
  // Every widget kind except kLocalKeyValue, kAlertsList and
  // kSafeAreaCalibration subscribes to WidgetDescriptor::topic (see
  // mounted_page.cpp's mount()) -- a null topic reaching
  // nt4_subscribe()/a widget constructor for one of these kinds is a
  // page-registry authoring mistake, not something the runtime guards
  // against. kAlertsList is the second exception: it reads from
  // src/alerts/alerts_hub.h's feed from the Systemcore hub, not NetworkTables, so it has no
  // topic at all by design -- same reason kLocalKeyValue doesn't.
  // kSafeAreaCalibration is the third: it's a static corner-bracket
  // overlay with nothing to subscribe to at all (see widgets/
  // lv_safe_area_calibration.h).
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t w = 0; w < widget_count; ++w) {
      const WidgetDescriptor &wd = page.widgets[w];
      // kAlertCount (a local card, like kAlertsList) and kNT4AutoSelectable (whose base path
      // is found at runtime and which subscribes it itself) have no topic by design.
      if (wd.type == WidgetType::kLocalKeyValue || wd.type == WidgetType::kLocalCanStatus ||
          wd.type == WidgetType::kLocalChannelStatus || wd.type == WidgetType::kLocalReadout ||
          wd.type == WidgetType::kAlertsList || wd.type == WidgetType::kAlertCount ||
          wd.type == WidgetType::kConnectionSplash || wd.type == WidgetType::kNT4AutoSelectable ||
          wd.type == WidgetType::kSafeAreaCalibration) {
        continue;
      }
      // A voltage / bandwidth bar or a flag that reads one of the board's own sources through a
      // provider names no topic (and subscribes nothing).
      if (wd.double_provider != nullptr || wd.bool_provider != nullptr) {
        continue;
      }
      char message[128];
      snprintf(message, sizeof(message), "page '%s' widget %u: NT4-bound widget type with no topic",
               page.key, (unsigned)w);
      TEST_ASSERT_NOT_NULL_MESSAGE(wd.topic, message);
    }
  }
}

static void test_every_portrait_layout_fits_its_grid_without_overlap(void) {
  // A page's optional portrait layout (PageDescriptor::portrait_cells) is
  // placed by the same unchecked lv_obj_set_grid_cell() call as its
  // landscape one, and only on a rotated display -- the least likely
  // layout to get looked at. Same invariants as the landscape tests above.
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    if (page.portrait_cells == nullptr) {
      continue;
    }
    char message[160];
    snprintf(message, sizeof(message), "page '%s': portrait grid %ux%u", page.key,
             (unsigned)page.portrait_grid_cols, (unsigned)page.portrait_grid_rows);
    TEST_ASSERT_TRUE_MESSAGE(
        page.portrait_grid_cols >= 1 && page.portrait_grid_cols <= PAGE_MANAGER_MAX_GRID_COLS &&
            page.portrait_grid_rows >= 1 && page.portrait_grid_rows <= PAGE_MANAGER_MAX_GRID_ROWS,
        message);
    const uint8_t widget_count =
        page.widget_count < PAGE_MAX_WIDGETS ? page.widget_count : PAGE_MAX_WIDGETS;
    for (uint8_t a = 0; a < widget_count; ++a) {
      const GridCell &ca = page.portrait_cells[a];
      snprintf(message, sizeof(message), "page '%s' portrait cell %u is outside its grid", page.key,
               (unsigned)a);
      TEST_ASSERT_TRUE_MESSAGE(ca.col_span >= 1 && ca.row_span >= 1 &&
                                   ca.col + ca.col_span <= page.portrait_grid_cols &&
                                   ca.row + ca.row_span <= page.portrait_grid_rows,
                               message);
      for (uint8_t b = a + 1; b < widget_count; ++b) {
        const GridCell &cb = page.portrait_cells[b];
        const bool col_overlap = ca.col < cb.col + cb.col_span && cb.col < ca.col + ca.col_span;
        const bool row_overlap = ca.row < cb.row + cb.row_span && cb.row < ca.row + ca.row_span;
        snprintf(message, sizeof(message), "page '%s': portrait cells %u and %u overlap", page.key,
                 (unsigned)a, (unsigned)b);
        TEST_ASSERT_FALSE_MESSAGE(col_overlap && row_overlap, message);
      }
    }
  }
}

static void test_page_keys_are_unique(void) {
  // swipe_tiers_find() (pages/swipe_tiers.cpp) returns the FIRST match by strcmp --
  // a duplicate key would make the second page with that key permanently
  // unreachable, silently, with no error anywhere.
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    for (size_t j = i + 1; j < kBuiltinPageCount; ++j) {
      char message[128];
      snprintf(message, sizeof(message), "pages %zu and %zu share the key '%s'", i, j,
               kBuiltinPages[i].key);
      TEST_ASSERT_NOT_EQUAL_MESSAGE(0, strcmp(kBuiltinPages[i].key, kBuiltinPages[j].key), message);
    }
  }
}

// Exactly the pages that must never be swipe targets are hidden: the System menu's
// diagnostics page, the calibration bench tool, and the connecting splash.
// Hiding is a flag on the page now (PageDescriptor::hidden), so a renamed key
// can no longer put a page in the swipe carousel by accident -- but a flag
// dropped from the table could, which is what this guards.
// BEHAVIOR: PAGE-013
static void test_exactly_the_hidden_builtin_pages_are_hidden(void) {
  const char *const kHiddenKeys[] = {PAGE_KEY_DIAGNOSTICS, PAGE_KEY_CALIBRATION,
                                     PAGE_KEY_CONNECTING};
  size_t hidden_found = 0;
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    bool should_hide = false;
    for (const char *key : kHiddenKeys) {
      should_hide = should_hide || strcmp(kBuiltinPages[i].key, key) == 0;
    }
    TEST_ASSERT_EQUAL_MESSAGE(should_hide, kBuiltinPages[i].hidden, kBuiltinPages[i].key);
    hidden_found += should_hide ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_size_t_MESSAGE(3, hidden_found, "a hidden built-in page is missing or renamed");
}

static const PageDescriptor *find_page(const char *key) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    if (strcmp(kBuiltinPages[i].key, key) == 0) {
      return &kBuiltinPages[i];
    }
  }
  return nullptr;
}

// Every cell of a cols x rows grid covered by exactly one of `count` cells.
template <typename Cell>
static void assert_cells_tile_the_grid(const char *page, const char *orientation, const Cell *cells,
                                       uint8_t count, uint8_t cols, uint8_t rows) {
  for (uint8_t row = 0; row < rows; ++row) {
    for (uint8_t col = 0; col < cols; ++col) {
      int covering = 0;
      for (uint8_t i = 0; i < count; ++i) {
        if (col >= cells[i].col && col < cells[i].col + cells[i].col_span && row >= cells[i].row &&
            row < cells[i].row + cells[i].row_span) {
          ++covering;
        }
      }
      char message[160];
      snprintf(message, sizeof(message),
               "%s (%s): grid cell col %u row %u is covered by %d widgets", page, orientation,
               (unsigned)col, (unsigned)row, covering);
      TEST_ASSERT_EQUAL_INT_MESSAGE(1, covering, message);
    }
  }
}

// BEHAVIOR: PAGE-018
static void test_radio_and_system_use_the_standard_grid_and_fill_it_in_both_orientations(void) {
  const char *const keys[] = {"Radio", "System"};
  for (const char *key : keys) {
    const PageDescriptor *page = find_page(key);
    TEST_ASSERT_NOT_NULL_MESSAGE(page, key);
    TEST_ASSERT_EQUAL_INT_MESSAGE(8, page->grid_cols, key);
    TEST_ASSERT_EQUAL_INT_MESSAGE(4, page->grid_rows, key);
    TEST_ASSERT_EQUAL_INT_MESSAGE(4, page->portrait_grid_cols, key);
    TEST_ASSERT_EQUAL_INT_MESSAGE(8, page->portrait_grid_rows, key);
    TEST_ASSERT_NOT_NULL_MESSAGE(page->portrait_cells, key);

    // Landscape: the widgets' own cells; portrait: portrait_cells. Both tile
    // the whole grid -- no gap, no overlap -- so the page uses all the screen.
    assert_cells_tile_the_grid(key, "landscape", page->widgets, page->widget_count, page->grid_cols,
                               page->grid_rows);
    assert_cells_tile_the_grid(key, "portrait", page->portrait_cells, page->widget_count,
                               page->portrait_grid_cols, page->portrait_grid_rows);
  }
}

// BEHAVIOR: PAGE-040
static void test_pre_match_is_the_default_page_first_after_diagnostics_and_fills_the_grid(void) {
  TEST_ASSERT_EQUAL_STRING("Pre-Match", PAGE_MANAGER_DEFAULT_PAGE_KEY);
  TEST_ASSERT_TRUE(kBuiltinPageCount > 2);
  TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_DIAGNOSTICS_PAGE_KEY, kBuiltinPages[0].key);
  TEST_ASSERT_EQUAL_STRING_MESSAGE("Pre-Match", kBuiltinPages[1].key,
                                   "Pre-Match must be the first swipe target");

  const PageDescriptor *page = find_page("Pre-Match");
  TEST_ASSERT_NOT_NULL(page);
  TEST_ASSERT_EQUAL_INT(8, page->grid_cols);
  TEST_ASSERT_EQUAL_INT(4, page->grid_rows);
  TEST_ASSERT_EQUAL_INT(4, page->portrait_grid_cols);
  TEST_ASSERT_EQUAL_INT(8, page->portrait_grid_rows);
  TEST_ASSERT_NOT_NULL(page->portrait_cells);
  assert_cells_tile_the_grid("Pre-Match", "landscape", page->widgets, page->widget_count,
                             page->grid_cols, page->grid_rows);
  assert_cells_tile_the_grid("Pre-Match", "portrait", page->portrait_cells, page->widget_count,
                             page->portrait_grid_cols, page->portrait_grid_rows);

  // The selectable, then the three boxes, then the count -- in that order.
  TEST_ASSERT_EQUAL_UINT8(5, page->widget_count);
  TEST_ASSERT_TRUE(page->widgets[0].type == WidgetType::kNT4AutoSelectable);
  TEST_ASSERT_TRUE(page->widgets[1].type == WidgetType::kNT4BooleanBox);
  TEST_ASSERT_TRUE(page->widgets[2].type == WidgetType::kNT4ControlWordBoolBox);
  TEST_ASSERT_TRUE(page->widgets[3].type == WidgetType::kNT4ControlWordBoolBox);
  TEST_ASSERT_TRUE(page->widgets[4].type == WidgetType::kAlertCount);
  TEST_ASSERT_NULL(page->widgets[1].topic);  // read from the hub directly
  TEST_ASSERT_TRUE(page->widgets[1].bool_provider == systemcore_diag_provide_code_running);
  TEST_ASSERT_EQUAL_STRING("Code Running", page->widgets[1].label);
  TEST_ASSERT_EQUAL_STRING("DS Link", page->widgets[2].label);
  TEST_ASSERT_EQUAL_STRING("FMS Link", page->widgets[3].label);
  TEST_ASSERT_EQUAL_STRING("Alert Count", page->widgets[4].label);
  // DS Link and FMS Link read different bits of the same ControlWord topic.
  TEST_ASSERT_EQUAL_STRING("/DriverStation/ControlWord", page->widgets[2].topic);
  TEST_ASSERT_EQUAL_STRING("/DriverStation/ControlWord", page->widgets[3].topic);
  TEST_ASSERT_TRUE(page->widgets[2].control_word_field != page->widgets[3].control_word_field);
}

static void test_only_the_systems_os_and_faults_rows_and_the_diagnostics_rows_are_allowed_to_wrap(
    void) {
  // A wrapping value grows past one line, so every other row keeps the
  // truncating default: it must stay one line tall to fit the grid. The diagnostics
  // page is the other exception: its cells are sized for wrapped 14 px text (see
  // PAGE-021).
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    for (uint8_t w = 0; w < page.widget_count; ++w) {
      const WidgetDescriptor &widget = page.widgets[w];
      if (!widget.wrap_value) {
        continue;
      }
      char message[128];
      snprintf(message, sizeof(message), "%s/%s sets wrap_value", page.key, widget.label);
      TEST_ASSERT_TRUE_MESSAGE(
          (strcmp(page.key, "System") == 0 &&
           (strcmp(widget.label, "Faults") == 0 || strcmp(widget.label, "OS") == 0)) ||
              // Factory's AP row (IP, SSID suffix, AP password) is two lines tall in portrait.
              (strcmp(page.key, "Factory") == 0 && strcmp(widget.label, "AP") == 0) ||
              strcmp(page.key, "diagnostics") == 0,
          message);
      TEST_ASSERT_TRUE_MESSAGE(widget.type == WidgetType::kLocalKeyValue, message);
    }
  }
}

// BEHAVIOR: CONN-001
static void test_the_connecting_page_is_registered_as_one_full_page_splash(void) {
  TEST_ASSERT_EQUAL_STRING("Connecting", PAGE_MANAGER_CONNECTING_PAGE_KEY);
  const PageDescriptor *page = find_page(PAGE_MANAGER_CONNECTING_PAGE_KEY);
  TEST_ASSERT_NOT_NULL(page);
  TEST_ASSERT_EQUAL_UINT8(1, page->grid_cols);
  TEST_ASSERT_EQUAL_UINT8(1, page->grid_rows);
  TEST_ASSERT_EQUAL_UINT8(1, page->widget_count);
  TEST_ASSERT_TRUE(page->widgets[0].type == WidgetType::kConnectionSplash);
  TEST_ASSERT_NULL_MESSAGE(page->widgets[0].topic, "the splash must not take a subscription slot");
}

// The diagnostics page's rows: the firmware version and uptime lead (what a person opening it
// wants first), the link state follows, and the rows dropped to make room stay gone.
// BEHAVIOR: DEVST-001
static void test_the_diagnostics_page_leads_with_the_firmware_version_and_uptime(void) {
  const PageDescriptor *page = find_page("diagnostics");
  TEST_ASSERT_NOT_NULL(page);
  static const char *const kExpected[] = {"Firmware",     "Uptime",          "ID / USB IP",
                                          "NT4 Status",   "NT4 Diagnostics", "Network",
                                          "Alerts Status"};
  TEST_ASSERT_EQUAL_UINT8(sizeof(kExpected) / sizeof(kExpected[0]), page->widget_count);
  for (uint8_t i = 0; i < page->widget_count; ++i) {
    TEST_ASSERT_EQUAL_STRING(kExpected[i], page->widgets[i].label);
    TEST_ASSERT_TRUE(page->widgets[i].type == WidgetType::kLocalKeyValue);
    TEST_ASSERT_NOT_NULL(page->widgets[i].provider);
    TEST_ASSERT_EQUAL_UINT8(i, page->widgets[i].row);  // one column, one row each, in order
  }
  // Portrait: every row has a cell, the NT4 counters two rows tall, all eight rows used.
  TEST_ASSERT_NOT_NULL(page->portrait_cells);
  TEST_ASSERT_EQUAL_UINT8(8, page->portrait_grid_rows);
  TEST_ASSERT_EQUAL_UINT8(2, page->portrait_cells[4].row_span);
}

// The page indicator draws one dot per swipe target in a tier, up to kMaxDots; past that it spreads the dots and
// a swipe can change the page name without moving the lit dot. The built-in row must never be that long.
void test_every_built_in_swipe_target_has_its_own_indicator_dot() {
  size_t targets = 0;
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    targets += kBuiltinPages[i].hidden ? 0 : 1;
  }
  TEST_ASSERT_LESS_OR_EQUAL_UINT(lv_page_indicator::kMaxDots, targets);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_every_built_in_swipe_target_has_its_own_indicator_dot);
  RUN_TEST(test_every_page_grid_size_is_within_manager_limits);
  RUN_TEST(test_every_page_widget_count_is_within_the_hard_cap);
  RUN_TEST(test_swerve_uses_the_standard_grid_without_odometry_frequency);
  RUN_TEST(test_every_widget_cell_fits_inside_its_page_grid);
  RUN_TEST(test_no_two_widgets_on_the_same_page_overlap);
  RUN_TEST(test_local_key_value_widgets_have_a_provider);
  RUN_TEST(test_local_can_status_widgets_have_a_provider);
  RUN_TEST(test_local_channel_status_widgets_have_a_provider);
  RUN_TEST(test_local_readout_widgets_have_a_provider);
  RUN_TEST(test_control_word_bool_box_widgets_have_a_field_accessor);
  RUN_TEST(test_nt4_bound_widgets_have_a_topic);
  RUN_TEST(test_every_portrait_layout_fits_its_grid_without_overlap);
  RUN_TEST(test_page_keys_are_unique);
  RUN_TEST(test_the_connecting_page_is_registered_as_one_full_page_splash);
  RUN_TEST(test_the_diagnostics_page_leads_with_the_firmware_version_and_uptime);
  RUN_TEST(test_exactly_the_hidden_builtin_pages_are_hidden);
  RUN_TEST(test_pre_match_is_the_default_page_first_after_diagnostics_and_fills_the_grid);
  RUN_TEST(test_radio_and_system_use_the_standard_grid_and_fill_it_in_both_orientations);
  RUN_TEST(test_only_the_systems_os_and_faults_rows_and_the_diagnostics_rows_are_allowed_to_wrap);
  return UNITY_END();
}
