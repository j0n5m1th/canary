#include "nt4_subscriptions.h"
#include "cstr_copy.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static char s_subscriptions[NT4_MAX_SUBSCRIPTIONS][NT4_SUBSCRIPTION_NAME_MAX];
// How many outstanding add()s each entry has -- see the header's comment
// on nt4_subscriptions_add(). Always >= 1 for every live entry.
static uint16_t s_refcounts[NT4_MAX_SUBSCRIPTIONS];
// Which class each entry is in (see nt4_subscription_class_t).
static bool s_permanent[NT4_MAX_SUBSCRIPTIONS];
static size_t s_subscription_count;
// Bit (1 << class): that class's names changed since it was last marked clean.
static uint8_t s_dirty;

static void mark_dirty(bool permanent) {
  s_dirty |= (uint8_t)(1u << (permanent ? NT4_SUBSCRIPTION_PERMANENT : NT4_SUBSCRIPTION_PAGE));
}

void nt4_subscriptions_reset(void) {
  s_subscription_count = 0;
  s_dirty = 0;
}

bool nt4_subscriptions_dirty(nt4_subscription_class_t cls) {
  return (s_dirty & (1u << cls)) != 0;
}

void nt4_subscriptions_mark_clean(nt4_subscription_class_t cls) {
  s_dirty &= (uint8_t)~(1u << cls);
}

void nt4_subscriptions_mark_all_dirty(void) {
  s_dirty = (1u << NT4_SUBSCRIPTION_PERMANENT) | (1u << NT4_SUBSCRIPTION_PAGE);
}

size_t nt4_subscriptions_count_class(nt4_subscription_class_t cls) {
  size_t n = 0;
  for (size_t i = 0; i < s_subscription_count; ++i) {
    n += s_permanent[i] == (cls == NT4_SUBSCRIPTION_PERMANENT) ? 1 : 0;
  }
  return n;
}

bool nt4_subscriptions_contains(const char *topic) {
  for (size_t i = 0; topic != NULL && i < s_subscription_count; ++i) {
    if (strcmp(s_subscriptions[i], topic) == 0) {
      return true;
    }
  }
  return false;
}

uint32_t nt4_subscriptions_subuid(nt4_subscription_class_t cls) {
  return cls == NT4_SUBSCRIPTION_PERMANENT ? NT4_MAIN_SUBUID : NT4_PAGE_SUBUID;
}

size_t nt4_subscriptions_count(void) {
  return s_subscription_count;
}

bool nt4_topic_name_is_safe(const char *name) {
  if (name == NULL || name[0] == '\0') {
    return false;
  }
  for (const unsigned char *p = (const unsigned char *)name; *p != '\0'; ++p) {
    if (*p == '"' || *p == '\\' || *p < 0x20 || *p == 0x7f) {
      return false;
    }
  }
  return true;
}

static bool add(const char *topic, bool permanent) {
  if (!nt4_topic_name_is_safe(topic) || strlen(topic) >= NT4_SUBSCRIPTION_NAME_MAX) {
    return false;
  }

  for (size_t i = 0; i < s_subscription_count; ++i) {
    if (strcmp(s_subscriptions[i], topic) == 0) {
      if (s_refcounts[i] < UINT16_MAX) {
        ++s_refcounts[i];
      }
      if (permanent && !s_permanent[i]) {
        // Moves from the page subscription to the permanent one.
        s_permanent[i] = true;
        mark_dirty(true);
        mark_dirty(false);
      }
      return true;
    }
  }

  if (s_subscription_count >= NT4_MAX_SUBSCRIPTIONS) {
    return false;
  }

  cstr_copy(s_subscriptions[s_subscription_count], NT4_SUBSCRIPTION_NAME_MAX, topic);
  s_refcounts[s_subscription_count] = 1;
  s_permanent[s_subscription_count] = permanent;
  ++s_subscription_count;
  mark_dirty(permanent);
  return true;
}

bool nt4_subscriptions_add(const char *topic) {
  return add(topic, false);
}

bool nt4_subscriptions_add_permanent(const char *topic) {
  return add(topic, true);
}

bool nt4_subscriptions_remove(const char *topic) {
  if (topic == NULL) {
    return false;
  }

  for (size_t i = 0; i < s_subscription_count; ++i) {
    if (strcmp(s_subscriptions[i], topic) == 0) {
      if (--s_refcounts[i] > 0) {
        return false;  // another holder still wants it -- set unchanged
      }
      mark_dirty(s_permanent[i]);
      const size_t last = --s_subscription_count;
      if (i != last) {
        memcpy(s_subscriptions[i], s_subscriptions[last], NT4_SUBSCRIPTION_NAME_MAX);
        s_refcounts[i] = s_refcounts[last];
        s_permanent[i] = s_permanent[last];
      }
      return true;
    }
  }
  return false;
}

size_t nt4_subscribe_payload_build(const char *const *topics, size_t count, uint32_t subuid,
                                   const char *options_json, char *out, size_t out_size) {
  if (topics == NULL || count == 0 || options_json == NULL || out == NULL || out_size == 0) {
    return 0;
  }

  size_t used = 0;
  int written =
      snprintf(out + used, out_size - used, "[{\"method\":\"subscribe\",\"params\":{\"topics\":[");
  if (written < 0 || (size_t)written >= out_size - used) {
    return 0;
  }
  used += (size_t)written;

  for (size_t i = 0; i < count; ++i) {
    written = snprintf(out + used, out_size - used, "%s\"%s\"", i == 0 ? "" : ",", topics[i]);
    if (written < 0 || (size_t)written >= out_size - used) {
      return 0;
    }
    used += (size_t)written;
  }

  written = snprintf(out + used, out_size - used, "],\"subuid\":%lu,\"options\":%s}}]",
                     (unsigned long)subuid, options_json);
  if (written < 0 || (size_t)written >= out_size - used) {
    return 0;
  }
  used += (size_t)written;
  return used;
}

size_t nt4_unsubscribe_payload_build(uint32_t subuid, char *out, size_t out_size) {
  if (out == NULL || out_size == 0) {
    return 0;
  }
  const int written =
      snprintf(out, out_size, "[{\"method\":\"unsubscribe\",\"params\":{\"subuid\":%lu}}]",
               (unsigned long)subuid);
  if (written < 0 || (size_t)written >= out_size) {
    return 0;
  }
  return (size_t)written;
}

size_t nt4_subscriptions_build_payload(nt4_subscription_class_t cls, char *out, size_t out_size) {
  const char *topics[NT4_MAX_SUBSCRIPTIONS];
  size_t count = 0;
  for (size_t i = 0; i < s_subscription_count; ++i) {
    if (s_permanent[i] == (cls == NT4_SUBSCRIPTION_PERMANENT)) {
      topics[count++] = s_subscriptions[i];
    }
  }
  if (count == 0) {
    return 0;
  }
  // periodic=0.033 asks the server to coalesce this subscription's
  // updates to roughly the display's own redraw cadence (LV_DEF_REFR_
  // PERIOD in lv_conf.h, 33ms) instead of sending every value change --
  // e.g. CTRE swerve's ~250Hz OdometryFrequency updates would otherwise
  // arrive, get parsed, and get stored ~8x more often than this
  // firmware could ever actually display them (nothing here has a
  // control loop depending on topic freshness beyond what's shown on
  // screen, so there's no correctness cost to this, only less wasted
  // parse/store work). Applies to every subscription in this one shared
  // "subscribe" call, not just NT4SwerveChassis's topics -- that's fine,
  // no widget here needs faster-than-display-rate delivery. Per the NT4
  // spec this is a request, not a guarantee; the server (or its own
  // internal flush cadence) has the final say on actual delivery rate.
  return nt4_subscribe_payload_build(topics, count, nt4_subscriptions_subuid(cls),
                                     "{\"prefix\":true,\"periodic\":0.033}", out, out_size);
}
