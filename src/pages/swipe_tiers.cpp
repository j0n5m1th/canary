#include "pages/swipe_tiers.h"

#include <cstring>

#include "cstr_copy.h"
#include "page_keys.h"
#include "widgets/lv_page_indicator_format.h"

static_assert(kSwipeTierCount == lv_page_indicator::kMaxTiers,
              "the page indicator draws one bar per swipe tier");

namespace {

const PageDescriptor *s_pages[kSwipeTierCount] = {};
size_t s_counts[kSwipeTierCount] = {};
// The page last shown in each tier (empty: none yet).
char s_remembered[kSwipeTierCount][PAGE_KEY_BUFFER_SIZE] = {};

// Excluded built-in pages, one bit per position in the built-in tier.
uint32_t s_excluded = 0;
constexpr size_t kMaskBits = 32;

bool names(const PageDescriptor &page, const char *key) {
  return std::strcmp(page.key, key) == 0;
}

bool in_mask(size_t tier, size_t index) {
  return tier == kSwipeTierBuiltin && index < kMaskBits && ((s_excluded >> index) & 1u) != 0;
}

// Whether any page but the default one could be swiped to.
bool has_other_target() {
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    for (size_t i = 0; i < s_counts[tier]; ++i) {
      const PageDescriptor &page = s_pages[tier][i];
      if (!page.hidden && !in_mask(tier, i) && !names(page, PAGE_KEY_DEFAULT)) {
        return true;
      }
    }
  }
  return false;
}

bool is_excluded(size_t tier, size_t index) {
  return in_mask(tier, index) && !s_pages[tier][index].hidden &&
         (!names(s_pages[tier][index], PAGE_KEY_DEFAULT) || has_other_target());
}

bool is_target(size_t tier, size_t index) {
  return !s_pages[tier][index].hidden && !is_excluded(tier, index);
}

// The tier holding a page named `key`, hidden pages included; kSwipeTierCount if none.
size_t tier_of(const char *key) {
  if (key == nullptr) {
    return kSwipeTierCount;
  }
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    for (size_t i = 0; i < s_counts[tier]; ++i) {
      if (names(s_pages[tier][i], key)) {
        return tier;
      }
    }
  }
  return kSwipeTierCount;
}

// The `n`th swipe target of `tier` (n < swipe_tiers_target_count(tier)).
const PageDescriptor &nth_target(size_t tier, size_t n) {
  for (size_t i = 0;; ++i) {
    if (is_target(tier, i) && n-- == 0) {
      return s_pages[tier][i];
    }
  }
}

// `key`'s position among the swipe targets of `tier`, or -1 if it is not one of them.
int target_index(size_t tier, const char *key) {
  if (key == nullptr) {
    return -1;
  }
  int index = 0;
  for (size_t i = 0; i < s_counts[tier]; ++i) {
    if (is_target(tier, i)) {
      if (names(s_pages[tier][i], key)) {
        return index;
      }
      ++index;
    }
  }
  return -1;
}

}  // namespace

void swipe_tiers_set(size_t tier, const PageDescriptor *pages, size_t count) {
  if (tier < kSwipeTierCount) {
    s_pages[tier] = pages;
    s_counts[tier] = pages != nullptr ? count : 0;
  }
}

const PageDescriptor *swipe_tiers_pages(size_t tier, size_t *count) {
  if (tier >= kSwipeTierCount) {
    *count = 0;
    return nullptr;
  }
  *count = s_counts[tier];
  return s_pages[tier];
}

const PageDescriptor *swipe_tiers_find(const char *key) {
  if (key == nullptr || key[0] == '\0') {
    return nullptr;
  }
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    for (size_t i = 0; i < s_counts[tier]; ++i) {
      if (names(s_pages[tier][i], key) && !is_excluded(tier, i)) {
        return &s_pages[tier][i];
      }
    }
  }
  return nullptr;
}

bool swipe_tiers_key_collides(size_t tier, const char *key) {
  return tier_of(key) < tier;
}

size_t swipe_tiers_target_count(size_t tier) {
  size_t n = 0;
  for (size_t i = 0; tier < kSwipeTierCount && i < s_counts[tier]; ++i) {
    n += is_target(tier, i) ? 1 : 0;
  }
  return n;
}

uint32_t swipe_tiers_exclusion_bit(const char *key) {
  for (size_t i = 0; key != nullptr && i < s_counts[kSwipeTierBuiltin] && i < kMaskBits; ++i) {
    const PageDescriptor &page = s_pages[kSwipeTierBuiltin][i];
    if (!page.hidden && names(page, key)) {
      return 1u << i;
    }
  }
  return 0;
}

void swipe_tiers_set_excluded(uint32_t mask) {
  s_excluded = mask;
}

uint32_t swipe_tiers_excluded() {
  return s_excluded;
}

bool swipe_tiers_is_target(size_t tier, size_t index) {
  return tier < kSwipeTierCount && index < s_counts[tier] && is_target(tier, index);
}

const char *swipe_tiers_default_key() {
  if (swipe_tiers_find(PAGE_KEY_DEFAULT) != nullptr) {
    return PAGE_KEY_DEFAULT;
  }
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    const char *first = swipe_tiers_first_key(tier);
    if (first != nullptr) {
      return first;
    }
  }
  return PAGE_KEY_DEFAULT;
}

bool swipe_tiers_locate(const char *key, SwipeLocation *out) {
  if (key == nullptr || out == nullptr) {
    return false;
  }
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    const int index = target_index(tier, key);
    if (index >= 0) {
      *out = {tier, static_cast<size_t>(index), swipe_tiers_target_count(tier)};
      return true;
    }
  }
  return false;
}

const char *swipe_tiers_first_key(size_t tier) {
  return swipe_tiers_target_count(tier) > 0 ? nth_target(tier, 0).key : nullptr;
}

const char *swipe_tiers_step(const char *current_key, int direction) {
  if (direction == 0) {
    return nullptr;
  }
  const size_t found = tier_of(current_key);
  const size_t tier = found < kSwipeTierCount ? found : kSwipeTierBuiltin;
  const size_t n = swipe_tiers_target_count(tier);
  if (n == 0) {
    return nullptr;
  }
  const int here = target_index(tier, current_key);
  if (here < 0) {
    return nth_target(tier, direction > 0 ? 0 : n - 1).key;
  }
  const size_t next = (static_cast<size_t>(here) + (direction > 0 ? 1 : n - 1)) % n;
  return nth_target(tier, next).key;
}

const char *swipe_tiers_step_vertical(const char *current_key, int direction) {
  if (direction == 0) {
    return nullptr;
  }
  // The tier the page showing is in; a hidden page (still on "diagnostics") is in none, the same as
  // horizontal swipes treat it.
  SwipeLocation here = {};
  const int current = swipe_tiers_locate(current_key, &here) ? static_cast<int>(here.tier) : -1;

  // The next populated tier from `current`, wrapping. From no tier, start just outside the ends so
  // that up finds the first and down the last. The loop visits every tier once, ending back on
  // `current`, so if that is the only populated tier it is found last and is the target.
  const int count = static_cast<int>(kSwipeTierCount);
  const int delta = direction > 0 ? 1 : -1;
  int probe = current >= 0 ? current : (delta > 0 ? -1 : count);
  for (int step = 0; step < count; ++step) {
    probe = ((probe + delta) % count + count) % count;
    const size_t tier = static_cast<size_t>(probe);
    if (swipe_tiers_target_count(tier) > 0) {
      // The page's own key, not the remembered copy, which a later remember() may overwrite.
      const int remembered = target_index(tier, s_remembered[tier]);
      return nth_target(tier, remembered >= 0 ? static_cast<size_t>(remembered) : 0).key;
    }
  }
  return nullptr;
}

void swipe_tiers_remember(const char *key) {
  if (key == nullptr || page_key_is_held(key)) {
    return;
  }
  const size_t tier = tier_of(key);
  if (tier < kSwipeTierCount) {
    cstr_copy(s_remembered[tier], PAGE_KEY_BUFFER_SIZE, key);
  }
}
