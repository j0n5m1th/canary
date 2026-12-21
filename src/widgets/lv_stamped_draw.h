#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "lvgl.h"

namespace lv_stamped_draw {

// Internal linkage keeps each widget's draw code in its existing object file;
// the swerve object's SRAM placement must not depend on a shared flash helper.
struct Point {
  float x;
  float y;
};

static bool outside_clip(const lv_layer_t *layer, const lv_area_t &area) {
  const lv_area_t &clip = layer->_clip_area;
  return area.x2 < clip.x1 || area.x1 > clip.x2 || area.y2 < clip.y1 || area.y1 > clip.y2;
}

#ifdef CANARY_PROMO_SMOOTH_LINES
// Promo-video build only (tools/promo, never the firmware): the real stamped drawing below is chosen for
// on-device cost and looks fine at the panel's ~300 ppi, but a video zooms it 4-6x and the square stamps show.
// Same signatures, drawn with LVGL's antialiased line and triangle instead.
static void draw_thick_line(lv_layer_t *layer, Point a, Point b, float width, lv_color_t color) {
  lv_draw_line_dsc_t dsc;
  lv_draw_line_dsc_init(&dsc);
  dsc.color = color;
  dsc.width = std::max<int32_t>(1, static_cast<int32_t>(std::lround(width)));
  dsc.p1.x = a.x;
  dsc.p1.y = a.y;
  dsc.p2.x = b.x;
  dsc.p2.y = b.y;
  dsc.round_start = 1;
  dsc.round_end = 1;
  lv_draw_line(layer, &dsc);
}

static void fill_triangle(lv_layer_t *layer, Point p0, Point p1, Point p2, lv_color_t color) {
  lv_draw_triangle_dsc_t dsc;
  lv_draw_triangle_dsc_init(&dsc);
  dsc.color = color;
  dsc.opa = LV_OPA_COVER;
  dsc.p[0].x = p0.x;
  dsc.p[0].y = p0.y;
  dsc.p[1].x = p1.x;
  dsc.p[1].y = p1.y;
  dsc.p[2].x = p2.x;
  dsc.p[2].y = p2.y;
  lv_draw_triangle(layer, &dsc);
}
#else  // the firmware's stamped drawing

// LVGL invokes custom drawing once per horizontal strip. Avoid queueing rect
// tasks that its clipper would discard anyway.
static void draw_thick_line(lv_layer_t *layer, Point a, Point b, float width, lv_color_t color) {
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_opa = LV_OPA_COVER;
  dsc.bg_color = color;
  dsc.border_width = 0;
  dsc.radius = 0;

  const float dx = b.x - a.x;
  const float dy = b.y - a.y;
  const float len = std::sqrt(dx * dx + dy * dy);
  const float half_width = width / 2.0f;
  constexpr float kMinStampSpacingPx = 2.0f;
  const float spacing = std::max(width, kMinStampSpacingPx);

  constexpr int32_t kMaxSteps = 256;
  int32_t steps = 0;
  if (std::isfinite(len) && len > 0.0f) {
    const float raw_steps = std::ceil(len / spacing);
    steps = raw_steps < static_cast<float>(kMaxSteps) ? static_cast<int32_t>(raw_steps) : kMaxSteps;
  }

  for (int32_t i = 0; i <= steps; ++i) {
    const float t = steps > 0 ? static_cast<float>(i) / static_cast<float>(steps) : 0.0f;
    const float x = a.x + dx * t;
    const float y = a.y + dy * t;

    lv_area_t stamp;
    stamp.x1 = static_cast<int32_t>(std::lround(x - half_width));
    stamp.y1 = static_cast<int32_t>(std::lround(y - half_width));
    stamp.x2 = static_cast<int32_t>(std::lround(x + half_width));
    stamp.y2 = static_cast<int32_t>(std::lround(y + half_width));
    if (!outside_clip(layer, stamp)) {
      lv_draw_rect(layer, &dsc, &stamp);
    }
  }
}

static void fill_triangle(lv_layer_t *layer, Point p0, Point p1, Point p2, lv_color_t color) {
  if (!std::isfinite(p0.x) || !std::isfinite(p0.y) || !std::isfinite(p1.x) ||
      !std::isfinite(p1.y) || !std::isfinite(p2.x) || !std::isfinite(p2.y)) {
    return;
  }

  Point pts[3] = {p0, p1, p2};
  std::sort(pts, pts + 3, [](const Point &a, const Point &b) { return a.y < b.y; });

  const int32_t y_min = static_cast<int32_t>(std::lround(pts[0].y));
  constexpr int32_t kMaxScanlines = 256;
  const int32_t y_max_unclamped = static_cast<int32_t>(std::lround(pts[2].y));
  const int32_t y_max = std::min(y_max_unclamped, y_min + kMaxScanlines);

  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_opa = LV_OPA_COVER;
  dsc.bg_color = color;
  dsc.border_width = 0;
  dsc.radius = 0;

  const int32_t y_first = std::max(y_min, layer->_clip_area.y1);
  const int32_t y_last = std::min(y_max, layer->_clip_area.y2);
  for (int32_t y = y_first; y <= y_last; ++y) {
    float xs[2];
    int32_t count = 0;
    const Point *edges[3][2] = {{&pts[0], &pts[1]}, {&pts[1], &pts[2]}, {&pts[2], &pts[0]}};
    for (const auto &edge : edges) {
      const Point &a = *edge[0];
      const Point &b = *edge[1];
      if ((y >= a.y && y < b.y) || (y >= b.y && y < a.y)) {
        const float t = (static_cast<float>(y) - a.y) / (b.y - a.y);
        if (count < 2) {
          xs[count++] = a.x + t * (b.x - a.x);
        }
      }
    }
    if (count < 2) {
      continue;
    }

    lv_area_t row;
    row.x1 = static_cast<int32_t>(std::lround(std::min(xs[0], xs[1])));
    row.x2 = static_cast<int32_t>(std::lround(std::max(xs[0], xs[1])));
    row.y1 = y;
    row.y2 = y;
    if (!outside_clip(layer, row)) {
      lv_draw_rect(layer, &dsc, &row);
    }
  }
}

#endif  // CANARY_PROMO_SMOOTH_LINES

}  // namespace lv_stamped_draw
