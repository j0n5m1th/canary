// Linked into every host test on MSVC, so a test that fails the way only Windows notices (a debug
// run-time check, an assert, abort(), a crash) ends with a message on stderr and a failing exit code,
// and never stops on a dialog box that holds up the whole ctest run until somebody clicks it.
//
// It runs before main() through the CRT's initializer section, so the tests themselves, which have a
// Unity main() each, need nothing.

#ifdef _MSC_VER

#include <crtdbg.h>
#include <process.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

#ifdef _DEBUG
#include <rtcapi.h>

// A failed /RTC check (a stack buffer overrun, an uninitialized local, a bad cast): the default handler
// raises a dialog. Say what failed (the format is the full "Run-Time Check Failure #n - ..." text) and stop
// the test with a failing exit code.
static int __cdecl run_time_check_failed(int error_number, const char *file, int line,
                                         const char *module, const char *format, ...) {
  va_list args;
  (void)error_number;
  (void)file;
  (void)line;
  fprintf(stderr, "%s: ", module != NULL ? module : "test");
  va_start(args, format);
  vfprintf(stderr, format != NULL ? format : "", args);
  va_end(args);
  fputc('\n', stderr);
  fflush(stderr);
  _exit(3);
}
#endif

static void no_os_dialogs(void) {
  // No "program has stopped working" and no critical-error boxes for a crash.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  // abort() (which a failed assert ends in) says nothing in a box and does not call Windows Error Reporting.
  _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
  _set_error_mode(_OUT_TO_STDERR);
#ifdef _DEBUG
  // The debug CRT's assert and error reports go to stderr, not a dialog.
  const int kinds[] = {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT};
  for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; ++i) {
    _CrtSetReportMode(kinds[i], _CRTDBG_MODE_FILE);
    _CrtSetReportFile(kinds[i], _CRTDBG_FILE_STDERR);
  }
  (void)_RTC_SetErrorFunc(run_time_check_failed);
#endif
}

#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) static void (*const s_no_os_dialogs)(void) = no_os_dialogs;

#endif  // _MSC_VER
