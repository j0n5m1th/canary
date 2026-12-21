#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"

// Picks the largest font (fonts[] is ordered largest first) in which `text` fits a w x h box, optionally
// wrapping onto more lines. Used by the cards whose single piece of text should fill whatever footprint a
// custom page gives them (the match clock, the command button's label). Returns the last (smallest) font
// when nothing fits; the caller then truncates with "...".

namespace lv_text_fit {

// The widest space-separated word: wrapping breaks a word that is wider than the box mid-letter, which
// reads worse than a smaller font or "...".
inline int32_t longest_word_width(const char *text, const lv_font_t *font) {
  int32_t longest = 0;
  const char *start = text;
  for (const char *p = text;; ++p) {
    if (*p == ' ' || *p == '\0') {
      if (p > start) {
        lv_point_t size;
        char word[48];
        size_t n = static_cast<size_t>(p - start);
        n = n < sizeof(word) - 1 ? n : sizeof(word) - 1;
        for (size_t i = 0; i < n; ++i) {
          word[i] = start[i];
        }
        word[n] = '\0';
        lv_text_get_size(&size, word, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        longest = size.x > longest ? size.x : longest;
      }
      if (*p == '\0') {
        break;
      }
      start = p + 1;
    }
  }
  return longest;
}

// Precondition: count >= 1 (the fallthrough below returns fonts[count - 1]).
inline const lv_font_t *largest_fitting(const char *text, int32_t w, int32_t h,
                                        const lv_font_t *const *fonts, size_t count, bool wrap,
                                        bool *fits = nullptr) {
  for (size_t i = 0; i < count; ++i) {
    lv_point_t size;
    lv_text_get_size(&size, text, fonts[i], 0, 0, wrap ? w : LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.y <= h && size.x <= w && (!wrap || longest_word_width(text, fonts[i]) <= w)) {
      if (fits != nullptr) {
        *fits = true;
      }
      return fonts[i];
    }
  }
  if (fits != nullptr) {
    *fits = false;
  }
  return fonts[count - 1];
}

}  // namespace lv_text_fit
