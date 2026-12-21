#include "firmware_version.h"

#include <stdio.h>

#include "release_build.h"

#ifndef CANARY_FIRMWARE_VERSION
#define CANARY_FIRMWARE_VERSION "0.0.0"
#endif
#ifndef CANARY_GIT_SHA
#define CANARY_GIT_SHA "unknown"
#endif
#ifndef CANARY_RELEASE_EPOCH
#define CANARY_RELEASE_EPOCH 0
#endif

const char *firmware_version(void) {
  return CANARY_FIRMWARE_VERSION;
}

const char *firmware_git_sha(void) {
  return CANARY_GIT_SHA;
}

const char *firmware_build_kind(void) {
  return CANARY_RELEASE ? "release" : "dev";
}

uint32_t firmware_release_epoch(void) {
  return (uint32_t)CANARY_RELEASE_EPOCH;
}

size_t firmware_version_format(char *out, size_t out_size) {
  char scratch[1];
  char *dst = (out != NULL && out_size > 0) ? out : scratch;
  size_t cap = (out != NULL && out_size > 0) ? out_size : 0;
  int n = snprintf(dst, cap, "v%s%s (%s)", CANARY_FIRMWARE_VERSION, CANARY_RELEASE ? "" : "-dev",
                   CANARY_GIT_SHA);
  return n < 0 ? 0 : (size_t)n;
}
