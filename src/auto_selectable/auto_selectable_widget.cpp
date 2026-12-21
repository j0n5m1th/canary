#include "auto_selectable/auto_selectable_widget.h"

#include "widgets/nothrow_new.h"

#include "nt4_widgets/nt4_selectable.h"
#include "auto_selectable/auto_selectable_discovery.h"
#include "widgets/lv_polled_key_value.h"

AutoSelectableWidget auto_selectable_widget_create(lv_obj_t *parent, const char *label) {
  const char *base = auto_selectable_base();
  if (base != nullptr) {
    return {new (kNoThrow) NT4Selectable(parent, label, base), nullptr};
  }
  return {nullptr, new (kNoThrow) LVPolledKeyValue(parent, label, auto_selectable_provide_status)};
}
