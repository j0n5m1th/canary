#include "accent/accent_color_apply.h"

#include "debug_log.h"
#include "widgets/lv_theme_canary.h"

void accent_color_apply(uint32_t rgb) {
  lv_theme_canary::apply_accent(rgb);
  debug_log_linef("[Accent] color set to #%06lx\n", (unsigned long)rgb);
}
