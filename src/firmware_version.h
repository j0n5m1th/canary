#pragma once

// The firmware's single-source version: the repo-root VERSION file, read by CMake into
// CANARY_FIRMWARE_VERSION, plus the 7-character git revision it was configured from
// (CANARY_GIT_SHA, "unknown" outside a checkout). Flash-resident, const strings only.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

const char *firmware_version(void);     // "0.1.0"
const char *firmware_git_sha(void);     // "a1b2c3d" or "unknown"
const char *firmware_build_kind(void);  // "release" (CANARY_RELEASE) or "dev"

// The repo-root RELEASE_EPOCH integer (bumped by scripts/release.py), 0 if not defined.
uint32_t firmware_release_epoch(void);

// Writes "v0.1.0 (a1b2c3d)" for a release build, "v0.1.0-dev (a1b2c3d)" otherwise.
// Always NUL-terminates when out_size > 0, truncates safely, tolerates out == NULL or
// out_size == 0 (writes nothing). Returns the length that would have been written
// (snprintf-style), so a caller can detect truncation.
size_t firmware_version_format(char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
