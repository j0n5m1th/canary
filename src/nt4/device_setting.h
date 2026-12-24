// A setting that can be given to every Board or to one: the common /Canary/<name> and this Board's
// /Canary/Devices/<id>/<name>. The Board's own value beats the common one whenever it is not empty
// (a page request adds the swipe's hold to that, pages/page_request.h).
#pragma once

#include <cstddef>
#include <cstdint>

#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"

struct DeviceSettingRefs {
  nt4_topic_ref_t common;
  nt4_topic_ref_t device;
};

// Changes whenever either value does (see page_request_generation() for why a sum works).
inline uint32_t device_setting_generation(DeviceSettingRefs &refs, const char *common_name,
                                          device_topic_t device_name) {
  return nt4_value_generation_ref(&refs.common, common_name) +
         nt4_value_generation_ref(&refs.device, device_topic(device_name));
}

// The value in force, into out. False, with out empty, if neither topic has one.
inline bool device_setting_get(DeviceSettingRefs &refs, const char *common_name,
                               device_topic_t device_name, char *out, size_t out_size) {
  if (nt4_get_string_ref(&refs.device, device_topic(device_name), out, out_size) &&
      out[0] != '\0') {
    return true;
  }
  if (out_size != 0) {
    out[0] = '\0';
  }
  return nt4_get_string_ref(&refs.common, common_name, out, out_size);
}
