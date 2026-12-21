#include "lv_theme_canary.h"

namespace lv_theme_canary {

// Global styles struct and built flag
Styles g_styles;
bool g_styles_built = false;

// Build all shared theme styles once, on first access
void build_styles() {
  if (g_styles_built)
    return;
  g_styles_built = true;

  // Screen/root background
  {
    lv_style_t &s = g_styles.screen;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, background());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // LVKeyValue's key label
  {
    lv_style_t &s = g_styles.key;
    lv_style_init(&s);
    lv_style_set_text_color(&s, text_secondary());
    lv_style_set_text_font(&s, font_normal());
  }

  // LVKeyValue's value label, default/neutral state
  {
    lv_style_t &s = g_styles.value;
    lv_style_init(&s);
    lv_style_set_text_color(&s, text_primary());
    lv_style_set_text_font(&s, font_prominent());
  }

  // value_true_style: boolean true/good state
  {
    lv_style_t &s = g_styles.value_true;
    lv_style_init(&s);
    lv_style_set_text_color(&s, accent());
  }

  // value_false_style: boolean false/inactive state
  {
    lv_style_t &s = g_styles.value_false;
    lv_style_init(&s);
    lv_style_set_text_color(&s, danger());
  }

  // value_warning_style: third overlay for caution state
  {
    lv_style_t &s = g_styles.value_warning;
    lv_style_init(&s);
    lv_style_set_text_color(&s, warning());
  }

  // The selected option state: selectable picker row, button group button when selected
  {
    lv_style_t &s = g_styles.selected;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, accent_dark());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
    lv_style_set_text_color(&s, text_on_accent_dark());
  }

  // The ~120 ms tap flash on a selectable or button group
  {
    lv_style_t &s = g_styles.flash;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, accent());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
    lv_style_set_text_color(&s, background());
  }

  // The unconfirmed state: our own choice sent but not yet confirmed by the server
  {
    lv_style_t &s = g_styles.unconfirmed;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, surface());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
    lv_style_set_text_color(&s, warning());
  }

  // The command button running state background only
  {
    lv_style_t &s = g_styles.accent_dark_fill;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, accent_dark());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
    lv_style_set_text_color(&s, text_on_accent_dark());
  }

  // The button group's selected button border color only
  {
    lv_style_t &s = g_styles.selected_border;
    lv_style_init(&s);
    lv_style_set_border_color(&s, accent_dark());
  }

  // The button group's flashed button border color only
  {
    lv_style_t &s = g_styles.flash_border;
    lv_style_init(&s);
    lv_style_set_border_color(&s, accent());
  }

  // Accent-colored fill (background)
  {
    lv_style_t &s = g_styles.accent_fill;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, accent());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // Divider-colored fill (background)
  {
    lv_style_t &s = g_styles.divider_fill;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, divider());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // Warning-colored fill (background)
  {
    lv_style_t &s = g_styles.warning_fill;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, warning());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // Danger-colored fill (background)
  {
    lv_style_t &s = g_styles.danger_fill;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, danger());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // Text secondary color for "metadata" text
  {
    lv_style_t &s = g_styles.text_secondary;
    lv_style_init(&s);
    lv_style_set_text_color(&s, text_secondary());
  }

  // The "empty"/background portion of an lv_bar
  {
    lv_style_t &s = g_styles.bar_track;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, divider());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // The grab handle of a slider / the thumb of a switch
  {
    lv_style_t &s = g_styles.knob;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, text_primary());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
  }

  // The "empty"/background arc of an lv_arc
  {
    lv_style_t &s = g_styles.arc_track;
    lv_style_init(&s);
    lv_style_set_arc_color(&s, divider());
    lv_style_set_arc_width(&s, 8);
  }

  // The accent-colored indicator arc (LVRadialGauge's value arc, the connecting spinner)
  {
    lv_style_t &s = g_styles.accent_arc;
    lv_style_init(&s);
    lv_style_set_arc_color(&s, accent());
    lv_style_set_arc_width(&s, 8);
  }

  // A raised panel background (card)
  {
    lv_style_t &s = g_styles.card;
    lv_style_init(&s);
    lv_style_set_bg_color(&s, surface());
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
    lv_style_set_radius(&s, 6);
    lv_style_set_pad_all(&s, 3);
  }

  // A flat, square lv_led
  {
    lv_style_t &s = g_styles.led;
    lv_style_init(&s);
    lv_style_set_radius(&s, 0);
    lv_style_set_bg_opa(&s, LV_OPA_COVER);
    lv_style_set_bg_grad_dir(&s, LV_GRAD_DIR_NONE);
    lv_style_set_border_width(&s, 0);
    lv_style_set_outline_width(&s, 0);
    lv_style_set_shadow_width(&s, 0);
  }
}

}  // namespace lv_theme_canary
