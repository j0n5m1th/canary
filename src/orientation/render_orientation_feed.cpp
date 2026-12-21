#include "orientation/render_orientation_feed.h"

#include "board/board.h"
#include "drivers/common/render_orientation.h"
#include "nt4/networktables_ws.h"

namespace {

static nt4_topic_ref_t s_ref;
static uint32_t s_generation = 0;
static bool s_first = true;
static RenderOrientation s_applied = RenderOrientation::kDynamic;

}  // namespace

void render_orientation_feed_init() {
  nt4_subscribe_permanent(NT4_CANARY_PREFIX_TOPIC);
}

void render_orientation_feed_poll() {
  const uint32_t gen = nt4_value_generation_ref(&s_ref, NT4_RENDER_ORIENTATION_TOPIC);
  if (!s_first && gen == s_generation) {
    return;
  }

  s_first = false;
  s_generation = gen;

  char text[render_orientation::kMaxTextSize] = {0};
  const bool have = nt4_get_string_ref(&s_ref, NT4_RENDER_ORIENTATION_TOPIC, text, sizeof(text));

  const RenderOrientation resolved = render_orientation::resolve(have ? text : nullptr, have);
  if (resolved == s_applied) {
    return;
  }

  s_applied = resolved;
  canary_board_set_render_orientation(resolved);
}

void render_orientation_feed_reset_for_test() {
  s_ref = {};
  s_generation = 0;
  s_first = true;
  s_applied = RenderOrientation::kDynamic;
}
