#include "orientation/render_orientation_feed.h"

#include "board/board.h"
#include "canary_nt4/device_setting.h"
#include "drivers/common/render_orientation.h"
#include "nt4/networktables_ws.h"

namespace {

static DeviceSettingRefs s_refs;
static uint32_t s_generation = 0;
static bool s_first = true;
static RenderOrientation s_applied = RenderOrientation::kDynamic;

}  // namespace

void render_orientation_feed_init() {
  nt4_subscribe_permanent(NT4_RENDER_ORIENTATION_TOPIC);
  nt4_subscribe_permanent(device_topic(DEVICE_TOPIC_PREFIX));
}

void render_orientation_feed_poll() {
  const uint32_t gen = device_setting_generation(s_refs, NT4_RENDER_ORIENTATION_TOPIC,
                                                 DEVICE_TOPIC_RENDER_ORIENTATION);
  if (!s_first && gen == s_generation) {
    return;
  }

  s_first = false;
  s_generation = gen;

  char text[render_orientation::kMaxTextSize] = {0};
  const bool have = device_setting_get(s_refs, NT4_RENDER_ORIENTATION_TOPIC,
                                       DEVICE_TOPIC_RENDER_ORIENTATION, text, sizeof(text));

  const RenderOrientation resolved = render_orientation::resolve(have ? text : nullptr, have);
  if (resolved == s_applied) {
    return;
  }

  s_applied = resolved;
  canary_board_set_render_orientation(resolved);
}

void render_orientation_feed_reset_for_test() {
  s_refs = {};
  s_generation = 0;
  s_first = true;
  s_applied = RenderOrientation::kDynamic;
}
