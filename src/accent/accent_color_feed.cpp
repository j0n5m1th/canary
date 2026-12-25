#include "accent/accent_color_feed.h"

#include "accent/accent_color_apply.h"
#include "canary_nt4/device_setting.h"
#include "nt4/networktables_ws.h"
#include "widgets/accent_color.h"

namespace {

static DeviceSettingRefs s_refs;
static uint32_t s_generation = 0;
static bool s_first = true;
static uint32_t s_applied = accent_color::kDefaultBase;

}  // namespace

void accent_color_feed_init() {
  nt4_subscribe_permanent(NT4_ACCENT_COLOR_TOPIC);
  nt4_subscribe_permanent(device_topic(DEVICE_TOPIC_PREFIX));
}

void accent_color_feed_poll() {
  const uint32_t gen =
      device_setting_generation(s_refs, NT4_ACCENT_COLOR_TOPIC, DEVICE_TOPIC_ACCENT_COLOR);
  if (!s_first && gen == s_generation) {
    return;
  }

  s_first = false;
  s_generation = gen;

  char text[16] = {0};
  const bool have = device_setting_get(s_refs, NT4_ACCENT_COLOR_TOPIC, DEVICE_TOPIC_ACCENT_COLOR,
                                       text, sizeof(text));

  const uint32_t rgb = accent_color::resolve(have ? text : nullptr, have);
  if (rgb == s_applied) {
    return;
  }

  s_applied = rgb;
  accent_color_apply(rgb);
}

void accent_color_feed_reset_for_test() {
  s_refs = {};
  s_generation = 0;
  s_first = true;
  s_applied = accent_color::kDefaultBase;
}
