#pragma once

#include <cstddef>
#include <cstdint>

// Pure sizing decisions for LVReadout, host-tested by tests/widgets/test_lv_readout_layout.cpp.
// A card is an optional title line over a column of label / value rows. Given the card's pixel size and how
// many rows the provider reports, it picks the title and the row font so that every row fits when any
// arrangement allows it (the rows matter more than the title, and a row in the large font reads better than
// one in the small font), and otherwise shows as many rows as fit in the small font, without the title.
// A card too narrow for its widest row's label and value in the large font (the widget measures that, it
// is a question of the font's glyphs) is given the small font whatever its height allows.

namespace lv_readout {

constexpr int32_t kCardPadPx = 3;  // lv_theme_canary's card padding, each side
constexpr int32_t kTitleGapPx = 2;
constexpr int32_t kRowGapPx = 1;
constexpr int32_t kLargeLinePx = 23;  // the theme's normal font line
constexpr int32_t kSmallLinePx = 18;  // the small font line (also the title's)

struct Plan {
  bool title = true;        // show the title line (always in the small font)
  bool rows_small = false;  // rows in the small font
  size_t visible_rows = 0;  // how many of the provider's rows are shown (the first ones)

  bool operator==(const Plan &o) const {
    return title == o.title && rows_small == o.rows_small && visible_rows == o.visible_rows;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

// Height of `rows` rows of `line_px` each, with the gaps between them.
inline int32_t rows_height(size_t rows, int32_t line_px) {
  const int32_t n = static_cast<int32_t>(rows);
  return n <= 0 ? 0 : n * line_px + (n - 1) * kRowGapPx;
}

inline Plan plan_layout(int32_t width, int32_t height, size_t rows,
                        bool large_font_fits_width = true) {
  (void)width;  // the width matters only through large_font_fits_width; the height limits the rows
  const int32_t ih = height - 2 * kCardPadPx;
  const int32_t title_px = kSmallLinePx + kTitleGapPx;

  struct Candidate {
    bool title;
    bool small;
  };
  static constexpr Candidate kOrder[] = {
      {true, false}, {true, true}, {false, false}, {false, true}};
  for (const Candidate &c : kOrder) {
    if (!c.small && !large_font_fits_width) {
      continue;
    }
    const int32_t need =
        (c.title ? title_px : 0) + rows_height(rows, c.small ? kSmallLinePx : kLargeLinePx);
    if (need <= ih) {
      Plan plan;
      plan.title = c.title;
      plan.rows_small = c.small;
      plan.visible_rows = rows;
      return plan;
    }
  }
  // Not even all rows in the small font: no title, as many rows as fit (at least one).
  Plan plan;
  plan.title = false;
  plan.rows_small = true;
  size_t fit = ih > 0 ? static_cast<size_t>((ih + kRowGapPx) / (kSmallLinePx + kRowGapPx)) : 0;
  if (fit < 1) {
    fit = 1;
  }
  plan.visible_rows = fit < rows ? fit : rows;
  return plan;
}

}  // namespace lv_readout
