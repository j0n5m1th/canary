#include "pages/page_manager.h"

#include <cstring>

#include "canary_nt4/nt4_status_topics.h"
#include "compiler_attrs.h"
#include "widgets/nothrow_new.h"

#include "nt4/networktables_ws.h"
#include "debug_log.h"
#include "drivers/common/display_pixel_shift.h"
#include "pages/active_page_decision.h"
#include "pages/page_request.h"
#include "pages/page_presentation.h"
#include "pages/swipe_navigation.h"
#include "pages/swipe_tiers.h"
#include "auto_selectable/auto_selectable_discovery.h"
#include "pages/mounted_page.h"
#include "swerve/swerve_source.h"
#include "pages/widget_thunks.h"
#include "widgets/lv_page_indicator.h"

// The page on screen as built is mounted_page::g_page (pages/mounted_page.h): page_manager_poll() reads
// its members in place tens of thousands of times a second, not through a call per widget.

static_assert(PAGE_MANAGER_SAFE_AREA_INSET_PX - kPixelShiftAmplitudePx >= kPageBezelClearancePx,
              "the pixel shift must not push content inside the calibrated bezel clearance");

namespace {

lv_obj_t *s_parent = nullptr;
char s_active_key[PAGE_KEY_BUFFER_SIZE] = {};
// What the active page decision remembers between asks (the last request that named no page).
ActivePageMemory s_decision_memory = {};
// Set by a tier's owner replacing its pages: a request that named no page a moment ago might name
// one now, so the next ask is told (ActivePageInputs::page_set_changed).
bool s_page_set_changed = false;
// The two ActivePage topics (pages/page_request.h), read through cached references, and the value
// generation last acted on (see page_manager_poll()).
PageRequestRefs s_request_refs;
uint32_t s_active_page_generation = 0;
bool s_was_connected = false;
// Whether the page on screen is one the user opened on purpose (diagnostics, from the System menu),
// which the NT4 connection coming up or going down, or the robot's page requests, must not pull them
// away from. Set by page_manager_show_held_page(); any page change clears it, and leaving it is the
// user's act (page_manager_leave_diagnostics()).
bool s_holds_page = false;

// The transient "where am I" overlay (see widgets/lv_page_indicator.h),
// built on LVGL's top layer in page_manager_init() so it outlives every page
// switch.
LVPageIndicator *s_page_indicator = nullptr;

// Burn-in shift (drivers/common/display_pixel_shift.h): the container orbits a couple of pixels.
// s_shift_step is the step on screen (a page built later starts at it); s_poll_count spaces out
// clock reads, as page_manager_poll() runs tens of thousands of times a second.
uint32_t s_shift_origin_ms = 0;
uint32_t s_shift_step = 0;
uint32_t s_poll_count = 0;
constexpr uint32_t kShiftCheckMask = 0x3FF;  // check the clock every 1024 polls

// Counts pages becoming active -- see page_manager_page_change_count().
uint32_t s_page_change_count = 0;

// The poll functions, one per line of widget_types.def, in enum order. In RAM (like the code of this file; see
// ld/default_text_excludes.incl): poll_widget() reads it about 30,000 times a second, and constant
// data would otherwise sit in flash behind the 16 KB XIP cache.
#define WIDGET_TYPE(enumerator, widget_class, owns_long_press) \
  &widget_thunks::WidgetThunks<WidgetType::enumerator, widget_class>::poll,
void (*const kWidgetPoll[])(void *instance) CANARY_IN_RAM("widget_poll") = {
#include "pages/widget_types.def"
};
#undef WIDGET_TYPE
static_assert(sizeof(kWidgetPoll) / sizeof(kWidgetPoll[0]) == kWidgetTypeCount,
              "one kWidgetPoll entry per line of widget_types.def");

// poll_widget() takes only types widget_factory_create() recorded, so it indexes the table directly.
void poll_widget(WidgetType type, void *instance) {
  kWidgetPoll[static_cast<size_t>(type)](instance);
}

// Slides the new page in from the side of the swipe that caused it (a fresh
// page_manager_request_page() hint, spent either way); not for a page that can't slide in.
void start_swipe_transition() {
  const page_transition::Direction direction = swipe_navigation_take_slide();
  if (direction == page_transition::Direction::kNone || mounted_page::g_page.container == nullptr ||
      !mounted_page::g_page.can_slide) {
    return;
  }
  page_transition_start(mounted_page::g_page.container, direction);
}

// Tears the page on screen down and mounts `page` in its place, in one batch of subscription changes
// (pages/mounted_page.h). Also the in-place rebuild of the page already showing (no page change,
// indicator or slide), once its auto selectable is found.
void rebuild_page(const PageDescriptor *page) {
  mounted_page::swap(s_parent, s_shift_step, page);
}

// No-op if page is null or already active. s_active_key changes only on a successful mount, so a
// page mount() rejected (a bad grid size) is never claimed as on screen.
void switch_to(const PageDescriptor *page) {
  if (page == nullptr || page == mounted_page::g_page.descriptor) {
    return;
  }
  rebuild_page(page);
  if (mounted_page::g_page.descriptor == page) {
    ++s_page_change_count;
    if (s_page_indicator != nullptr) {
      page_indicator_update(*s_page_indicator, page, lv_tick_get());
    }
    start_swipe_transition();
    strncpy(s_active_key, page->key, sizeof(s_active_key) - 1);
    s_active_key[sizeof(s_active_key) - 1] = '\0';
    s_holds_page = false;
    nt4_status_topic_changed(NT4_STATUS_CURRENT_PAGE);
  }
}

// Called when a runtime tier (custom or camera) is replaced. Owners rebuild those
// arrays in place, so mounted_page::g_page.descriptor is re-found by key, never trusted by address. If the page is
// gone it comes down at once and a fallback is shown locally (PAGE-004 in
// docs/internals/behavior-detail.md); switch_to() compares addresses, so the stale pointer is
// cleared first. noinline: an inlined copy in each caller costs SRAM (MSVC spells it differently).
#if defined(__GNUC__)
#define PAGE_MANAGER_NOINLINE __attribute__((noinline))
#else
#define PAGE_MANAGER_NOINLINE
#endif
PAGE_MANAGER_NOINLINE void resync_active_page(size_t changed_tier) {
  if (mounted_page::g_page.descriptor == nullptr) {
    return;
  }
  const PageDescriptor *now = swipe_tiers_find(s_active_key);
  if (now != nullptr) {
    mounted_page::g_page.descriptor = now;
    return;
  }
  mounted_page::g_page.descriptor = nullptr;  // stale: unmount() must not read it
  switch_to(swipe_tiers_find(active_page_vanished_fallback(changed_tier, s_active_key)));
}

}  // namespace

void page_manager_init(lv_obj_t *parent, const PageDescriptor *pages, size_t page_count) {
  s_parent = parent;
  swipe_tiers_set_excluded(0);
  page_request_reset();
  swipe_tiers_set(kSwipeTierBuiltin, pages, page_count);
  s_was_connected = false;

  // The common ActivePage and ExcludedPages (excluded_pages_feed.h), and everything addressed to
  // this board (its own ActivePage among it)
  nt4_subscribe_permanent(NT4_ACTIVE_PAGE_TOPIC);
  nt4_subscribe_permanent(NT4_EXCLUDED_PAGES_TOPIC);
  nt4_subscribe_permanent(device_topic(DEVICE_TOPIC_PREFIX));

  // Likewise every object between the pages and the screen (the screen included),
  // since the container's overflow lands on its parent.
  for (lv_obj_t *ancestor = parent; ancestor != nullptr; ancestor = lv_obj_get_parent(ancestor)) {
    lv_obj_remove_flag(ancestor, LV_OBJ_FLAG_SCROLLABLE);
  }

  delete s_page_indicator;
  s_page_indicator = new LVPageIndicator(lv_layer_top(), PAGE_MANAGER_SAFE_AREA_INSET_PX);
  s_shift_origin_ms = lv_tick_get();
  s_shift_step = 0;

  const PageDescriptor *initial_page = swipe_tiers_find(PAGE_MANAGER_CONNECTING_PAGE_KEY);
  if (initial_page == nullptr && page_count > 0) {
    initial_page = &pages[0];
  }
  switch_to(initial_page);
}

void page_manager_replace_page(const char *key, void (*apply)()) {
  if (mounted_page::g_page.descriptor == nullptr || strcmp(s_active_key, key) != 0) {
    apply();
    return;
  }
  // Nothing on screen points into the old definition once it is down: only then does `apply` run.
  struct Replacement {
    const char *key;
    void (*apply)();
  } replacement = {key, apply};
  mounted_page::swap(
      s_parent, s_shift_step,
      [](const void *step) {
        const auto *r = static_cast<const Replacement *>(step);
        r->apply();
        return swipe_tiers_find(r->key);
      },
      &replacement);
  if (mounted_page::g_page.descriptor == nullptr) {
    // Validated before it got here, so this should not happen; never leave the screen empty.
    switch_to(swipe_tiers_find(swipe_tiers_default_key()));
  }
}

namespace {

// A tier's owner has replaced its pages: take them, tell the status topic, and let poll look a
// pending page request up again.
void register_tier(size_t tier, const PageDescriptor *pages, size_t page_count) {
  swipe_tiers_set(tier, pages, page_count);
  s_page_set_changed = true;
  nt4_status_topic_changed(NT4_STATUS_PAGE_KEYS);
  resync_active_page(tier);
}

}  // namespace

void page_manager_register_custom_pages(const PageDescriptor *pages, size_t page_count) {
  register_tier(kSwipeTierCustom, pages, page_count);
}

void page_manager_register_camera_pages(const PageDescriptor *pages, size_t page_count) {
  register_tier(kSwipeTierCameras, pages, page_count);
}

void page_manager_set_excluded_pages(uint32_t mask) {
  swipe_tiers_set_excluded(mask);
  size_t count = 0;
  const PageDescriptor *pages = swipe_tiers_pages(kSwipeTierBuiltin, &count);
  register_tier(kSwipeTierBuiltin, pages, count);  // the same pages, a different set of targets
}

namespace {

// Something that can move the page has changed (a connection edge, a request, a new page set): ask
// the active page decision where to go (pages/active_page_decision.h) and go. Not inlined: it runs
// on those edges only, never per poll.
PAGE_MANAGER_NOINLINE void act_on_page_inputs(bool just_connected, bool just_disconnected,
                                              uint32_t request_generation) {
  ActivePageInputs inputs = {};
  inputs.just_connected = just_connected;
  inputs.just_disconnected = just_disconnected;
  inputs.active_key = s_active_key;
  char requested_key[PAGE_KEY_BUFFER_SIZE];
  if (!just_disconnected) {
    // Seen: a later poll acts on this request only if it changes (or the page set does).
    s_active_page_generation = request_generation;
    inputs.page_set_changed = s_page_set_changed;
    s_page_set_changed = false;
    if (page_request_get(s_request_refs, requested_key, sizeof(requested_key))) {
      inputs.requested = requested_key;
    }
  }
  const char *target = active_page_decide(s_decision_memory, inputs);
  if (target != nullptr) {
    switch_to(swipe_tiers_find(target));
  }
}

}  // namespace

void page_manager_poll() {
  const bool is_connected = nt4_is_connected();
  const bool just_connected = is_connected && !s_was_connected;
  const bool just_disconnected = !is_connected && s_was_connected;
  s_was_connected = is_connected;

  // Runs every iteration: look only at the ActivePage value generation (cached ref) until a new
  // value, a new page set or a connection edge can have changed which page should be up. A held
  // page (diagnostics, opened on purpose) is not moved by any of them: it is left alone here, and
  // where to go is decided once the user leaves it (page_manager_leave_diagnostics()).
  const uint32_t request_generation =
      is_connected ? page_request_generation(s_request_refs) : s_active_page_generation;
  if (!s_holds_page &&
      (just_disconnected || (is_connected && (just_connected || s_page_set_changed ||
                                              request_generation != s_active_page_generation)))) {
    act_on_page_inputs(just_connected, just_disconnected, request_generation);
  }
  if (just_disconnected) {
    swerve_source_connection_lost();  // the robot program that reconnects may run another library
  }

  // Follow a display rotation, for a page with a portrait layout (only
  // such a page pays for the check).
  if (mounted_page::g_page.has_portrait &&
      mounted_page::display_is_portrait(s_parent) != mounted_page::g_page.layout_is_portrait) {
    mounted_page::relayout(!mounted_page::g_page.layout_is_portrait);
  }

  // Steps the burn-in shift when its interval (minutes) has elapsed; the clock is read only every
  // kShiftCheckMask+1 polls. Not while a page that draws outside LVGL (a camera view) is up: a
  // step would repaint it black until the next frame. The step is picked up on the next page build.
  if ((++s_poll_count & kShiftCheckMask) == 0 && mounted_page::g_page.container != nullptr &&
      !mounted_page::g_page.keeps_display_awake) {
    const uint32_t step = pixel_shift_step_at(lv_tick_get() - s_shift_origin_ms);
    if (step != s_shift_step) {
      s_shift_step = step;
      page_apply_pixel_shift(mounted_page::g_page.container, s_shift_step);
    }
  }

  // Advances the page indicator's fade. The visible() test keeps the common
  // case (nothing showing) to one load -- this runs every main-loop iteration.
  if (s_page_indicator != nullptr && s_page_indicator->visible()) {
    s_page_indicator->poll(lv_tick_get());
  }

  for (size_t i = 0; i < mounted_page::g_page.widget_count; ++i) {
    poll_widget(mounted_page::g_page.widget_types[i], mounted_page::g_page.widget_instances[i]);
  }

  // The Pre-Match page's selectable search (cold code): true once a selectable has been found
  // that the page was built without.
  if (mounted_page::g_page.has_auto_selectable &&
      auto_selectable_page_poll(mounted_page::g_page.auto_selectable_seen, lv_tick_get())) {
    rebuild_page(mounted_page::g_page.descriptor);
  }

  // The swerve pages' library detection (cold code): true once a library other than the one the
  // page was built on has been found.
  if (mounted_page::g_page.has_swerve_source &&
      swerve_source_page_poll(mounted_page::g_page.swerve_source_seen, lv_tick_get())) {
    rebuild_page(mounted_page::g_page.descriptor);
  }
}

uint32_t page_manager_page_change_count() {
  return s_page_change_count;
}

bool page_manager_active_page_keeps_display_awake() {
  return mounted_page::g_page.keeps_display_awake;
}

bool page_manager_last_touch_is_on_long_press_owner() {
  return page_last_touch_is_on_long_press_owner(mounted_page::g_page.widget_objects,
                                                mounted_page::g_page.widget_types,
                                                mounted_page::g_page.widget_count);
}

bool page_manager_show_page(const char *key) {
  const PageDescriptor *page = swipe_tiers_find(key);
  if (page == nullptr) {
    return false;
  }
  switch_to(page);
  // switch_to() silently drops an activation it rejects (a bad grid size), so what it left active,
  // not what was asked for, is what is really on screen.
  return mounted_page::g_page.descriptor == page;
}

const char *page_manager_active_page_key() {
  return s_active_key;
}

void page_manager_discard_pending_page_inputs() {
  if (nt4_is_connected()) {
    s_active_page_generation = page_request_generation(s_request_refs);
  }
  s_page_set_changed = false;
}

bool page_manager_show_held_page(const char *key) {
  // Held only if it is really on screen: a refused show must not pin whatever page is up.
  if (!page_manager_show_page(key)) {
    return false;
  }
  s_holds_page = true;
  return true;
}
