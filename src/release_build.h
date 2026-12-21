#pragma once

// CANARY_RELEASE: 1 in the firmware that is distributed to users (scripts/build.py
// --release), 0 everywhere else -- the development firmware and every host test.
//
// A release image carries no debug-log text (src/debug_log.h turns the log calls into
// unevaluated expressions). Code that BUILDS a log line before handing it to the log --
// a snprintf into a local buffer, a trace formatter -- is not removed by that, because
// the formatting call has effects the compiler cannot prove away. Such code starts with
//
//     if (CANARY_RELEASE) return;
//
// so the rest is dead and its format strings are dropped with it. scripts/
// check-release-image.py fails the release build if any log text is left in the image.
#ifndef CANARY_RELEASE
#define CANARY_RELEASE 0
#endif
