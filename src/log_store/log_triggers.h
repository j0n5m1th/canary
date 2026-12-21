#pragma once

// What starts a Saved-log fetch on the board's own, apart from the System menu's rows: the automatic
// save after an FMS match (the pure policy is log_auto_capture.h), and, in development builds only, the
// NT4 topics /Canary/LogSave, /Canary/LogExport and /Canary/DevMatch (docs/nt4-api.md, "Saved logs").
// It sits on the public interface of log_fetch.h and log_export.h, the same way the System menu does,
// so log_fetch.cpp keeps only the Exchange. Flash-resident cold code (one check per 250 ms).
// Host-tested in tests/netglue/test_log_triggers.cpp; the topic edge rules are bootsel_trigger::Policy.

// Once per main-loop iteration, immediately before log_fetch_poll() (app_loop_ui_step()): the fetch it
// may start is then polled in the same iteration. Rate-limits itself to one check per 250 ms.
void log_triggers_poll();
