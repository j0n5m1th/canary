#pragma once

#include "lvgl.h"

#include "widgets/lv_alert_count.h"
#include "widgets/lv_alerts_list.h"

// The page wiring's seam between the alerts table (alerts_table.h) and the two
// widgets that show it. The widgets know only their own plain row/count types
// (widgets/lv_alerts_list.h, widgets/lv_alert_count.h); adapting the table's
// entries to them is this package's job, the way systemcore_diag's providers
// hand the Overview page its CAN status -- so page_manager.cpp (SRAM) just
// calls the cold factories below, and nothing under src/widgets/ names a
// domain header.

// Rows for the "Alerts" page's LVAlertsList, active-first and most severe first
// (the ordering stays alerts_table.c's, borrowed straight from the table).
size_t alerts_provide_list_rows(LVAlertsListRow *out, size_t max);

// The Pre-Match page's "Alert Count" value: how many entries are active.
size_t alerts_provide_active_count();

// Built in this cold (flash-resident) translation unit, apart from the
// SRAM-resident page manager, the way auto_selectable_widget_create() is
// (see CLAUDE.md on SRAM headroom): they bind the providers above.
LVAlertsList *alerts_list_create(lv_obj_t *parent);
LVAlertCount *alerts_count_create(lv_obj_t *parent, const char *key,
                                  LVAlertCount::TapCallback on_tap);
