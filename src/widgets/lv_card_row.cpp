#include "widgets/lv_card_row.h"

#include "widgets/lv_theme_canary.h"

namespace lv_card_row {

Row create(lv_obj_t *parent, const char *key) {
  Row row;

  row.root = lv_obj_create(parent);

  // Remove default LVGL object styling.
  lv_obj_remove_style_all(row.root);

  // Same raised card every other widget on the dashboard uses (see
  // lv_theme_canary::card_style()) -- gives every row a consistent
  // look and a clear visual boundary versus its neighbors.
  lv_obj_add_style(row.root, &lv_theme_canary::card_style(), 0);

  row.key_label = lv_label_create(row.root);
  lv_label_set_text(row.key_label, key != nullptr ? key : "");
  lv_obj_add_style(row.key_label, &lv_theme_canary::key_style(), 0);

  return row;
}

void apply_row(lv_obj_t *root) {
  lv_obj_set_flex_flow(root, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(root, 6, 0);

  // Let the container size itself around its contents.
  lv_obj_set_size(root, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
}

}  // namespace lv_card_row
