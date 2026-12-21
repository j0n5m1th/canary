#include "fake_thread.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

uintptr_t fake_thread_current_id(void) {
  return (uintptr_t)GetCurrentThreadId();
}

typedef struct {
  void (*fn)(void *);
  void *arg;
} thread_start_t;

static DWORD WINAPI thread_main(LPVOID p) {
  thread_start_t *t = (thread_start_t *)p;
  t->fn(t->arg);
  return 0;
}

int fake_thread_run_and_join(void (*fn)(void *), void *arg) {
  thread_start_t t = {fn, arg};
  HANDLE h = CreateThread(NULL, 0, thread_main, &t, 0, NULL);
  if (h == NULL) {
    return -1;
  }
  WaitForSingleObject(h, INFINITE);
  CloseHandle(h);
  return 0;
}
#else
#include <pthread.h>

uintptr_t fake_thread_current_id(void) {
  return (uintptr_t)pthread_self();
}

typedef struct {
  void (*fn)(void *);
  void *arg;
} thread_start_t;

static void *thread_main(void *p) {
  thread_start_t *t = (thread_start_t *)p;
  t->fn(t->arg);
  return NULL;
}

int fake_thread_run_and_join(void (*fn)(void *), void *arg) {
  thread_start_t t = {fn, arg};
  pthread_t th;
  if (pthread_create(&th, NULL, thread_main, &t) != 0) {
    return -1;
  }
  pthread_join(th, NULL);
  return 0;
}
#endif
