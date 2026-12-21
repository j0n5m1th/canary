#include "pages/page_presentation.h"

#include "drivers/common/display_pixel_shift.h"
#include "pages/swipe_tiers.h"

namespace {

// The swipe animation in flight, if any. One at a time: a page change deletes the
// old container (and LVGL drops its animation with it) before the next starts.
page_transition::Direction s_direction = page_transition::Direction::kNone;
page_transition::Offset s_offset = {0, 0};
// The shift step last applied, so an animation frame can recompute the container's
// full translate without asking page_manager.
uint32_t s_shift_step = 0;

void transition_exec(void *var, int32_t elapsed_ms);

// Whether `container` has a swipe animation running. Asks LVGL rather than
// remembering the pointer: LVGL silently drops an animation when its object is
// deleted, and a later container can be allocated at the same address.
bool is_animating(lv_obj_t *container) {
  return lv_anim_get(container, transition_exec) != nullptr;
}

void transition_exec(void *var, int32_t elapsed_ms) {
  s_offset = page_transition::offset_at(s_direction, static_cast<uint32_t>(elapsed_ms));
  page_apply_pixel_shift(static_cast<lv_obj_t *>(var), s_shift_step);
}

void transition_done(lv_anim_t *anim) {
  s_offset = {0, 0};
  page_apply_pixel_shift(static_cast<lv_obj_t *>(anim->var), s_shift_step);
}

}  // namespace

void page_apply_pixel_shift(lv_obj_t *container, uint32_t step) {
  s_shift_step = step;
  const PixelShiftOffset shift = pixel_shift_for_step(step);
  const bool animating = is_animating(container);
  lv_obj_set_style_translate_x(container, shift.dx + (animating ? s_offset.dx : 0), 0);
  lv_obj_set_style_translate_y(container, shift.dy + (animating ? s_offset.dy : 0), 0);
}

void page_transition_start(lv_obj_t *container, page_transition::Direction direction) {
  if (!page_transition::kEnabled || direction == page_transition::Direction::kNone ||
      container == nullptr) {
    return;
  }
  lv_anim_delete(container, transition_exec);
  s_direction = direction;

  lv_anim_t anim;
  lv_anim_init(&anim);
  lv_anim_set_var(&anim, container);
  lv_anim_set_exec_cb(&anim, transition_exec);
  lv_anim_set_completed_cb(&anim, transition_done);
  // The animation value is the elapsed time in ms; the easing is page_transition.h's
  // (host-tested), so LVGL's own path is just a straight line.
  lv_anim_set_values(&anim, 0, static_cast<int32_t>(page_transition::kDurationMs));
  lv_anim_set_duration(&anim, page_transition::kDurationMs);
  lv_anim_set_path_cb(&anim, lv_anim_path_linear);
  lv_anim_start(&anim);
  // Show the starting offset now, not on the animation's first tick, so the page
  // is never drawn at rest for a frame before it slides in.
  transition_exec(container, 0);
}

bool page_can_slide_in(const PageDescriptor *page) {
  // A page that draws outside LVGL entirely (a camera stream) has no container to slide.
  return !page_draws_outside_lvgl(page);
}

bool page_last_touch_is_on_long_press_owner(lv_obj_t *const *objects, const WidgetType *types,
                                            size_t count) {
  lv_indev_t *pointer = lv_indev_get_next(nullptr);
  if (pointer == nullptr) {
    return false;
  }
  lv_point_t point = {0, 0};
  lv_indev_get_point(pointer, &point);
  for (size_t i = 0; i < count; ++i) {
    if (widget_type_owns_long_press(types[i]) && objects[i] != nullptr &&
        lv_obj_hit_test(objects[i], &point)) {
      return true;
    }
  }
  return false;
}

bool page_draws_outside_lvgl(const PageDescriptor *page) {
  return page->has_widget_type(WidgetType::kCameraStream);
}

void page_indicator_update(LVPageIndicator &indicator, const PageDescriptor *page,
                           uint32_t now_ms) {
  SwipeLocation location = {};
  if (page_draws_outside_lvgl(page) || !swipe_tiers_locate(page->key, &location)) {
    indicator.hide();
    return;
  }
  bool tier_present[kSwipeTierCount] = {};
  for (size_t i = 0; i < kSwipeTierCount; ++i) {
    tier_present[i] = swipe_tiers_target_count(i) > 0;
  }
  indicator.show(page->key, location.index, location.count, location.tier, tier_present,
                 kSwipeTierCount, now_ms);
}
