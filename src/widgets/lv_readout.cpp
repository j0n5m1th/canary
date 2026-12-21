#include "widgets/lv_readout.h"

#include <cstring>

#include "widgets/lv_theme_canary.h"

namespace {

constexpr char kEmptyText[] = "--";
constexpr int32_t kLabelValueGapPx = 6;  // least space between a row's label and its value

// A theme style's text color, read at draw time: the style is the one place a theme color lives, and it
// follows an accent change on its own.
lv_color_t style_text_color(lv_style_t &style, lv_color_t fallback) {
  lv_style_value_t value;
  return lv_style_get_prop(&style, LV_STYLE_TEXT_COLOR, &value) == LV_STYLE_RES_FOUND ? value.color
                                                                                      : fallback;
}

lv_color_t value_color(uint8_t level) {
  using namespace lv_theme_canary;
  switch (level) {
    case READOUT_GOOD:
      return style_text_color(value_true_style(), lv_color_white());
    case READOUT_WARN:
      return style_text_color(value_warning_style(), lv_color_white());
    case READOUT_FAULT:
      return style_text_color(value_false_style(), lv_color_white());
    case READOUT_PENDING:
      return style_text_color(text_secondary_style(), lv_color_white());
    default:
      return style_text_color(value_style(), lv_color_white());
  }
}

// The width in px of the first `length` bytes of `text` (one line; the text is ASCII, at most 40 bytes).
int32_t text_width(const char *text, size_t length, const lv_font_t *font) {
  char copy[48];
  if (length >= sizeof(copy)) {
    length = sizeof(copy) - 1;
  }
  std::memcpy(copy, text, length);
  copy[length] = '\0';
  lv_point_t size;
  lv_text_get_size(&size, copy, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
  return size.x;
}

// How many leading bytes of `text` fit in max_w px.
size_t chars_that_fit(const char *text, const lv_font_t *font, int32_t max_w) {
  size_t n = std::strlen(text);
  while (n > 0 && text_width(text, n, font) > max_w) {
    --n;
  }
  return n;
}

// Draws `text` (the first `length` bytes) on one line, left edge at x or right edge at x.
void draw_text(lv_layer_t *layer, const char *text, size_t length, const lv_font_t *font,
               lv_color_t color, int32_t x, int32_t y, bool right_aligned) {
  if (length == 0) {
    return;
  }
  const int32_t width = text_width(text, length, font);
  lv_draw_label_dsc_t dsc;
  lv_draw_label_dsc_init(&dsc);
  dsc.text = text;  // valid while the card lives: it points into the reading the card holds
  dsc.text_length = static_cast<uint32_t>(length);
  dsc.font = font;
  dsc.color = color;
  dsc.flag = LV_TEXT_FLAG_EXPAND;  // never wrap onto a second line over the next row
  lv_area_t area;
  area.x1 = right_aligned ? x - width + 1 : x;
  area.x2 = area.x1 + width - 1;
  area.y1 = y;
  area.y2 = y + font->line_height - 1;
  lv_draw_label(layer, &dsc, &area);
}

}  // namespace

LVReadout::LVReadout(lv_obj_t *parent, const char *title, readout_provider_t provider)
    : provider_(provider) {
  if (title != nullptr) {
    std::strncpy(title_, title, kTitleMax - 1);
  }
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(root_, on_draw, LV_EVENT_DRAW_MAIN_END, this);
  poll();
}

LVReadout::~LVReadout() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);
  }
}

lv_obj_t *LVReadout::object() const {
  return root_;
}

void LVReadout::poll() {
  if (!rate_limiter_.ready(lv_tick_get())) {
    return;
  }
  readout_t next{};
  if (provider_ == nullptr || !provider_(&next)) {
    next = {};
  }
  if (next.count > READOUT_MAX_ROWS) {
    next.count = READOUT_MAX_ROWS;
  }
  if (std::memcmp(&next, &reading_, sizeof(next)) == 0) {
    return;
  }
  reading_ = next;
  lv_obj_invalidate(root_);
}

LVReadout::Geometry LVReadout::geometry() const {
  Geometry g;
  lv_obj_get_coords(root_, &g.inner);
  g.inner.x1 += lv_readout::kCardPadPx;
  g.inner.y1 += lv_readout::kCardPadPx;
  g.inner.x2 -= lv_readout::kCardPadPx;
  g.inner.y2 -= lv_readout::kCardPadPx;
  // The large font is for a card wide enough to hold its widest row (a label and its value) in it.
  const int32_t inner_w = g.inner.x2 - g.inner.x1 + 1;
  bool large_fits = true;
  for (size_t i = 0; i < reading_.count && large_fits; ++i) {
    const readout_row_t &row = reading_.row[i];
    const lv_font_t *large = lv_theme_canary::font_normal();
    large_fits = text_width(row.label, std::strlen(row.label), large) + kLabelValueGapPx +
                     text_width(row.value, std::strlen(row.value), large) <=
                 inner_w;
  }
  g.plan = lv_readout::plan_layout(lv_obj_get_width(root_), lv_obj_get_height(root_),
                                   reading_.count, large_fits);
  const bool has_title = g.plan.title && title_[0] != '\0';
  const int32_t line = g.plan.rows_small ? lv_readout::kSmallLinePx : lv_readout::kLargeLinePx;
  g.row_pitch = line + lv_readout::kRowGapPx;
  // The title and the rows are one block, centered in the card.
  const int32_t title_h = has_title ? lv_readout::kSmallLinePx + lv_readout::kTitleGapPx : 0;
  const int32_t block = title_h + lv_readout::rows_height(g.plan.visible_rows, line);
  const int32_t spare = (g.inner.y2 - g.inner.y1 + 1) - block;
  g.first_row_y = g.inner.y1 + (spare > 0 ? spare / 2 : 0) + title_h;
  return g;
}

lv_readout::Plan LVReadout::plan() const {
  return geometry().plan;
}

bool LVReadout::title_shown() const {
  return geometry().plan.title && title_[0] != '\0';
}

bool LVReadout::row_area(size_t index, lv_area_t *out) const {
  const Geometry g = geometry();
  if (index >= g.plan.visible_rows || out == nullptr) {
    return false;
  }
  const int32_t line = g.plan.rows_small ? lv_readout::kSmallLinePx : lv_readout::kLargeLinePx;
  out->x1 = g.inner.x1;
  out->x2 = g.inner.x2;
  out->y1 = g.first_row_y + static_cast<int32_t>(index) * g.row_pitch;
  out->y2 = out->y1 + line - 1;
  return true;
}

void LVReadout::on_draw(lv_event_t *event) {
  static_cast<const LVReadout *>(lv_event_get_user_data(event))->draw(event);
}

// Runs once per render strip (the clip area is the strip), so only the rows that touch it are drawn.
void LVReadout::draw(lv_event_t *event) const {
  lv_layer_t *layer = lv_event_get_layer(event);
  const lv_area_t &clip = layer->_clip_area;
  const Geometry g = geometry();
  const int32_t inner_w = g.inner.x2 - g.inner.x1 + 1;

  const lv_font_t *small = lv_theme_canary::font_small();
  const lv_color_t key_color = style_text_color(lv_theme_canary::key_style(), lv_color_white());
  const bool has_title = g.plan.title && title_[0] != '\0';

  if (reading_.count == 0) {
    // Nothing heard yet: the title where it will be, and dashes in the space under it.
    int32_t top = g.inner.y1;
    if (has_title) {
      draw_text(layer, title_, chars_that_fit(title_, small, inner_w), small, key_color, g.inner.x1,
                top, false);
      top += lv_readout::kSmallLinePx + lv_readout::kTitleGapPx;
    }
    const lv_font_t *font = lv_theme_canary::font_normal();
    const int32_t y = top + ((g.inner.y2 - top + 1) - font->line_height) / 2;
    const int32_t width = text_width(kEmptyText, sizeof(kEmptyText) - 1, font);
    draw_text(layer, kEmptyText, sizeof(kEmptyText) - 1, font,
              style_text_color(lv_theme_canary::text_secondary_style(), lv_color_white()),
              g.inner.x1 + (inner_w - width) / 2, y, false);
    return;
  }

  const lv_font_t *row_font = g.plan.rows_small ? small : lv_theme_canary::font_normal();

  if (has_title) {
    const int32_t y = g.first_row_y - lv_readout::kTitleGapPx - lv_readout::kSmallLinePx;
    if (y <= clip.y2 && y + small->line_height > clip.y1) {
      draw_text(layer, title_, chars_that_fit(title_, small, inner_w), small, key_color, g.inner.x1,
                y, false);
    }
  }

  for (size_t i = 0; i < g.plan.visible_rows; ++i) {
    const int32_t y = g.first_row_y + static_cast<int32_t>(i) * g.row_pitch;
    if (y > clip.y2 || y + row_font->line_height <= clip.y1) {
      continue;
    }
    const readout_row_t &row = reading_.row[i];
    const size_t value_len = std::strlen(row.value);
    const int32_t value_w = text_width(row.value, value_len, row_font);
    draw_text(layer, row.value, value_len, row_font, value_color(row.level), g.inner.x2, y, true);
    const int32_t label_room = inner_w - value_w - kLabelValueGapPx;
    draw_text(layer, row.label, chars_that_fit(row.label, row_font, label_room), row_font,
              key_color, g.inner.x1, y, false);
  }
}
