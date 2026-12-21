// The alerts table's adapters for the two alerts widgets -- see alerts_providers.h.
// Its own cold (flash-resident) translation unit, so linking the table into a
// page never drags widget code into the SRAM-resident page manager.

#include "alerts_providers.h"

#include "widgets/nothrow_new.h"

#include "alerts_table.h"

namespace {

// The table keeps levels as unvalidated path ints (alerts_table.h): the three
// named values map to the widget's own severity vocabulary, and everything
// else -- including the table's -1 "no PATH yet" -- is what the widget shows
// as "?" in the plain secondary tone.
LVAlertsListLevel map_level(int level) {
  switch (level) {
    case ALERTS_LEVEL_HIGH:
      return LVAlertsListLevel::kHigh;
    case ALERTS_LEVEL_MEDIUM:
      return LVAlertsListLevel::kMedium;
    case ALERTS_LEVEL_LOW:
      return LVAlertsListLevel::kLow;
    default:
      return LVAlertsListLevel::kUnknown;
  }
}

}  // namespace

size_t alerts_provide_list_rows(LVAlertsListRow *out, size_t max) {
  if (out == nullptr || max == 0) {
    return 0;  // Same tolerance as alerts_table_select_active_borrowed's.
  }
  // Borrowed entries, not copies: the widget consumes each row inside its
  // poll(), and both the hub feed and this run on the main loop, so nothing
  // can change the table underneath the pointers while they're in use.
  const alerts_entry_t *entries[ALERTS_MAX_ENTRIES];
  const size_t count = alerts_table_select_active_borrowed(entries, max);
  for (size_t i = 0; i < count; ++i) {
    out[i].level = map_level(entries[i]->level);
    out[i].id = entries[i]->id;  // borrowed, valid through the widget's poll()
    out[i].text = entries[i]->text;
  }
  return count;
}

size_t alerts_provide_active_count() {
  return alerts_table_active_count();
}

LVAlertsList *alerts_list_create(lv_obj_t *parent) {
  return new (kNoThrow) LVAlertsList(parent, &alerts_provide_list_rows);
}

LVAlertCount *alerts_count_create(lv_obj_t *parent, const char *key,
                                  LVAlertCount::TapCallback on_tap) {
  return new (kNoThrow) LVAlertCount(parent, key, on_tap, &alerts_provide_active_count);
}
