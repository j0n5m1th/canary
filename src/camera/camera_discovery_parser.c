#include "camera_discovery_parser.h"

#include <stdio.h>
#include <string.h>

#include "camera_url_check.h"

#define CAMERA_STREAMS_SUFFIX "/streams"
#define MJPG_SCHEME_PREFIX "mjpg:"

// PhotonVision serves each camera as two WPILib CameraServer MJPEG servers
// named "<hostname>_Port_<port>_Input_MJPEG_Server" (the raw camera) and
// "..._Output_MJPEG_Server" (the processed image), so its topics are far
// longer than CAMERA_NAME_MAX. Shortens such a name to
// "<hostname, first 16 chars>_<port>_In" / "_Out": still unique per
// coprocessor/port, and short enough for the page key. Only the Output
// stream is wanted (the Input one is the raw camera, and would double the
// pages per camera), so *out_skip is set for an Input name. Returns false
// for any other name (the caller then uses it verbatim or rejects it).
static bool photonvision_short_name(const char *name, size_t name_len, char *out, size_t out_size,
                                    bool *out_skip) {
  static const char kPort[] = "_Port_";
  static const char kInput[] = "_Input_MJPEG_Server";
  static const char kOutput[] = "_Output_MJPEG_Server";
  const size_t port_len = sizeof(kPort) - 1;

  size_t host_len = 0;
  while (host_len + port_len <= name_len && memcmp(name + host_len, kPort, port_len) != 0) {
    ++host_len;
  }
  if (host_len == 0 || host_len + port_len > name_len) {
    return false;
  }
  const char *digits = name + host_len + port_len;
  const char *end = name + name_len;
  size_t digit_count = 0;
  while (digits + digit_count < end && digits[digit_count] >= '0' && digits[digit_count] <= '9') {
    ++digit_count;
  }
  if (digit_count == 0 || digit_count > 5) {
    return false;
  }
  const char *tail = digits + digit_count;
  const size_t tail_len = (size_t)(end - tail);
  const char *suffix;
  if (tail_len == sizeof(kInput) - 1 && memcmp(tail, kInput, tail_len) == 0) {
    *out_skip = true;
    return true;
  } else if (tail_len == sizeof(kOutput) - 1 && memcmp(tail, kOutput, tail_len) == 0) {
    suffix = "Out";
  } else {
    return false;
  }
  const size_t kept_host = host_len < 16 ? host_len : 16;
  const int written = snprintf(out, out_size, "%.*s_%.*s_%s", (int)kept_host, name,
                               (int)digit_count, digits, suffix);
  return written > 0 && (size_t)written < out_size;
}

bool camera_discovery_parse_streams_topic(const char *topic_name, char *out_camera_name,
                                          size_t out_size) {
  if (topic_name == NULL || out_camera_name == NULL || out_size == 0) {
    return false;
  }

  const size_t prefix_len = strlen(CAMERA_PUBLISHER_TOPIC_PREFIX);
  if (strncmp(topic_name, CAMERA_PUBLISHER_TOPIC_PREFIX, prefix_len) != 0 ||
      topic_name[prefix_len] != '/') {
    return false;
  }

  // Everything after "/CameraPublisher/" must be exactly "<name>/streams"
  // with <name> a single segment -- reject a sibling field
  // (".../source") and a deeper path (".../foo/bar/streams") the same way.
  const char *name_start = topic_name + prefix_len + 1;
  const char *slash = strchr(name_start, '/');
  if (slash == NULL || strcmp(slash, CAMERA_STREAMS_SUFFIX) != 0) {
    return false;
  }

  const size_t name_len = (size_t)(slash - name_start);
  if (name_len == 0) {
    return false;
  }
  bool skip = false;
  if (photonvision_short_name(name_start, name_len, out_camera_name, out_size, &skip)) {
    return !skip;
  }
  if (name_len >= out_size) {
    return false;
  }
  memcpy(out_camera_name, name_start, name_len);
  out_camera_name[name_len] = '\0';
  return true;
}

// Whether element (already confirmed "mjpg:"-prefixed) is "mjpg:http://"
// + host, followed by ':', '/', or end of string -- i.e. host matches the
// URL's host component exactly, not merely as a string prefix (so
// "10.0.0.2" doesn't match "10.0.0.20").
static bool mjpg_entry_host_matches(const char *element, size_t scheme_len, const char *host) {
  static const char kHttpScheme[] = "http://";
  const char *p = element + scheme_len;
  const size_t http_len = sizeof(kHttpScheme) - 1;
  if (strncmp(p, kHttpScheme, http_len) != 0) {
    return false;
  }
  const char *host_start = p + http_len;
  const size_t host_len = strlen(host);
  if (strncmp(host_start, host, host_len) != 0) {
    return false;
  }
  const char after = host_start[host_len];
  return after == ':' || after == '/' || after == '\0';
}

static bool copy_stripped_url(const char *element, size_t scheme_len, char *out_url,
                              size_t out_size) {
  const char *url = element + scheme_len;
  const size_t url_len = strlen(url);
  if (!camera_url_is_allowed(url)) {
    return false;  // never hand a publisher-chosen URL on unless it is safe
  }
  if (url_len >= out_size) {
    return false;  // matched, but doesn't fit -- stays pending, not truncated
  }
  memcpy(out_url, url, url_len + 1);
  return true;
}

bool camera_discovery_pick_stream_url(const char *const *elements, size_t count,
                                      const char *preferred_host, char *out_url, size_t out_size) {
  if (elements == NULL || out_url == NULL || out_size == 0) {
    return false;
  }

  const size_t scheme_len = strlen(MJPG_SCHEME_PREFIX);
  const bool have_preferred_host = preferred_host != NULL && preferred_host[0] != '\0';
  int fallback_index = -1;

  for (size_t i = 0; i < count; ++i) {
    if (elements[i] == NULL || strncmp(elements[i], MJPG_SCHEME_PREFIX, scheme_len) != 0) {
      continue;
    }
    if (!camera_url_is_allowed(elements[i] + scheme_len)) {
      continue;  // unsafe bytes or a non-private host: as if it were absent
    }
    if (fallback_index < 0) {
      fallback_index = (int)i;
    }
    if (have_preferred_host && mjpg_entry_host_matches(elements[i], scheme_len, preferred_host)) {
      return copy_stripped_url(elements[i], scheme_len, out_url, out_size);
    }
  }
  if (fallback_index < 0) {
    return false;
  }
  return copy_stripped_url(elements[fallback_index], scheme_len, out_url, out_size);
}

void camera_discovery_page_key(const char *camera_name, char *out, size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  snprintf(out, out_size, "%s%s", CAMERA_PAGE_KEY_PREFIX, camera_name != NULL ? camera_name : "");
}
