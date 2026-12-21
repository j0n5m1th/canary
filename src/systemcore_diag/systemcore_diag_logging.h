#pragma once

// The periodic one-line summary of the Hub client (and the once-per-hub-session drift report), from the
// Hub client's cold poll. Cold: systemcore_diag_logging.cpp runs from flash. It only reads.
void systemcore_diag_log_diagnostics_periodically();
